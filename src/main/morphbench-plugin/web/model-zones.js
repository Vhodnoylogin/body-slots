"use strict";

const ModelZones = (() => {
  const format = "vrif-model-zones";
  const pouchFormat = "vrif-potion-pouch";
  const units = "skyrim-engine-unit";
  const space = "nif-model-local";
  const maxZones = 32;
  const maxProjectBytes = 64 * 1024;
  const keyPattern = /^[A-Za-z0-9][A-Za-z0-9_.\/-]{0,62}$/;

  function normalizedPath(value) {
    return typeof value === "string" ? value.replace(/\\/g, "/").toLowerCase() : "";
  }

  function portablePath(value) {
    return typeof value === "string" && [...value].length <= 240 && /\.nif$/i.test(value) &&
      !/[\\:\u0000-\u001f\u007f]/.test(value) &&
      value.split("/").every((part) => part && part !== "." && part !== "..");
  }

  function parseProject(bytes) {
    if (bytes.byteLength > maxProjectBytes) throw new Error("Project exceeds 64 KiB");
    const text = new TextDecoder("utf-8", { fatal: true }).decode(bytes);
    const project = JSON.parse(text);
    const objectKeys = [];
    // JSON.parse above establishes syntax. Scan complete string tokens and
    // braces so an escaped property name cannot conceal a duplicate.
    for (const [token, name, colon] of text.matchAll(/("(?:[^"\\]|\\.)*")(\s*:)?|[{}]/gs)) {
      if (token === "{") objectKeys.push(new Set());
      else if (token === "}") objectKeys.pop();
      else if (colon) {
        const key = JSON.parse(name);
        const keys = objectKeys.at(-1);
        if (keys.has(key)) throw new Error("Duplicate project field");
        keys.add(key);
      }
    }
    return project;
  }

  function modelFrom(scene, catalog) {
    const source = normalizedPath(scene?.summary?.nif);
    if (!scene?.open || !source || !Array.isArray(catalog?.entries)) return null;
    const matches = catalog.entries.filter((row) => normalizedPath(row?.nif) === source);
    if (matches.length !== 1 || !portablePath(matches[0].name)) return null;
    const catalogPath = matches[0].name;
    if (catalog.entries.filter((row) => normalizedPath(row?.name) === normalizedPath(catalogPath)).length !== 1) {
      return null;
    }
    return { catalogPath, sourcePath: source };
  }

  function exact(object, keys) {
    return object !== null && typeof object === "object" && !Array.isArray(object) &&
      Object.keys(object).length === keys.length && keys.every((key) => Object.hasOwn(object, key));
  }

  function coordinate(value) {
    return Number.isFinite(value) && Math.abs(value) <= 1_000_000;
  }

  function zone(value) {
    if (!exact(value, ["key", "center", "radius"]) || typeof value.key !== "string" ||
        value.key !== value.key.trim() || !keyPattern.test(value.key) || !Array.isArray(value.center) || value.center.length !== 3 ||
        !value.center.every(coordinate) || !coordinate(value.radius) || Math.fround(value.radius) <= 0) {
      return null;
    }
    return { key: value.key, center: value.center.map(Math.fround), radius: Math.fround(value.radius) };
  }

  function project(catalogPath, zones) {
    return { format, version: 1, units, space, model: catalogPath, zones };
  }

  function read(value, catalogPath) {
    if (!exact(value, ["format", "version", "units", "space", "model", "zones"]) ||
        value.format !== format || value.version !== 1 || value.units !== units ||
        value.space !== space || !portablePath(value.model) || !Array.isArray(value.zones) ||
        value.zones.length > maxZones) return { error: "invalidFile" };
    if (normalizedPath(value.model) !== normalizedPath(catalogPath)) return { error: "wrongModel" };
    const zones = value.zones.map(zone);
    if (zones.some((entry) => !entry) || new Set(zones.map((entry) => entry.key)).size !== zones.length) {
      return { error: "invalidFile" };
    }
    return { zones };
  }

  function printable(value, maxLength) {
    return typeof value === "string" && value.length > 0 && value.length <= maxLength &&
      value === value.trim() && /^[\x20-\x7e]+$/.test(value);
  }

  function meshPath(value) {
    return printable(value, 191) && portablePath(value) && !value.includes("..") && !/[<>"|?*]/.test(value) &&
      !/^(?:data\/)?meshes\//i.test(value) && value.split("/").every((part) => !/[. ]$/.test(part));
  }

  function meshFromCatalog(catalogPath) {
    const candidate = catalogPath.replace(/^(?:Data\/)?Meshes\//i, "");
    return meshPath(candidate) ? candidate : "";
  }

  function vector(value, limit) {
    return Array.isArray(value) && value.length === 3 &&
      value.every((number) => Number.isFinite(number) && Math.abs(number) <= limit);
  }

  function pouchProject(model, mesh, equipment, placement, accessZone) {
    const sphere = zone(accessZone);
    if (!portablePath(model) || !meshPath(mesh) ||
        !exact(equipment, ["name", "bipedSlot"]) || !printable(equipment.name, 80) ||
        !Number.isInteger(equipment.bipedSlot) || equipment.bipedSlot < 30 || equipment.bipedSlot > 61 ||
        !exact(placement, ["anchor", "position", "rotationDegrees"]) || !printable(placement.anchor, 95) ||
        !vector(placement.position, 500) || !vector(placement.rotationDegrees, 360) ||
        !sphere || !vector(accessZone.center, 500) || accessZone.radius < 1 || accessZone.radius > 50) {
      return null;
    }
    return {
      format: pouchFormat, version: 1, units, space, model, mesh,
      equipment: { ...equipment },
      placement: { anchor: placement.anchor, position: placement.position.map(Math.fround),
        rotationDegrees: placement.rotationDegrees.map(Math.fround) },
      zone: sphere,
    };
  }

  function readPouch(value, catalogPath) {
    if (!exact(value, ["format", "version", "units", "space", "model", "mesh", "equipment", "placement", "zone"]) ||
        value.format !== pouchFormat || value.version !== 1 || value.units !== units || value.space !== space) {
      return { error: "invalidPouch" };
    }
    const pouch = pouchProject(value.model, value.mesh, value.equipment, value.placement, value.zone);
    if (!pouch) return { error: "invalidPouch" };
    if (normalizedPath(pouch.model) !== normalizedPath(catalogPath)) return { error: "wrongModel" };
    return { pouch };
  }

  return { modelFrom, normalizedPath, zone, project, read, parseProject, maxZones, maxProjectBytes,
    meshFromCatalog, pouchFormat, pouchProject, readPouch };
})();
