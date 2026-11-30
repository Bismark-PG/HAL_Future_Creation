"""Create the reusable gate kit and its reciprocal test pair in Fred_TestScene."""
import unreal as u


FOLDER = '/Game/Assets/ArenaMechanics/Portal'
BP_FOLDER = '/Game/Blueprints/MapMechanic'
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
        if not EDIT.connect_material_expressions(shader, '', mask, ''):
            raise RuntimeError('Failed shader output mask')
        output = mask
        if not opacity:
            output = EDIT.create_material_expression(mat, u.MaterialExpressionEyeAdaptationInverse, 120, 0)
            if not EDIT.connect_material_expressions(mask, '', output, ''):
                raise RuntimeError('Failed exposure compensation')
        if not EDIT.connect_material_property(output, '', prop):
            raise RuntimeError('Failed shader output ' + str(prop))
    EDIT.recompile_material(mat)
    save(mat)
    return mat


def lens_material():
    mat = material('M_PortalInnerRim', two_sided=True)
    position = EDIT.create_material_expression(mat, u.MaterialExpressionLocalPosition, -700, -150)
    # This slot is an annulus in the authored mesh. Only keep a thin grazing highlight on the bore.
    return finish_shader(mat, [('Pos', position)], """
float radius = length(Pos.yz);
float rim = smoothstep(2670.,2795.,radius);
float lip = 1.-smoothstep(8.,22.,abs(radius-2650.));
return float4(.12,.33,.43, .26*rim + .34*lip);
""")


def primitive_scalar(mat, name, index, default):
    node = EDIT.create_material_expression(mat, u.MaterialExpressionScalarParameter, -750, 170+index*65)
    node.set_editor_property('parameter_name', name)
    node.set_editor_property('default_value', default)
    node.set_editor_property('use_custom_primitive_data', True)
    node.set_editor_property('primitive_data_index', index)
    return (name, node)


def marker_material():
    mat = material('M_PortalFloorMark')
    position = EDIT.create_material_expression(mat, u.MaterialExpressionLocalPosition, -720, -120)
    clock = EDIT.create_material_expression(mat, u.MaterialExpressionTime, -720, 20)
    inputs = [('Pos', position), ('Clock', clock),
              primitive_scalar(mat,'BlockTime',1,-100.), primitive_scalar(mat,'BlockSide',2,1.)]
    return finish_shader(mat, inputs, """
// Coordinates in units of opening radius. The two paint marks straddle the door plane.
float2 p = Pos.xy * float2(.0250,.0036);
float face = p.x >= 0. ? 1. : -1.;
// Mirroring distance about the threshold points the two tips away from the plane on every gate.
float along = abs(p.x)-1.02;
float across = abs(p.y);
float aa = clamp(fwidth(along)+fwidth(across), .001, .025);
float stem = min(min(along+.17, .018-along), .045-across);
float head = min(along+.005, (.18-along)*.61-across);
float shape = max(stem,head);
float arrow = smoothstep(-aa,aa,shape);
float outline = smoothstep(-aa,aa,shape+.0075);
float3 paint = face>0. ? float3(.79,.258,.040) : float3(.040,.232,.68);
// An obstructed exit adds two short stop bars on the approached face, keeping the route colour readable.
float bars = min(.095-across, .009-abs(abs(abs(p.x)-.235)-.024));
float warn = smoothstep(-aa,aa,bars)*(face*BlockSide>0.) * (1.-smoothstep(.12,.38,Clock-BlockTime));
float3 mark = lerp(float3(.020,.037,.054),paint,arrow/max(.001,outline));
return float4(lerp(mark,float3(.82,.33,.055),warn), max(.94*outline,.90*warn));
""")


