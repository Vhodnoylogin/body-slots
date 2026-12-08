"use strict";

const byId = (id) => document.getElementById(id);
const host = globalThis.MorphbenchAddon;
const numberFields = ["x", "y", "z", "radius"].map(byId);
const positionFields = ["px", "py", "pz"].map(byId);
const rotationFields = ["rx", "ry", "rz"].map(byId);
const plots = new Map();
const labels = {
  en: {
    title: "Model zones", zones: "Saved zones", key: "Zone key",
    geometry: "Centre and radius (Skyrim units)", save: "Save zone", remove: "Remove zone",
    shape: "Reference shape", open: "Open a project", export: "Export zones",
    preview: "Click either view to move the zone center. Save the zone before exporting.",
    newZone: "New zone", bounds: "Model bounds only", loading: "Reading the open model…",
    missingModel: "Open a NIF from the Morphbench model catalogue.",
    missingApi: "This Morphbench version does not provide the required plugin methods.",
    invalidZone: "Use a stable zone key, finite coordinates and a positive radius.",
    duplicate: "A zone with that key already exists.", limit: "This project can contain up to 32 zones.",
    invalidFile: "This is not a valid model-zone project.", wrongModel: "Open the model named in this project first.",
    changedModel: "The open model changed. Reopen the plug-in on the intended model.",
    noPreview: "Shape geometry is unavailable. Showing model bounds only.",
    prepared: "Use Morphbench’s Download button to save the file.",
    pouchTitle: "Wearable potion pouch", itemName: "Inventory name", bipedSlot: "Biped slot",
    mesh: "Mesh path relative to Data/Meshes", anchor: "Body anchor node",
    meshMapping: "I checked that the game path uses this model and origin.",
    confirmMesh: "Confirm the mesh mapping before exporting the installable ZIP. A pending download still contains the previously prepared file.",
    position: "Bag position relative to the body anchor", rotation: "Bag rotation (degrees)",
    pouchHint: "Save and select the sphere for the potion opening. The installable ZIP supplies a pouch for Body Pouches 2.",
    exportPouch: "Save editable pouch project", exportPouchZip: "Export installable pouch ZIP",
    zipUnavailable: "This Morphbench version supports editable project downloads. Installable ZIP export requires a host with ZIP support.",
    selectPouchZone: "Save and select a zone for the potion opening.",
    unsavedPouchZone: "Save changes to the selected zone before exporting the pouch.",
    invalidPouch: "Check the mesh path, inventory name, biped slot (30–61) and placement. The opening radius must be 1–50.",
  },
  ru: {
    title: "Зоны модели", zones: "Сохранённые зоны", key: "Ключ зоны",
    geometry: "Центр и радиус (единицы Skyrim)", save: "Сохранить зону", remove: "Удалить зону",
    shape: "Геометрия для ориентира", open: "Открыть проект", export: "Экспорт зон",
    preview: "Нажмите на проекцию, чтобы переместить центр зоны. Сохраните зону перед экспортом.",
    newZone: "Новая зона", bounds: "Только габариты модели", loading: "Читаю открытую модель…",
    missingModel: "Откройте NIF из каталога моделей Morphbench.",
    missingApi: "Эта версия Morphbench не предоставляет нужные методы плагина.",
    invalidZone: "Укажите ключ зоны, конечные координаты и положительный радиус.",
    duplicate: "Зона с таким ключом уже существует.", limit: "Проект вмещает до 32 зон.",
    invalidFile: "Неверный файл проекта зон.", wrongModel: "Сначала откройте модель, указанную в этом проекте.",
    changedModel: "Открытая модель сменилась. Снова откройте плагин на нужной модели.",
    noPreview: "Геометрия недоступна. Показаны только габариты модели.",
    prepared: "Скачайте файл кнопкой Morphbench.",
    pouchTitle: "Надеваемая сумка для зелий", itemName: "Название в инвентаре", bipedSlot: "Слот экипировки",
    mesh: "Путь к модели относительно Data/Meshes", anchor: "Кость привязки",
    meshMapping: "Я проверил, что по этому пути игра загрузит ту же модель с тем же началом координат.",
    confirmMesh: "Подтвердите путь к модели перед экспортом установочного ZIP. Если файл уже подготовлен к скачиванию, это предыдущая версия.",
    position: "Положение сумки относительно кости", rotation: "Поворот сумки (градусы)",
    pouchHint: "Сохраните и выберите сферу у отверстия сумки. Установочный ZIP добавляет сумку для Body Pouches 2.",
    exportPouch: "Сохранить редактируемый проект сумки", exportPouchZip: "Экспортировать установочный ZIP сумки",
    zipUnavailable: "Эта версия Morphbench скачивает редактируемые проекты. Для установочного ZIP нужна версия с поддержкой ZIP.",
    selectPouchZone: "Сохраните и выберите зону у отверстия сумки.",
    unsavedPouchZone: "Сохраните изменения выбранной зоны перед экспортом сумки.",
    invalidPouch: "Проверьте путь к модели, название, слот экипировки (30–61) и положение. Радиус отверстия должен быть от 1 до 50.",
  },
};
let lang = "en";
let source;
let bounds;
let zones = [];
let active = -1;
let points = [];
let previewRequest = 0;
let busy = false;
let zipSupported = false;

