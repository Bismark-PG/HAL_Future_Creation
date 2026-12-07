"""Build the editable pulse art and configure its independent Blueprint in Unreal Editor."""
import unreal as u


KIT = '/Game/Assets/ArenaMechanics/EnergyPulse'
BP_DIR = '/Game/Blueprints/MapMechanic'
LIB = u.EditorAssetLibrary
EDIT = u.MaterialEditingLibrary
TOOLS = u.AssetToolsHelpers.get_asset_tools()


def save(asset):
    if not LIB.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError('Could not save ' + asset.get_path_name())


def material(name, params, code, opaque=False, view=False):
    path = KIT + '/' + name
    mat = LIB.load_asset(path) if LIB.does_asset_exist(path) else TOOLS.create_asset(name, KIT, u.Material, u.MaterialFactoryNew())
    for node in list(EDIT.get_material_expressions(mat)):
        EDIT.delete_material_expression(mat, node)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_OPAQUE if opaque else u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('two_sided', not view)

    inputs = [('Pos', EDIT.create_material_expression(mat, u.MaterialExpressionLocalPosition, -850, -130))]
    if view:
        inputs += [('Eye', EDIT.create_material_expression(mat, u.MaterialExpressionCameraVectorWS, -850, -280)),
                   ('NormalWS', EDIT.create_material_expression(mat, u.MaterialExpressionPixelNormalWS, -850, -420))]
    for index, param in enumerate(params):
        node = EDIT.create_material_expression(mat, u.MaterialExpressionScalarParameter, -850, 50 + 100 * index)
        node.set_editor_property('parameter_name', param)
        node.set_editor_property('default_value', 1. if param == 'Ink' else 0.)
        node.set_editor_property('use_custom_primitive_data', True)
        node.set_editor_property('primitive_data_index', index)
        inputs.append((param, node))
    shader = EDIT.create_material_expression(mat, u.MaterialExpressionCustom, -520, 0)
    pins = []
    for key, _ in inputs:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
    shader.set_editor_property('inputs', pins)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    shader.set_editor_property('description', name)
    shader.set_editor_property('code', code)
    for key, node in inputs:
        assert EDIT.connect_material_expressions(node, '', shader, key)
    for alpha in ([False] if opaque else [False, True]):
        mask = EDIT.create_material_expression(mat, u.MaterialExpressionComponentMask, -180, 180 if alpha else 0)
        for channel in 'rgba':
            mask.set_editor_property(channel, (channel == 'a') == alpha)
        assert EDIT.connect_material_expressions(shader, '', mask, '')
        output = mask
        if not alpha:
            output = EDIT.create_material_expression(mat, u.MaterialExpressionEyeAdaptationInverse, 60, 0)
            assert EDIT.connect_material_expressions(mask, '', output, '')
        assert EDIT.connect_material_property(output, '', u.MaterialProperty.MP_OPACITY if alpha else u.MaterialProperty.MP_EMISSIVE_COLOR)
    EDIT.recompile_material(mat)
    save(mat)
    return mat