def membrane_material():
    # An outward-wound lens has a visible surface on each side. Cull its rear skin to blend the colour once.
    mat = material('M_PortalHoneycomb')
    position = EDIT.create_material_expression(mat, u.MaterialExpressionLocalPosition, -750, -190)
    clock = EDIT.create_material_expression(mat, u.MaterialExpressionTime, -750, -40)
    eye = EDIT.create_material_expression(mat, u.MaterialExpressionCameraVectorWS, -750, -370)
    normal = EDIT.create_material_expression(mat, u.MaterialExpressionPixelNormalWS, -750, -500)
    scene_position = EDIT.create_material_expression(mat, u.MaterialExpressionMaterialFunctionCall, -1220, -720)
    scene_position.set_editor_property('material_function', u.load_asset(
        '/Engine/Functions/Engine_MaterialFunctions02/UVs/WorldPositionBehindTranslucency'))
    behind = EDIT.create_material_expression(mat, u.MaterialExpressionTransformPosition, -900, -720)
    behind.set_editor_property('transform_source_type', u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    behind.set_editor_property('transform_type', u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
    if not EDIT.connect_material_expressions(scene_position, '', behind, ''):
        raise RuntimeError('Failed to transform the visible surface into portal space')
    strength = EDIT.create_material_expression(mat, u.MaterialExpressionScalarParameter, -900, -860)
    strength.set_editor_property('parameter_name', 'TouchStrength')
    strength.set_editor_property('default_value', 1.)
    inputs = [('Pos', position), ('Clock', clock), ('Eye', eye), ('PlaneNormal', normal),
              ('Behind', behind), ('TouchStrength', strength)]
    for slot in range(4):
        key = 'Contact' + str(slot)
        node = EDIT.create_material_expression(mat, u.MaterialExpressionVectorParameter, -750, 130+slot*185)
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', u.LinearColor(-100.,0.,0.,0.))
        node.set_editor_property('use_custom_primitive_data', True)
        node.set_editor_property('primitive_data_index', 4*slot)
        inputs.append((key, node))
    inputs.append(primitive_scalar(mat,'RoadHeight',16,-.15))
    inputs.append(primitive_scalar(mat,'OpeningCm',17,560.))
    inputs.append(primitive_scalar(mat,'DepthCm',18,112.))
    return finish_shader(mat, inputs, """
float2 p = Pos.yx*.02; // Gate right and up, measured from the axis in opening radii.
float radial = length(p);
float cover = (1.-smoothstep(.995,1.005,radial))*smoothstep(RoadHeight-.002,RoadHeight+.002,p.y);
const float cellRadius = .158;
float2 grid = p / cellRadius;
const float2 spacing = float2(1.732051,3.);
float2 a = grid-spacing*floor(grid/spacing+.5);
float2 b = grid-spacing*(floor(grid/spacing)+.5);
float2 within = dot(a,a)<dot(b,b) ? a : b;
float2 centre = (grid-within)*cellRadius;
float2 q = abs(within);
float edge = .866025-max(q.x,dot(q,float2(.5,.866025)));
float pixel = clamp(fwidth(edge),.008,.25);
float halfWidth = max(.042,.65*pixel);
float cellLine = 1.-smoothstep(halfWidth-.52*pixel,halfWidth+.52*pixel,edge);
float2 id = round((grid-within)*2./spacing);
float seed = frac(sin(dot(id,float2(17.13,59.71)))*4375.34);
float rim = smoothstep(.46,.96,length(centre));
float grazing = 1.-smoothstep(.16,.65,abs(dot(Eye,PlaneNormal)));
// The visible opaque surface can meet either skin, including the far face behind the translucent lens.
struct FPortalContact {
    float Evaluate(float3 local, float road, float radius, float depth, out float clearance) {
        float3 v = local*.02;
        float r2 = dot(v.xy,v.xy);
        clearance = (abs(v.z)-sqrt(saturate(1.-r2)))*depth;
        return smoothstep(8.,22.,(v.x-road)*radius)*(1.-smoothstep(.94*.94,.995*.995,r2))
               *(1.-smoothstep(0.,14.,clearance));
    }
};
FPortalContact contact;
float clearance;
float touch = saturate(TouchStrength)*contact.Evaluate(Behind,RoadHeight,OpeningCm,DepthCm,clearance);
float seam = touch * (1.-smoothstep(4.,20.,abs(clearance)));
// One additional depth sample at the centre of the visible hex lets its whole border react to a bumper.
float3 localCell = 50.*float3(centre.yx,sign(Pos.z)*sqrt(saturate(1.-dot(centre,centre))));
float3 worldCell = GetTranslatedWorldPosition(Parameters)+mul(localCell-Pos,GetLocalToWorld3x3(Parameters));
float4 clip = mul(float4(worldCell,1.),ResolvedView.TranslatedWorldToClip);
float2 uv = saturate(ScreenPositionToBufferUV(clip));
float4 sampleSV = float4(uv*ResolvedView.BufferSizeAndInvSize.xy,LookupDeviceZ(uv),1.);
float3 sampleLocal = DFFastMultiplyDemote(SvPositionToWorld(sampleSV),GetPrimitiveData(Parameters).WorldToLocal);
float insideView = all(abs(clip.xy)<clip.w) && dot(centre,centre)<.98;
float cellTouch = saturate(TouchStrength)*insideView*contact.Evaluate(sampleLocal,RoadHeight,OpeningCm,DepthCm,clearance);
float3 contacts[4] = {Contact0.rgb, Contact1.rgb, Contact2.rgb, Contact3.rgb};
float pulse = 0.;
[unroll] for (int i=0; i<4; ++i)
{
    float distanceToHit = length(centre-contacts[i].yz);
    float age = Clock-contacts[i].x-.22*distanceToHit;
    float envelope = smoothstep(0.,.065,age)*(1.-smoothstep(.15,.56,age));
    pulse = max(pulse,(1.-smoothstep(.17,.36,distanceToHit))*envelope);
}
// More pigment and slightly wider lines at driving angles keep the deck legible through the lens.
float stroke = cellLine*lerp(.48 + .12*rim + .09*seed + .07*grazing,.91,pulse);
float fill = .31 + .085*grazing + .045*rim + .025*seed + .13*pulse;
// Straight-alpha composition. Stacking four events can never lift the peak above a single hit.
float alpha = stroke + (1.-stroke)*fill;
float3 tint = lerp(float3(.009,.365,.48),float3(.010,.43,.48),rim);
float3 wash = lerp(tint,float3(.052,.57,.66),pulse);
float3 ink = lerp(float3(.095,.59,.64),float3(.29,.76,.83),pulse);
float3 colour = (stroke*ink+(1.-stroke)*fill*wash)/max(.001,alpha);
// A dark backing separates the mint contour from bright paintwork. Only touched cells breathe.
float localTouch = max(touch,cellTouch);
float wideLine = 1.-smoothstep(.11-.6*pixel,.11+.6*pixel,edge);
float beat = .82+.18*sin(Clock*7.+seed*.7);
float accent = saturate(.90*seam+localTouch*wideLine*beat);
colour = lerp(colour,float3(.006,.16,.22),.54*localTouch);
colour = lerp(colour,float3(.44,.89,.83),accent);
return float4(colour,lerp(alpha,.93,max(accent,.4*localTouch))*cover);
""")


def main():
    if '-HALPortalMembraneOnly' in u.SystemLibrary.get_command_line():
        membrane_material()
        return
    if '-HALPortalSurfaceOnly' in u.SystemLibrary.get_command_line():
        marker_material()
        membrane_material()
        return
    path = FOLDER + '/SM_ArenaPortalRing'
    mesh = LIB.load_asset(path) if LIB.does_asset_exist(path) else LIB.duplicate_asset(SOURCE, path)
    if not mesh:
        raise RuntimeError('Missing portal ring')
    body = mesh.get_editor_property('body_setup')
    if mesh.get_material(3).get_name() not in ('M_008_Hologram','M_PortalInnerRim'):
        raise RuntimeError('Expected the fourth slot to be the non-solid inner lens')
    rim = lens_material()
    if mesh.get_material(3) != rim or body.get_editor_property('collision_trace_flag') != u.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX:
        body.set_editor_property('collision_trace_flag', u.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
        mesh.set_material(3, rim)
        save(mesh)
    material = marker_material()
    membrane = membrane_material()
    name = 'BP_ArenaPortal'
    path = BP_FOLDER + '/' + name
    if LIB.does_asset_exist(path):
        bp = LIB.load_asset(path)
    else:
        factory = u.BlueprintFactory()
        factory.set_editor_property('parent_class', u.HALArenaPortal)
        bp = TOOLS.create_asset(name, BP_FOLDER, u.Blueprint, factory)
    defaults = u.get_default_object(bp.generated_class())
    defaults.set_editor_property('ring_asset', mesh)
    defaults.set_editor_property('marker_material', material)
    defaults.set_editor_property('membrane_material', membrane)
    u.BlueprintEditorLibrary.compile_blueprint(bp)
    save(bp)
    if '-HALPortalArtOnly' in u.SystemLibrary.get_command_line():
        return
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