const say = (key, error = false) => {
  byId("status").textContent = key ? labels[lang][key] ?? key : "";
  byId("status").toggleAttribute("data-error", error);
};

function option(text, value) {
  return new Option(text, value);
}

function validBounds(value) {
  return ["min", "max"].every((edge) => Array.isArray(value?.[edge]) &&
    value[edge].length === 3 && value[edge].every(Number.isFinite)) &&
    value.min.every((n, axis) => n <= value.max[axis]);
}

function projectPlot(id, vertical) {
  const canvas = byId(id);
  const ctx = canvas.getContext("2d");
  if (!ctx) return;
  const axes = [0, vertical];
  const min = axes.map((axis) => bounds.min[axis]);
  const max = axes.map((axis) => bounds.max[axis]);
  for (const { center, radius } of zones) {
    axes.forEach((axis, i) => {
      min[i] = Math.min(min[i], center[axis] - radius);
      max[i] = Math.max(max[i], center[axis] + radius);
    });
  }
  const scale = Math.min((canvas.width - 24) / Math.max(max[0] - min[0], 1),
    (canvas.height - 24) / Math.max(max[1] - min[1], 1));
  const x = (v) => canvas.width / 2 + (v - (min[0] + max[0]) / 2) * scale;
  const y = (v) => canvas.height / 2 - (v - (min[1] + max[1]) / 2) * scale;
  plots.set(id, { vertical, scale, zeroX: x(0), zeroY: y(0) });
  ctx.clearRect(0, 0, canvas.width, canvas.height);
  ctx.strokeStyle = "#748293";
  ctx.strokeRect(x(bounds.min[0]), y(bounds.max[vertical]),
    (bounds.max[0] - bounds.min[0]) * scale, (bounds.max[vertical] - bounds.min[vertical]) * scale);
  ctx.fillStyle = "#b0bdcc";
  for (const point of points) ctx.fillRect(x(point[0]), y(point[vertical]), 1.2, 1.2);
  zones.forEach(({ center, radius }, index) => {
    ctx.strokeStyle = index === active ? "#ffb35c" : "#81d3ba";
    ctx.beginPath();
    ctx.arc(x(center[0]), y(center[vertical]), radius * scale, 0, 2 * Math.PI);
    ctx.stroke();
  });
  const [cx, cy, cz, radius] = numberFields.map((field) => field.valueAsNumber);
  const center = [cx, cy, cz];
  if (center.every(Number.isFinite) && Number.isFinite(radius) && radius > 0 && radius <= 1_000_000) {
    ctx.strokeStyle = "#fafafa";
    ctx.setLineDash([4, 4]);
    ctx.beginPath();
    ctx.arc(x(cx), y(center[vertical]), radius * scale, 0, 2 * Math.PI);
    ctx.stroke();
    ctx.setLineDash([]);
  }
  ctx.fillStyle = "#e5ebf4";
  ctx.font = "12px system-ui";
  ctx.fillText(vertical === 1 ? "XY" : "XZ", 7, 15);
}

function moveZoneCenter(id, event) {
  const plot = plots.get(id);
  if (!plot || busy) return;
  const canvas = byId(id);
  const rect = canvas.getBoundingClientRect();
  if (!rect.width || !rect.height) return;
  const px = (event.clientX - rect.left) * canvas.width / rect.width;
  const py = (event.clientY - rect.top) * canvas.height / rect.height;
  numberFields[0].value = ((px - plot.zeroX) / plot.scale).toFixed(2);
  numberFields[plot.vertical].value = ((plot.zeroY - py) / plot.scale).toFixed(2);
  draw();
}

