"""Create the optional healing appearance variant inside the running Unreal Editor.

BP_Pickup_Healing_Hologram inherits BP_Pickup_Healing's gameplay and changes only
the native projection component's cosmetic opt-in. Existing assets, maps and
supply definitions are not edited. Requires the current C++ Editor build.
"""
import unreal as u

SOURCE = '/Game/Blueprints/Pickups/BP_Pickup_Healing'
DEST = '/Game/Blueprints/Pickups/BP_Pickup_Healing_Hologram'
assets = u.EditorAssetLibrary
parent = assets.load_blueprint_class(SOURCE)
if not parent:
    raise RuntimeError('Missing original healing pickup: ' + SOURCE)
original = u.get_default_object(parent).get_component_by_class(u.HALPickupProjectionComponent)
if not original:
    raise RuntimeError('Original pickup has no native projection component')
if original.get_editor_property('use_healing_hologram'):
    raise RuntimeError('Original pickup overrides the new appearance; preserve and review its defaults first')
for name in ('M_PickupHealing_Panel', 'M_PickupHealing_Ground'):
    if not assets.does_asset_exist('/Game/Assets/FX/PickupProjection/' + name):
        raise RuntimeError('Missing saved hologram material: ' + name)

if assets.does_asset_exist(DEST):
    # Never overwrite an existing variant, which might contain subsequent artist edits.
    bp = assets.load_asset(DEST)
    cdo = u.get_default_object(assets.load_blueprint_class(DEST))
    projection = cdo.get_component_by_class(u.HALPickupProjectionComponent)
    if not projection or not projection.get_editor_property('use_healing_hologram'):
        raise RuntimeError('Existing variant differs from the requested appearance; not overwritten')
else:
    factory = u.BlueprintFactory()
    factory.set_editor_property('parent_class', parent)
    bp = u.AssetToolsHelpers.get_asset_tools().create_asset(DEST.rsplit('/', 1)[1], DEST.rsplit('/', 1)[0], u.Blueprint, factory)
    if not bp:
        raise RuntimeError('Could not create variant')
    u.BlueprintEditorLibrary.compile_blueprint(bp)
    cdo = u.get_default_object(bp.generated_class())
    projection = cdo.get_component_by_class(u.HALPickupProjectionComponent)
    if not projection:
        raise RuntimeError('Variant has no inherited projection')
    projection.set_editor_property('use_healing_hologram', True)
    u.BlueprintEditorLibrary.compile_blueprint(bp)
    # Compilation reinstantiates the class; verify its final component defaults.
    cdo = u.get_default_object(bp.generated_class())
    projection = cdo.get_component_by_class(u.HALPickupProjectionComponent)
    if not projection.get_editor_property('use_healing_hologram'):
        raise RuntimeError('Variant appearance did not survive Blueprint compilation')
    if 'ERROR' in str(bp.get_editor_property('status')).upper():
        raise RuntimeError('Blueprint compilation failed')
    if not assets.save_loaded_asset(bp, only_if_is_dirty=False):
        raise RuntimeError('Could not save variant')

u.log('Saved optional healing appearance: ' + DEST)
u.log('Original pickup and supply assets retain the shared appearance and gameplay.')
