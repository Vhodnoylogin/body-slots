# Model Zones for Morphbench

An experimental browser add-on for authoring named spherical access zones on an opened Skyrim NIF, including the opening of a wearable potion bag. Install the [web folder](web/) through **Plugins → Load and enable** in server-backed Morphbench, then open the bag mesh from the model catalogue and select **VR Interaction Framework: Model Zones**. The Morphbench Application 0.9.1-rc.1 candidate provides direct installation ZIP export through `exports.prepareZip`. Application 0.9.0 supports model authoring and editable project downloads.

Enter a stable zone key, the model-local centre and the radius in Skyrim engine units. The XY and XZ plots show the model's bounds and one sampled rest-geometry shape. Click either plot to move the draft centre on those two axes, then select **Save zone**. Select **Export zones**, then use Morphbench's **Download** control. Open the exported JSON on the matching catalogue model to continue.

## Equip an authored potion bag

1. Open a loose copy of the wearable bag NIF from the catalogue. To view Skyrim's `Plants/CoinBagLarge.nif`, put a locally extracted copy under a catalogue root and preserve its `Plants/` directory. Save a sphere at the potion opening, select that zone and open **Wearable potion pouch**.
2. Enter the inventory name, biped slot, body anchor and offset. Morphbench starts with the opened model's catalogue path relative to `Data/Meshes`. If the game uses a different path, enter it and confirm that the loaded NIF has the same geometry and origin before exporting the installable ZIP. The defaults use the pelvis and biped slot 60. The inventory name uses printable ASCII.
3. Select **Export installable pouch ZIP**, then click Morphbench's **Download** button. The ZIP contains `BodyPouches.esp` and `SKSE/Plugins/bodypouches/bodypouches2.json`. Install it as an overlay for the matching Body Pouches 2 build with VR Interaction Framework. Use **Save editable pouch project** for a JSON file you can reopen in Morphbench.

The ZIP option appears only when the host advertises `exports.prepareZip`. On Morphbench 0.9.0, save the editable JSON and use the Body Pouches 2 command below to produce the same install files.

```text
python src/main/prototype/build_authored_pouch.py <project.json> --output <new-output-directory>
```

The preset replaces the runtime's bag settings. Keep a copy of any personalized preset before applying it. The generated ESP keeps the existing `BodyPouches.esp:000803` form ID, so keep one winning ESP and its matching settings. Use the authored name to find this Apparel item in the game. Install the source mod supplying a custom mesh before equipping the bag. The ZIP contains references to that NIF and does not redistribute the mesh or its textures.

At runtime the equipped form gates the bag and slot. The Body Pouches 2 potion policy owns what the slot accepts and the placement or withdrawal gestures. On released providers the available capabilities depend on the Framework adapter. The presence of an authored item or visible slot alone does not establish that potion transfers are available.

The pouch project adds `equipment` (`name`, `bipedSlot`), `placement` (`anchor`, `position`, `rotationDegrees`), a game-relative `mesh`, and one `zone`. The zone key is an authoring label. The runtime keeps its fixed slot identity so reauthoring a mesh does not change the save key. Existing per-save placement overrides still apply.

## Authoring format

```json
{
  "format": "vrif-model-zones",
  "version": 1,
  "units": "skyrim-engine-unit",
  "space": "nif-model-local",
  "model": "bags/potion-bag.nif",
  "zones": [{"key": "potion-opening", "center": [0, 6, 4], "radius": 5}]
}
```

`model` is the exact portable path relative to the selected Morphbench catalogue root. The add-on identifies it by matching the open scene's source path to one catalogue entry. The author confirms the effective mesh in the game's virtual file system. The editor supports up to 32 unique stable keys. Project import accepts UTF-8 JSON up to 64 KiB with unique object fields. Geometry is stored as finite binary32 values. A project describes access spheres in the source model's NIF coordinates.

The general zone project is portable authoring data. For a potion bag, the add-on and the companion compiler both produce the equipment form and map the opening to the runtime definition's slot-local `regionCenter`. The preview uses rest geometry. The exact mesh winner, the origin of a rendered NIF and behavior under game animation need a game check. The `vrif-model-zones` format remains available for other consumers.

An isolated installation of Morphbench Application 0.9.1-rc.1 (`4bed36047620cbeadbcce8d0ae74eba545071efc`) verified the earlier Model Zones 0.3.0-dev add-on on Skyrim VR's `Plants/CoinBagLarge.nif`. A click on the host's Download control produced one ZIP whose members matched the companion compiler byte for byte for that fixture. Model Zones 0.3.1-dev adds manual mapping confirmation and strict import. Its installed replay remains pending.

The [browser contract smoke](../../test/morphbench-plugin/pouch_browser_smoke.py) uses Python 3.12, Node.js with native WebSocket support, a Chromium executable, Morphbench's browser SDK, a model fixture and a temporary browser profile. Pass `--body-pouches` and `--bundle-output` to compare exact ESP bytes and decoded preset values from the browser and companion compiler.

```text
python src/test/morphbench-plugin/pouch_browser_smoke.py --morphbench <Morphbench-checkout> --chromium <Chrome-executable> --project-output <new-project.json>
```