function draw() {
  projectPlot("xy", 1);
  projectPlot("xz", 2);
}

function fieldValues() {
  if (active >= 0) return [...zones[active].center, zones[active].radius];
  const span = bounds.max.map((n, i) => n - bounds.min[i]);
  return [...bounds.min.map((n, i) => Math.round((n + span[i] / 2) * 10) / 10),
    Math.max(1, Math.round(Math.max(...span) / 8))];
}

function select(index) {
  active = index;
  byId("zones").replaceChildren(option(labels[lang].newZone, "-1"),
    ...zones.map((row, i) => option(row.key, String(i))));
  byId("zones").value = String(active);
  byId("key").value = zones[active]?.key ?? (zones.length ? "" : "potion-opening");
  fieldValues().forEach((value, i) => { numberFields[i].value = value; });
  byId("remove").disabled = active < 0;
  updateExportButtons();
  draw();
}

function updateExportButtons() {
  byId("export").disabled = busy || !zones.length;
  byId("export-pouch").disabled = busy || active < 0;
  byId("export-pouch-zip").disabled = busy || active < 0;
}

async function preview(name) {
  const request = ++previewRequest;
  points = [];
  draw();
  if (!name) return;
  try {
    const result = await host.request("scene.geometry", { shape: name });
    if (request !== previewRequest) return;
    const raw = result?.baseVertices;
    if (result?.space !== "model" || result.name !== name || !Array.isArray(raw) || raw.length % 3) {
      say("noPreview", true);
      return;
    }
    const step = 3 * Math.max(1, Math.ceil(raw.length / (3 * 2048)));
    for (let i = 0; i < raw.length; i += step) {
      const point = raw.slice(i, i + 3);
      if (point.every(Number.isFinite)) points.push(point);
    }
    draw();
  } catch {
    if (request === previewRequest) say("noPreview", true);
  }
}

async function prepareExport(method, parameters) {
  busy = true;
  updateExportButtons();
  try {
    const scene = await host.request("scene.get");
    if (!scene?.open || ModelZones.normalizedPath(scene.summary?.nif) !== source.sourcePath) {
      say("changedModel", true);
      return;
    }
    const receipt = await host.request(method, parameters);
    if (receipt?.prepared !== true) throw new Error(labels[lang].missingApi);
    say("prepared");
  } catch (error) {
    say(error.message, true);
  } finally {
    busy = false;
    updateExportButtons();
  }
}

function prepareJson(filename, payload) {
  return prepareExport("exports.prepare", {
    filename, format: "json", text: JSON.stringify(payload, null, 2) + "\n",
  });
}

function exportProject() {
  if (busy || !zones.length) return;
  return prepareJson("vrif-model-zones.json", ModelZones.project(source.catalogPath, zones.slice()));
}

function draftZone() {
  const values = numberFields.map((field) => field.valueAsNumber);
  return ModelZones.zone({ key: byId("key").value.trim(), center: values.slice(0, 3), radius: values[3] });
}

function pouchMesh() {
  return byId("mesh").value.trim().replace(/\\/g, "/");
}

function usesManualMesh(mesh) {
  const suggested = ModelZones.meshFromCatalog(source.catalogPath);
  return !suggested || ModelZones.normalizedPath(mesh) !== ModelZones.normalizedPath(suggested);
}

function resetMeshConfirmation() {
  byId("confirm-mesh").checked = false;
  byId("mesh-mapping").hidden = !usesManualMesh(pouchMesh());
}

function exportPouch(installZip) {
  if (busy || (installZip && !zipSupported)) return;
  if (active < 0) { say("selectPouchZone", true); return; }
  if (JSON.stringify(draftZone()) !== JSON.stringify(zones[active])) { say("unsavedPouchZone", true); return; }
  const equipment = { name: byId("item-name").value.trim(), bipedSlot: byId("biped-slot").valueAsNumber };
  const placement = { anchor: byId("anchor").value.trim(),
    position: positionFields.map((field) => field.valueAsNumber),
    rotationDegrees: rotationFields.map((field) => field.valueAsNumber) };
  const mesh = pouchMesh();
  const pouch = ModelZones.pouchProject(source.catalogPath, mesh, equipment, placement, zones[active]);
  if (!pouch) { say("invalidPouch", true); return; }
  if (installZip) {
    if (usesManualMesh(mesh) && !byId("confirm-mesh").checked) { say("confirmMesh", true); return; }
    return prepareExport("exports.prepareZip", {
      filename: "Body-Pouches-2-Potion-Pouch.zip", entries: PotionPouchFiles.entries(pouch),
    });
  }
  return prepareJson("vrif-potion-pouch.json", pouch);
}

