"""Create the reusable gate kit and its reciprocal test pair in Fred_TestScene."""
import unreal as u


FOLDER = '/Game/Assets/ArenaMechanics/Portal'
SOURCE = '/Game/Imported/Platformer14SciFi/Prefabs/Environment/SM_0239_PF_gate_001'
LEVEL = '/Game/Maps/Fred_TestScene'
LIB = u.EditorAssetLibrary
TOOLS = u.AssetToolsHelpers.get_asset_tools()
EDIT = u.MaterialEditingLibrary


def save(asset):
    if not LIB.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError('Failed to save ' + asset.get_path_name())


def material(name, two_sided=False):
    path = FOLDER + '/' + name
    if LIB.does_asset_exist(path):
        mat = LIB.load_asset(path)
        for node in list(EDIT.get_material_expressions(mat)):
            EDIT.delete_material_expression(mat, node)
    else:
        mat = TOOLS.create_asset(name, FOLDER, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('two_sided', two_sided)
    return mat


def finish_shader(mat, inputs, code):
    shader = EDIT.create_material_expression(mat, u.MaterialExpressionCustom, -350, 0)
    pins = []
    for key, _ in inputs:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
    shader.set_editor_property('inputs', pins)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    shader.set_editor_property('code', code)
    for key, source in inputs:
        if not EDIT.connect_material_expressions(source, '', shader, key):
            raise RuntimeError('Failed shader connection ' + key)
    for opacity in (False, True):
        mask = EDIT.create_material_expression(mat, u.MaterialExpressionComponentMask, -100, 180 if opacity else 0)
        for channel in 'rgba':
            mask.set_editor_property(channel, (channel == 'a') == opacity)
        prop = u.MaterialProperty.MP_OPACITY if opacity else u.MaterialProperty.MP_EMISSIVE_COLOR
        if not EDIT.connect_material_expressions(shader, '', mask, '') or not EDIT.connect_material_property(mask, '', prop):
            raise RuntimeError('Failed shader output ' + str(prop))
    EDIT.recompile_material(mat)
    save(mat)
    return mat


def lens_material():
    mat = material('M_PortalInnerRim', two_sided=True)
    position = EDIT.create_material_expression(mat, u.MaterialExpressionLocalPosition, -700, -150)
    clock = EDIT.create_material_expression(mat, u.MaterialExpressionTime, -700, 20)
    # Original mesh centimetres. The first solid metal starts at radius 2804; the centre stays legible.
    return finish_shader(mat, [('Pos', position), ('Clock', clock)], """
float radius = length(Pos.yz);
float edge = smoothstep(2410.,2780.,radius);
float rimStripe = 1.-smoothstep(9.,23.,abs(radius-2580.));
float phase = .5+.5*cos(4.*atan2(Pos.z,Pos.y)-Clock*2.2);
float opacity = saturate(.47*edge+.30*rimStripe);
return float4(lerp(float3(.015,.27,.46),float3(.10,.90,1.25),saturate(edge*phase+rimStripe*.5)),opacity);
""")


def marker_material():
    mat = material('M_PortalFloorMark')
    uv = EDIT.create_material_expression(mat, u.MaterialExpressionTextureCoordinate, -720, -120)
    clock = EDIT.create_material_expression(mat, u.MaterialExpressionTime, -720, 20)
    inputs = [('UV', uv), ('Clock', clock)]
    for index, (key, default) in enumerate([('PulseStart', -100.), ('Blocked', 0.)]):
        node = EDIT.create_material_expression(mat, u.MaterialExpressionScalarParameter, -720, 150+index*150)
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', default)
        node.set_editor_property('use_custom_primitive_data', True)
        node.set_editor_property('primitive_data_index', index)
        inputs.append((key, node))
    # Each lane marker faces the opening from its own side; amber only appears on a refused crossing.
    return finish_shader(mat, inputs, """
float2 p = abs(UV * 2.0 - 1.0);
float lane = abs(p.y - .62);
float stroke = abs(frac((p.x - .72 * lane)*3.3 + .12) - .5);
float marks = (1-smoothstep(.055,.105,stroke))*(1-smoothstep(.145,.17,lane))
    *smoothstep(.12,.24,p.x)*(1-smoothstep(.87,.99,p.x));
float sill = (1-smoothstep(.014,.028,p.x))*(1-smoothstep(.72,.85,p.y));
float pulse = saturate(1.-max(0.,Clock-PulseStart)/.38);
float3 dye = lerp(float3(.08,.74,.92),float3(1.,.20,.035),Blocked*pulse);
return float4(dye*(.75+2.8*pulse),saturate(max(marks,.35*sill)*(.65+.35*pulse)));
""")


def main():
    path = FOLDER + '/SM_ArenaPortalRing'
    mesh = LIB.load_asset(path) if LIB.does_asset_exist(path) else LIB.duplicate_asset(SOURCE, path)
    if not mesh:
        raise RuntimeError('Missing portal ring')
    body = mesh.get_editor_property('body_setup')
    body.set_editor_property('collision_trace_flag', u.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
    if mesh.get_material(3).get_name() not in ('M_008_Hologram','M_PortalInnerRim'):
        raise RuntimeError('Expected the fourth slot to be the non-solid inner lens')
    mesh.set_material(3,lens_material())
    save(mesh)
    material = marker_material()
    name = 'BP_ArenaPortal'
    path = FOLDER + '/' + name
    if LIB.does_asset_exist(path):
        bp = LIB.load_asset(path)
    else:
        factory = u.BlueprintFactory()
        factory.set_editor_property('parent_class', u.HALArenaPortal)
        bp = TOOLS.create_asset(name, FOLDER, u.Blueprint, factory)
    defaults = u.get_default_object(bp.generated_class())
    defaults.set_editor_property('ring_asset', mesh)
    defaults.set_editor_property('marker_material', material)
    u.BlueprintEditorLibrary.compile_blueprint(bp)
    save(bp)
    level = u.get_editor_subsystem(u.LevelEditorSubsystem)
    if not level.load_level(LEVEL):
        raise RuntimeError('Could not open Fred_TestScene')
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    existing = {a.get_actor_label(): a for a in actors.get_all_level_actors() if isinstance(a, u.HALArenaPortal)}
    pair = []
    for label, x, y, yaw in [('Portal_A', 630., 1950., 90.), ('Portal_B', 985., -2240., 135.)]:
        location = u.Vector(x, y, -.5)  # Actual top of Fred's floor collision.
        rotation = u.Rotator(0., 0., yaw)
        actor = existing.get(label) or actors.spawn_actor_from_class(bp.generated_class(), location, rotation)
        actor.set_actor_label(label)
        actor.set_folder_path('Gimmick/Portals')
        actor.set_actor_location_and_rotation(location, rotation, False, True)
        pair.append(actor)
    pair[0].set_editor_property('other_gate', pair[1])
    pair[1].set_editor_property('other_gate', pair[0])
    if not level.save_current_level():
        raise RuntimeError('Could not save Fred_TestScene')


main()
