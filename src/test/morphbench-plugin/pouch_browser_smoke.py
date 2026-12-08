#!/usr/bin/env python3
"""Exercise the real pouch editor and Morphbench API 1 browser SDK against a fixture host."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from io import BytesIO
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from threading import Thread
import time
from zipfile import ZIP_STORED, ZipFile, ZipInfo


EDITOR = Path(__file__).resolve().parents[2] / "main/morphbench-plugin/web"
MODEL = "Plants/CoinBagLarge.nif"
SOURCE = "D:/fixtures/" + MODEL
ZIP_NAME = "Body-Pouches-2-Potion-Pouch.zip"
INSTALL_PATHS = ("BodyPouches.esp", "SKSE/Plugins/bodypouches/bodypouches2.json")
RPC = {
    "host.info": {"apiVersion": 1, "language": "en", "capabilities": [
        "scene.get", "models.list", "scene.geometry", "exports.prepare"]},
    "scene.get": {"open": True, "summary": {"nif": SOURCE, "bounds": {"min": [-10] * 3, "max": [10] * 3}},
                  "shapes": [{"name": "Bag"}]},
    "models.list": {"entries": [{"name": MODEL, "nif": SOURCE}]},
    "scene.geometry": {"space": "model", "name": "Bag", "baseVertices": [0, 0, 0, 2, 5, 6]},
}
HOST = """<!doctype html><meta charset=utf-8><pre id=result></pre>
<script>
const replies = __RPC__;
let exported, bundle;
const calls = [];
window.addEventListener('message', ({source, data}) => {
  if (source !== document.querySelector('iframe').contentWindow) return;
  if (data.testProgress) calls.push(data.testProgress);
  if (data.testResult) {
    document.querySelector('#result').textContent = JSON.stringify({result:data.testResult, exported, bundle, calls});
    return;
  }
  if (data.type !== 'morphbench-addon:request') return;
  const {id, method, params} = data;
  calls.push(method);
  document.querySelector('#result').textContent = JSON.stringify({result:'incomplete', calls});
  const response = {type:'morphbench-addon:response', apiVersion:1, id};
  if (method === 'exports.prepare') {
    exported = JSON.parse(params.text);
    response.result = {prepared:true, filename:params.filename, format:params.format};
    source.postMessage({testProject:exported}, '*');
  } else if (method === 'exports.prepareZip' && replies['host.info'].capabilities.includes(method)) {
    bundle = {filename:params.filename, entries:params.entries.map(({path,data}) => ({path,
      bytes:data instanceof ArrayBuffer ? Array.from(new Uint8Array(data)) : null}))};
    // STORE end record (22), local header (30), central header (46) and two ASCII paths per member.
    const bytes = bundle.entries.reduce((total, entry) => total + 76 + 2 * entry.path.length + entry.bytes.length, 22);
    response.result = {prepared:true, filename:params.filename, format:'zip', bytes};
  } else if (Object.hasOwn(replies, method)) response.result = replies[method];
  else response.error = {code:'unknownMethod', message:method};
  source.postMessage(response, '*');
});
</script>
<iframe src="addon/index.html" sandbox="allow-scripts"></iframe>"""
DRIVER = """
const editor = document.querySelector('#editor');
const status = document.querySelector('#status');
const value = id => document.querySelector('#' + id);
const tell = testResult => parent.postMessage({testResult}, '*');
parent.postMessage({testProgress:'driver loaded'}, '*');
window.addEventListener('error', event => tell(event.message));
const verify = (condition, message) => { if (!condition) throw new Error(message); };
const until = (element, predicate) => new Promise(resolve => {
  if (predicate()) { resolve(); return; }
  const watcher = new MutationObserver(() => {
    if (predicate()) { watcher.disconnect(); resolve(); }
  });
  watcher.observe(element, {attributes:true, childList:true, subtree:true});
});
async function run() {
  await Promise.race([until(editor, () => !editor.hidden), until(status, () => status.hasAttribute('data-error'))]);
  verify(!status.hasAttribute('data-error'), status.textContent);
  parent.postMessage({testProgress:'editor open'}, '*');
  verify(value('mesh').value === 'Plants/CoinBagLarge.nif', 'catalogue model did not set mesh');
  const plot = value('xy');
  const rect = plot.getBoundingClientRect();
  plot.dispatchEvent(new MouseEvent('click', {clientX:rect.left+rect.width/2+12, clientY:rect.top+rect.height/2-12}));
  verify(Number(value('x').value) > 0 && Number(value('y').value) > 0, 'projection click did not move the draft');
  value('x').value = 2.5;
  value('y').value = 4;
  value('z').value = 6;
  value('radius').value = 9;
  value('save').click();
  value('pouch').open = true;
  const zip = value('export-pouch-zip');
  verify(zip.hidden !== __ZIP__ && value('zip-unavailable').hidden === __ZIP__, 'ZIP capability visibility');
  value('item-name').value = 'Authoring Smoke Potion Bag';
  value('biped-slot').value = 55;
  value('rx').value = 5.137;
  value('z').value = 7;
  (__ZIP__ ? zip : value('export-pouch')).click();
  verify(status.textContent.includes('Save changes'), 'export accepted an unsaved opening');
  value('z').value = 6;
  const downloaded = new Promise(resolve => {
    window.addEventListener('message', event => {
      if (event.source === parent && event.data.testProject) resolve(event.data.testProject);
    });
  });
  value('export-pouch').click();
  await until(status, () => status.textContent.includes('Download'));
  const project = await downloaded;
  if (__ZIP__) {
    verify(!zip.disabled, 'ZIP still disabled after editable project export');
    const mesh = value('mesh');
    mesh.value = 'Alternate/Bag.nif';
    mesh.dispatchEvent(new Event('input'));
    zip.click();
    verify(status.hasAttribute('data-error') && status.textContent.includes('Confirm the mesh'),
      'unconfirmed mesh mapping was allowed');
    const confirm = value('confirm-mesh');
    confirm.checked = true;
    value('item-name').value = 'Installable Browser Potion Bag';
    value('biped-slot').value = 61;
    zip.click();
    await until(status, () => !zip.disabled && status.textContent.includes('Download'));
  }
  value('item-name').value = 'Temporary change';
  value('radius').value = 25;
  const selection = new DataTransfer();
  selection.items.add(new File([JSON.stringify(project)], 'pouch.json', {type:'application/json'}));
  const input = value('import');
  input.files = selection.files;
  input.dispatchEvent(new Event('change'));
  await until(status, () => !status.textContent || status.hasAttribute('data-error'));
  verify(!status.hasAttribute('data-error') && value('item-name').value === project.equipment.name &&
    value('radius').valueAsNumber === project.zone.radius, 'downloaded project did not restore controls');
  verify(!value('confirm-mesh').checked, 'import carried over a previous mesh confirmation');
  const duplicate = new DataTransfer();
  duplicate.items.add(new File([JSON.stringify(project).slice(0, -1) + ',"m\\\\u0065sh":"Other/Bag.nif"}'],
    'duplicate.json', {type:'application/json'}));
  input.files = duplicate.files;
  input.dispatchEvent(new Event('change'));
  await until(status, () => status.hasAttribute('data-error'));
  verify(value('mesh').value === project.mesh, 'duplicate project field replaced the current model');
  tell('passed');
}
run().catch(error => tell(error.message));
"""

READ_RESULT = """
const [port, url] = process.argv.slice(1);
const pages = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
const socket = new WebSocket(pages.find(page => page.type === 'page').webSocketDebuggerUrl);
await new Promise((resolve, reject) => {
  socket.addEventListener('open', resolve, {once:true});
  socket.addEventListener('error', reject, {once:true});
});
let sequence = 0;
function command(method, params = {}) {
  const id = ++sequence;
  return new Promise((resolve, reject) => {
    function receive(event) {
      const message = JSON.parse(event.data);
      if (message.id !== id) return;
      socket.removeEventListener('message', receive);
      if (message.error) reject(new Error(message.error.message)); else resolve(message.result);
    }
    socket.addEventListener('message', receive);
    socket.send(JSON.stringify({id, method, params}));
  });
}
await command('Page.navigate', {url});
let result;
for (let i = 0; i < 100; i++) {
  await new Promise(resolve => setTimeout(resolve, 100));
  try {
    const response = await command('Runtime.evaluate', {
      expression:"document.querySelector('#result')?.textContent", returnByValue:true
    });
    if (response.result?.value) result = JSON.parse(response.result.value);
  } catch { continue; }
  if (result && result.result !== 'incomplete') break;
}
console.log(JSON.stringify(result || {result:'fixture returned no result'}));
socket.send(JSON.stringify({id:++sequence, method:'Browser.close'}));
socket.close();
"""


class QuietHandler(SimpleHTTPRequestHandler):
    def log_message(self, *_args):
        pass


def devtools_port(browser, profile):
    deadline = time.monotonic() + 10
    port_file = profile / "DevToolsActivePort"
    while browser.poll() is None and time.monotonic() < deadline:
        try:
            port = port_file.read_text(encoding="utf-8").splitlines()[0]
            if port.isascii() and port.isdecimal():
                return port
        except (FileNotFoundError, PermissionError, IndexError):
            pass  # Chrome may still be creating or writing the port file.
        time.sleep(0.05)
    raise RuntimeError("Chromium did not publish a DevTools port")


def run(morphbench, chromium, *, zip_capability=False):
    with TemporaryDirectory(prefix="vrif-pouch-browser-") as temporary:
        root = Path(temporary)
        addon = root / "addon"
        shutil.copytree(EDITOR, addon)
        sdk = root / "web/addon-sdk.js"
        sdk.parent.mkdir()
        shutil.copyfile(morphbench / "src/main/web/addon-sdk.js", sdk)
        page = addon / "index.html"
        page.write_text(page.read_text(encoding="utf-8").replace(
            "</head>", '<script src="driver.js" defer></script></head>'), encoding="utf-8")
        rpc = json.loads(json.dumps(RPC))
        if zip_capability:
            rpc["host.info"]["capabilities"].append("exports.prepareZip")
        (addon / "driver.js").write_text(DRIVER.replace("__ZIP__", json.dumps(zip_capability)), encoding="utf-8")
        (root / "index.html").write_text(HOST.replace("__RPC__", json.dumps(rpc)), encoding="utf-8")

        with ThreadingHTTPServer(("127.0.0.1", 0), partial(QuietHandler, directory=root)) as server:
            Thread(target=server.serve_forever, daemon=True).start()
            profile = root / "profile"
            browser = subprocess.Popen([str(chromium), "--headless", "--disable-gpu", "--no-first-run",
                "--disable-background-networking", f"--user-data-dir={profile}", "--remote-debugging-port=0",
                "about:blank"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                port = devtools_port(browser, profile)
                read = subprocess.run(["node", "--input-type=module", "--eval", READ_RESULT, port,
                                       f"http://127.0.0.1:{server.server_port}/"], check=True,
                                      timeout=20, capture_output=True, encoding="utf-8")
            finally:
                try:
                    browser.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    browser.terminate()
                    browser.wait(timeout=10)
                server.shutdown()
        result = json.loads(read.stdout)
        if result["result"] != "passed":
            raise RuntimeError(str(result))
        project = result["exported"]
        expected = {"format": "vrif-potion-pouch", "version": 1, "units": "skyrim-engine-unit",
                    "space": "nif-model-local", "model": MODEL, "mesh": MODEL,
                    "equipment": {"name": "Authoring Smoke Potion Bag", "bipedSlot": 55},
                    "placement": {"anchor": "NPC Pelvis [Pelv]", "position": [18, 0, -4],
                                  "rotationDegrees": [5.13700008392334, 0, 0]},
                    "zone": {"key": "potion-opening", "center": [2.5, 4, 6], "radius": 9}}
        if project != expected:
            raise RuntimeError(f"unexpected browser export: {project}")
        expected_calls = 1 if zip_capability else 0
        if result["calls"].count("exports.prepareZip") != expected_calls:
            raise RuntimeError(f"unexpected ZIP calls: {result['calls']}")
        return result


def verify_bundle(result, body_pouches):
    """Package bytes received from the iframe with a fixture, then check the install overlay."""
    bundle = result["bundle"]
    if bundle["filename"] != ZIP_NAME or tuple(row["path"] for row in bundle["entries"]) != INSTALL_PATHS:
        raise RuntimeError(f"wrong install paths or filename: {bundle}")
    data = {row["path"]: bytes(row["bytes"]) for row in bundle["entries"]}
    expected = {**result["exported"], "mesh": "Alternate/Bag.nif",
                "equipment": {"name": "Installable Browser Potion Bag", "bipedSlot": 61}}
    expected["placement"] = {**expected["placement"], "rotationDegrees": [5.137, 0, 0]}
    with TemporaryDirectory(prefix="vrif-pouch-parity-") as temporary:
        root = Path(temporary)
        project = root / "reference.json"
        project.write_text(json.dumps(expected), encoding="utf-8")
        output = root / "output"
        compiler = body_pouches / "src/main/prototype/build_authored_pouch.py"
        subprocess.run([sys.executable, "-B", str(compiler), str(project), "--output", str(output)], check=True)
        if data[INSTALL_PATHS[0]] != (output / INSTALL_PATHS[0]).read_bytes():
            raise RuntimeError("Browser ESP differs from the Body Pouches 2 compiler")
        if json.loads(data[INSTALL_PATHS[1]]) != json.loads((output / INSTALL_PATHS[1]).read_bytes()):
            raise RuntimeError("Browser preset differs from the Body Pouches 2 compiler")
    archive = BytesIO()
    with ZipFile(archive, "w", ZIP_STORED) as zip_file:
        for path, content in data.items():
            zip_file.writestr(ZipInfo(path), content)
    with ZipFile(archive) as zip_file:
        if zip_file.testzip() is not None or {path: zip_file.read(path) for path in zip_file.namelist()} != data:
            raise RuntimeError("Installable ZIP readback failed")
    return archive.getvalue()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--morphbench", required=True, type=Path, help="Morphbench SDK source checkout")
    parser.add_argument("--chromium", required=True, type=Path, help="Chromium or Chrome executable")
    parser.add_argument("--project-output", required=True, type=Path, help="fresh output JSON for compiler checking")
    parser.add_argument("--bundle-output", type=Path, help="fresh ZIP generated by the feature test fixture")
    parser.add_argument("--body-pouches", type=Path, help="Body Pouches 2 checkout for compiler parity")
    args = parser.parse_args()
    if args.bundle_output and not args.body_pouches:
        parser.error("--bundle-output requires --body-pouches")
    result = run(args.morphbench, args.chromium)
    if args.bundle_output:
        bundle = verify_bundle(run(args.morphbench, args.chromium, zip_capability=True), args.body_pouches)
        with args.bundle_output.open("xb") as output:
            output.write(bundle)
    with args.project_output.open("x", encoding="utf-8") as output:
        output.write(json.dumps(result["exported"], indent=2) + "\n")
