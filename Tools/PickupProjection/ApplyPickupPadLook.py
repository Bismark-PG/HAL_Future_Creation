"""Give the pickup pads their own look. Run inside the Unreal Editor (Python) after CreatePickupProjectionAssets.py.

Edits only /Game/Data/Pickups/DA_Arena_PickupSupply: the pad plate, its thickness and the floating ring.
Idempotent; prints every value it changes as old -> new. Clocks, pool and placement are left alone.
"""
import unreal as u

DA = '/Game/Data/Pickups/DA_Arena_PickupSupply'
WANT = {
    'pad_mesh': '/Game/Imported/Platformer14SciFi/Meshes/SM_0129_platform_001',
    'pad_thickness': 8.,
    'orbit_mesh': '/Game/Imported/Platformer14SciFi/Meshes/SM_0008_Artifact_orbit_01',
    'orbit_material': '/Game/Assets/FX/PickupProjection/M_PickupPad_Orbit',
    'orbit_diameter': 460.,
    'orbit_height': 40.,
}
assets = u.EditorAssetLibrary
da = assets.load_asset(DA)
if not da:
    raise RuntimeError('Missing ' + DA)
changed = False
for key, value in WANT.items():
    if isinstance(value, str):
        value = assets.load_asset(value)
        if not value:
            raise RuntimeError('Missing asset for ' + key)
    old = da.get_editor_property(key)
    if old != value:
        show = lambda v: v.get_path_name() if isinstance(v, u.Object) else v
        print('PickupPadLook %s: %s -> %s' % (key, show(old), show(value)))
        da.set_editor_property(key, value)
        changed = True
if changed and not assets.save_loaded_asset(da, only_if_is_dirty=False):
    raise RuntimeError('Could not save ' + DA)
print('PickupPadLook ready; changed' if changed else 'PickupPadLook ready; already up to date')
