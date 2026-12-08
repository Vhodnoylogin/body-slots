# Model Zones for Morphbench

An experimental browser add-on for authoring named spherical access zones on an opened Skyrim NIF, including the opening of a wearable potion bag. Install the [web folder](web/) through **Plugins → Load and enable** in server-backed Morphbench, then open the bag mesh from the model catalogue and select **VR Interaction Framework: Model Zones**. The Morphbench Application 0.9.1-rc.1 candidate provides direct installation ZIP export through `exports.prepareZip`. Application 0.9.0 supports model authoring and editable project downloads.

Enter a stable zone key, the model-local centre and the radius in Skyrim engine units. The XY and XZ plots show the model's bounds and one sampled rest-geometry shape. Click either plot to move the draft centre on those two axes, then select **Save zone**. Select **Export zones**, then use Morphbench's **Download** control. Open the exported JSON on the matching catalogue model to continue.

## Equip an authored potion bag

1. Open the wearable bag mesh, for example `Plants/CoinBagLarge.nif`, and save a sphere at the potion opening. Select that zone and open **Wearable potion pouch**.
2. Enter the inventory name, the mesh path relative to `Data/Meshes`, the biped slot, and the bag's body anchor and offset. The body anchor and its position/rotation place the bag; the opening centre is measured from the bag mesh origin. The defaults put the coin purse at the pelvis and use biped slot 60. Choose a biped slot that fits the equipment in the target loadout. The current ESP encoder uses printable ASCII for the inventory name.
3. Select **Export installable pouch ZIP**, then click Morphbench's **Download** button. The ZIP contains `BodyPouches.esp` and `SKSE/Plugins/bodypouches/bodypouches2.json`. Install it as an overlay for the matching Body Pouches 2 build with VR Interaction Framework. Use **Save editable pouch project** for a JSON file you can reopen in Morphbench.

The ZIP option appears only when the host advertises `exports.prepareZip`. On Morphbench 0.9.0, save the editable JSON and use the Body Pouches 2 command below to produce the same install files.

```text
python src/main/prototype/build_authored_pouch.py <project.json> --output <new-output-directory>
```

The preset replaces the runtime's bag settings. Keep a copy of any personalized preset before applying it. The generated ESP keeps the existing `BodyPouches.esp:000803` form ID, so it represents one configuration of the prototype bag. Install the source mod that supplies a custom mesh. The ESP and settings reference it by its game path.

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

`model` is the exact portable path relative to the selected Morphbench catalogue root. The add-on identifies it by matching the open scene's source path to one catalogue entry. Machine-specific paths are excluded. It does not verify the asset's content hash or resolve a winner in the game's virtual file system. The editor supports up to 32 unique stable keys. Geometry is stored as finite binary32 values. A project describes access spheres in the source model's NIF coordinates and does not contain actor or equipment handles.

The general zone project is portable authoring data. For a potion bag, the add-on and the companion compiler both produce the equipment form and map the opening to the runtime definition's slot-local `regionCenter`. The preview uses rest geometry. The exact mesh winner, the origin of a rendered NIF and behavior under game animation need a game check. The `vrif-model-zones` format remains available for other consumers.

An isolated installation of Morphbench Application 0.9.1-rc.1 (`4bed36047620cbeadbcce8d0ae74eba545071efc`) verified the Model Zones 0.3.0-dev add-on on Skyrim VR's `Plants/CoinBagLarge.nif`. Preparation left the download pending. A click on the host's Download control produced one ZIP, and both files matched the companion compiler byte for byte. This verifies the offline authoring and download path.

The [browser contract smoke](../../test/morphbench-plugin/pouch_browser_smoke.py) uses Python 3.12, Node.js with native WebSocket support, a Chromium executable, Morphbench's browser SDK, a model fixture and a temporary browser profile. Pass `--body-pouches` and `--bundle-output` to compare the ZIP request's member bytes with the Python compiler using a fixture host.

```text
python src/test/morphbench-plugin/pouch_browser_smoke.py --morphbench <Morphbench-checkout> --chromium <Chrome-executable> --project-output <new-project.json>
```