function loadPouch(pouch) {
  byId("item-name").value = pouch.equipment.name;
  byId("biped-slot").value = pouch.equipment.bipedSlot;
  byId("mesh").value = pouch.mesh;
  resetMeshConfirmation();
  byId("anchor").value = pouch.placement.anchor;
  positionFields.forEach((field, axis) => { field.value = pouch.placement.position[axis]; });
  rotationFields.forEach((field, axis) => { field.value = pouch.placement.rotationDegrees[axis]; });
  byId("pouch").open = true;
  zones = [pouch.zone];
}

async function importProject(file) {
  if (!file || busy) return;
  busy = true;
  updateExportButtons();
  try {
    if (file.size > ModelZones.maxProjectBytes) throw new Error();
    const payload = ModelZones.parseProject(await file.arrayBuffer());
    const result = payload?.format === ModelZones.pouchFormat ? ModelZones.readPouch(payload, source.catalogPath) :
      ModelZones.read(payload, source.catalogPath);
    if (result.error) { say(result.error, true); return; }
    if (result.pouch) loadPouch(result.pouch);
    else zones = result.zones;
    select(zones.length ? 0 : -1);
    say("");
  } catch {
    say("invalidFile", true);
  } finally {
    busy = false;
    updateExportButtons();
  }
}

async function start() {
  say("loading");
  const info = await host.connect();
  if (info.language === "ru") lang = "ru";
  document.documentElement.lang = lang;
  for (const element of document.querySelectorAll("[data-label]")) {
    element.textContent = labels[lang][element.dataset.label];
  }
  if (!["scene.get", "models.list", "exports.prepare"].every((method) => info.capabilities.includes(method))) {
    say("missingApi", true);
    return;
  }
  zipSupported = info.capabilities.includes("exports.prepareZip");
  byId("export-pouch-zip").hidden = !zipSupported;
  byId("zip-unavailable").hidden = zipSupported;
  const scene = await host.request("scene.get");
  if (!scene.open || !validBounds(scene.summary?.bounds)) { say("missingModel", true); return; }
  source = ModelZones.modelFrom(scene, await host.request("models.list"));
  if (!source) { say("missingModel", true); return; }

  bounds = scene.summary.bounds;
  byId("model").textContent = source.catalogPath;
  byId("mesh").value = ModelZones.meshFromCatalog(source.catalogPath);
  resetMeshConfirmation();
  byId("mesh").addEventListener("input", resetMeshConfirmation);
  const names = info.capabilities.includes("scene.geometry") ? scene.shapes.map(({ name }) => name) : [];
  byId("shape").replaceChildren(option(labels[lang].bounds, ""), ...names.map((name) => option(name, name)));
  byId("shape").addEventListener("change", (event) => { say(""); preview(event.target.value); });
  byId("zones").addEventListener("change", (event) => { say(""); select(Number(event.target.value)); });
  for (const field of numberFields) field.addEventListener("input", draw);
  for (const id of ["xy", "xz"]) byId(id).addEventListener("click", (event) => moveZoneCenter(id, event));
  byId("save").addEventListener("click", () => {
    if (busy) return;
    const zone = draftZone();
    if (!zone) { say("invalidZone", true); return; }
    if (zones.some((row, i) => i !== active && row.key === zone.key)) { say("duplicate", true); return; }
    if (active < 0 && zones.length === ModelZones.maxZones) { say("limit", true); return; }
    const index = active < 0 ? zones.length : active;
    zones = [...zones.slice(0, index), zone, ...zones.slice(index + 1)];
    select(index);
    say("");
  });
  byId("remove").addEventListener("click", () => {
    if (busy || active < 0) return;
    zones = zones.filter((_, i) => i !== active);
    select(-1);
    say("");
  });
  byId("import").addEventListener("change", (event) => {
    importProject(event.target.files?.[0]);
    event.target.value = "";
  });
  byId("export").addEventListener("click", exportProject);
  byId("export-pouch").addEventListener("click", () => exportPouch(false));
  byId("export-pouch-zip").addEventListener("click", () => exportPouch(true));
  byId("editor").hidden = false;
  select(-1);
  say("");
  if (names.length) {
    byId("shape").value = names[0];
    preview(names[0]);
  }
}

start().catch((error) => say(error.message, true));