def build():
    LIB.make_directory(KIT)
    ring_path = KIT + '/SM_EnergyPulseRing'
    ring = LIB.load_asset(ring_path) if LIB.does_asset_exist(ring_path) else LIB.duplicate_asset(
        '/Game/Imported/Platformer14SciFi/Prefabs/Decorations/SM_0206_PF_halo_001', ring_path)
    assert ring and ring.get_material(2).get_name() == 'M_005_Emission'
    save(ring)
    ring_light = material('M_EnergyPulseRingLight', ['Glow'], """
float3 idle = float3(.035,.24,.53);
return float4(lerp(idle,float3(2.15,.61,.095),saturate(Glow)),1.);
""", opaque=True)
    lane = material('M_EnergyPulseLane', ['Charge', 'Cleared', 'Ink'], """
// Local plane axes run from the wall to the stop line, and across the lane.
float x = saturate(Pos.x*.01+.5);
float y = Pos.y*.02;
float ay = abs(y);
float aa = clamp(fwidth(y),.002,.024);
float dash = abs(frac(x*12.-.05)-.5);
float sides = smoothstep(.925-aa,.945+aa,ay) * (1.-smoothstep(.979-aa,.994,ay));
float guide = sides * (1.-smoothstep(.30,.34,dash));
float corner = max(sides*smoothstep(.86,.87,x),smoothstep(.962,.971,x)*(1.-smoothstep(.988,.997,x))*smoothstep(.60,.62,ay));
float laneOn = smoothstep(Cleared-.008,Cleared+.008,x);
float edge = max(guide*laneOn,corner);
float tileX = 1.-smoothstep(.023,.029,abs(x-.076));
float band = (y+.49)/.98*4.;
float tile = tileX * (1.-smoothstep(.47,.50,abs(frac(band)-.5))) * (ay<.49) * (Cleared<.045);
float fill = 1.-smoothstep(Charge*4.-.035,Charge*4.+.035,band);
float shade = max(sides*.46*laneOn, .18*pow(ay,7.)*laneOn);
float alpha = max(max(edge*.95,tile*.92),shade*.46) * Ink;
float3 amber = lerp(float3(.89,.27,.026),float3(1.62,.55,.09),Charge);
float3 c = lerp(float3(.085,.051,.026),amber,saturate(edge));
c = lerp(c,lerp(float3(.19,.095,.034),float3(1.9,.68,.12),fill),tile);
return float4(c,alpha);
""")
    field = material('M_EnergyPulseCharge', ['Charge', 'Flash', 'Disperse'], """
float2 p = float2(Pos.y,-Pos.x)*.02;
float r = max(.001,length(p));
float a = atan2(p.y,p.x);
if (Disperse>=0.)
{
    float t=saturate(Disperse);
    float rough=.018*sin(a*7.+t*5.)+.012*sin(a*13.-t*9.);
    float outer=exp(-abs(r-(.59+.30*t+rough))*38.);
    float inner=exp(-abs(r-(.30+.46*t-rough))*35.);
    float broken=smoothstep(-.47,.30,cos(a*6.+sin(a*3.)+t*5.));
    float rays=pow(saturate(.5+.5*cos(a*19.+2.*sin(a*4.))),13.)*
               smoothstep(.39+.2*t,.47+.2*t,r)*(1.-smoothstep(.69+.22*t,.79+.2*t,r));
    float arcs=outer*(.20+.80*broken)+inner*(1.-.72*broken)+.72*rays;
    float hot=saturate(outer*broken+.84*inner+.5*rays);
    float3 tint=lerp(float3(1.05,.17,.014),float3(2.75,1.18,.26),hot);
    return float4(tint,saturate(arcs*1.75)*(1.-smoothstep(.17,1.,t)));
}
float clock = Charge*.9 + Charge*Charge*1.9;
float coils = pow(saturate(.5+.5*cos(a*5.+r*14.+clock*7.)),5.);
float streak = pow(saturate(.5+.5*cos(a*9.-r*19.-clock*6.)),13.);
float field = (1.-smoothstep(.54,.675,r))*(.17+.32*Charge+.38*coils+.13*streak);
float core = exp(-r*r*lerp(115.,48.,Charge));
float hot = exp(-r*r*lerp(430.,140.,Charge));
float arc = exp(-abs(r-.667)*100.)*(.38+.62*pow(.5+.5*cos(8.*a-clock*5.),2.));
float lip = exp(-abs(r-.708)*170.);
float released = Flash>=0. ? pow(1.-saturate(Flash),2.) : 1.;
float alpha = saturate(field+arc*.84+lip*.59+core*.90)*released;
float3 color = lerp(float3(.66,.12,.012),float3(1.9,.53,.036),saturate(coils+core+arc));
color = lerp(color,float3(2.9,1.60,.47),saturate(hot+.27*arc+.19*lip));
return float4(color,alpha);
""")
    packet = material('M_EnergyPulsePacket', ['Travel'], """
float3 p=Pos*.02;
float facing = saturate(abs(dot(normalize(Eye),normalize(NormalWS))));
float rim = pow(1.-facing,2.8);
float theta = atan2(p.z,p.y);
float ripple = sin(theta*3.+p.x*5.-Travel*13.)*.045;
float bands = max(exp(-abs(p.x+.42+ripple)*20.),exp(-abs(p.x-.30+ripple)*23.));
float filaments = pow(.5+.5*cos(theta*5.+p.x*9.-Travel*17.),6.);
float core = pow(facing,4.)*(.83+.17*cos(p.x*7.-Travel*14.));
float alpha = saturate(.16+.20*filaments+.62*bands+.58*rim+.85*core);
float3 tint = lerp(float3(.74,.11,.008),float3(1.76,.47,.036),saturate(bands+rim+filaments*.3));
tint = lerp(tint,float3(3.15,1.82,.62),saturate(core+.85*bands+.52*rim));
return float4(tint,alpha);
""", view=True)
    bp_path = BP_DIR + '/BP_EnergyPulse'
    if LIB.does_asset_exist(bp_path):
        bp = LIB.load_asset(bp_path)
    else:
        factory = u.BlueprintFactory()
        factory.set_editor_property('parent_class', u.HALEnergyPulse)
        bp = TOOLS.create_asset('BP_EnergyPulse', BP_DIR, u.Blueprint, factory)
    defaults = u.get_default_object(bp.generated_class())
    art = dict(ring_asset=ring, ring_light_material=ring_light, lane_material=lane, field_material=field,
               packet_material=packet, plane_asset=u.load_asset('/Engine/BasicShapes/Plane'),
               packet_asset=u.load_asset('/Engine/BasicShapes/Sphere'),
               spark_material=u.load_asset('/Game/Assets/FX/ArenaNight/M_StageSparkJet'))
    for key, asset in art.items():
        if not asset:
            raise RuntimeError('Missing pulse art for ' + key)
        defaults.set_editor_property(key, asset)
    u.BlueprintEditorLibrary.compile_blueprint(bp)
    save(bp)
    u.log('ENERGY_PULSE_ART_READY ' + bp.get_path_name())


build()
