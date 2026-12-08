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


def material(name, params, code, sources=(), opaque=False, one_sided=False):
    path = KIT + '/' + name
    mat = LIB.load_asset(path) if LIB.does_asset_exist(path) else TOOLS.create_asset(name, KIT, u.Material, u.MaterialFactoryNew())
    blend = u.BlendMode.BLEND_OPAQUE if opaque else u.BlendMode.BLEND_TRANSLUCENT
    nodes = list(EDIT.get_material_expressions(mat))
    previous = next((n for n in nodes if isinstance(n, u.MaterialExpressionCustom)), None)
    if (previous and previous.get_editor_property('code').splitlines() == code.splitlines()
            and mat.get_editor_property('blend_mode') == blend and mat.get_editor_property('two_sided') == (not one_sided)):
        return mat
    for node in nodes:
        EDIT.delete_material_expression(mat, node)
    mat.set_editor_property('blend_mode', blend)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('two_sided', not one_sided)

    inputs = [('Pos', EDIT.create_material_expression(mat, u.MaterialExpressionLocalPosition, -850, -130), '')]
    source_nodes = {}
    for key, expr, output in sources:
        if expr not in source_nodes:
            source_nodes[expr] = EDIT.create_material_expression(mat, expr, -850, -260-120*len(source_nodes))
        inputs.append((key, source_nodes[expr], output))
    for index, param in enumerate(params):
        node = EDIT.create_material_expression(mat, u.MaterialExpressionScalarParameter, -850, 50 + 100 * index)
        node.set_editor_property('parameter_name', param)
        node.set_editor_property('default_value', 1. if param == 'Ink' else 0.)
        node.set_editor_property('use_custom_primitive_data', True)
        node.set_editor_property('primitive_data_index', index)
        inputs.append((param, node, ''))
    shader = EDIT.create_material_expression(mat, u.MaterialExpressionCustom, -520, 0)
    pins = []
    for key, _, _ in inputs:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
    shader.set_editor_property('inputs', pins)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    shader.set_editor_property('description', name)
    shader.set_editor_property('code', code)
    for key, node, output in inputs:
        assert EDIT.connect_material_expressions(node, output, shader, key)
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
    errors = EDIT.recompile_material(mat)
    if errors:
        raise RuntimeError(f'{name}: {errors}')
    save(mat)
    return mat


def packet_mesh(material_asset):
    path = KIT + '/SM_EnergyPulsePacket'
    if LIB.does_asset_exist(path):
        return LIB.load_asset(path)

    # The +X cap lies at 50 cm across its whole face. The actor scales this 1 m mesh to the hit box.
    # Two ridges behind that face are part of the same closed shell.
    outline = [(-.86, -1.), (.86, -1.), (1., -.83), (1., .24), (.78, .68),
               (.46, 1.), (-.46, 1.), (-.78, .68), (-1., .24), (-1., -.83)]
    stations = [(-50., .68), (-41., .78), (-32., .90), (-26., .90), (-20., .80),
                (-12., .82), (-1., .96), (4., .96), (10., .85), (17., .88),
                (34., 1.), (41., 1.), (50., .97)]
    vertices, uv, triangles = [], [], []
    n = len(outline)
    for row, (x, radius) in enumerate(stations):
        for j, (y, z) in enumerate(outline):
            vertices.append(u.Vector(x, 50.*radius*y, 50.*radius*z))
            uv.append(u.Vector2D(1., j/n))
            if row:
                a = (row-1)*n + j
                b = (row-1)*n + (j+1)%n
                triangles.extend((u.IntVector(a, a+n, b), u.IntVector(b, a+n, b+n)))
    for row in (0, len(stations)-1):
        center = len(vertices)
        vertices.append(u.Vector(stations[row][0], 0., 0.))
        uv.append(u.Vector2D(0., .5))
        for j in range(n):
            a, b = row*n+j, row*n+(j+1)%n
            triangles.append(u.IntVector(center, b, a) if row else u.IntVector(center, a, b))
    buffers = u.GeometryScriptSimpleMeshBuffers()
    buffers.vertices, buffers.uv0, buffers.triangles = vertices, uv, triangles
    dynamic = u.DynamicMesh()
    u.GeometryScript_MeshEdits.append_buffers_to_mesh(dynamic, buffers)
    if not u.GeometryScript_MeshQueries.get_is_closed_mesh(dynamic):
        raise RuntimeError('Pulse shell must enclose the core')
    u.GeometryScript_Normals.set_per_face_normals(dynamic)
    options = u.GeometryScriptCreateNewStaticMeshAssetOptions()
    options.enable_collision = False
    options.enable_recompute_normals = False
    options.enable_recompute_tangents = True
    mesh, result = u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(dynamic, path, options)
    if not mesh or result != u.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Cannot create ' + path)
    mesh.set_material(0, material_asset)
    save(mesh)
    return mesh


def build():
    LIB.make_directory(KIT)
    ring_path = KIT + '/SM_EnergyPulseRing'
    if LIB.does_asset_exist(ring_path):
        ring = LIB.load_asset(ring_path)
    else:
        ring = LIB.duplicate_asset('/Game/Imported/Platformer14SciFi/Prefabs/Decorations/SM_0206_PF_halo_001', ring_path)
        save(ring)
    assert ring and ring.get_material(2).get_name() == 'M_005_Emission'
    time_input = ('FlowTime', u.MaterialExpressionTime, '')
    ring_light = material('M_EnergyPulseRingLight', ['Glow', 'ClockOffset'], """
float2 radial = 2. * (Pos.xy - BoundsMin.xy) / max(BoundsSize.xy, 1.) - 1.;
float radius = length(radial);
float angle = atan2(radial.y, radial.x) / 6.2831853;
float phase = frac(angle - (FlowTime + ClockOffset)*.155 - Glow*Glow*.42);
float second = frac(phase + .54);
float firstHead = exp2(-phase*phase*310.);
float secondHead = exp2(-second*second*420.);
float sweep = max(firstHead, secondHead*.72);
float wake = max(exp2(-phase*10.), exp2(-second*12.)*.68);
float band = exp2(-pow((radius-.922)/.034, 2.));
float inlay = band + .55*exp2(-pow((radius-.984)/.018, 2.));
float ink = saturate((.32 + .67*inlay)*(.18 + .86*wake) + .20*sweep + .43*Glow);
float3 tint = lerp(float3(.44,.11,.015), float3(1.85,.68,.11), saturate(wake + .48*Glow));
tint = lerp(tint, float3(2.65,1.42,.44), saturate(inlay*(.82*sweep+.48*Glow)));
return float4(tint, ink);
""", (time_input, ('BoundsMin', u.MaterialExpressionObjectLocalBounds, 'Min'),
      ('BoundsSize', u.MaterialExpressionObjectLocalBounds, 'Extents')), one_sided=True)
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
    field = material('M_EnergyPulseCharge', ['Charge', 'Flash', 'Disperse', 'ClockOffset'], """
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
// Two broad moving folds cross the aperture. The material clock keeps running between shots.
float t = (FlowTime + ClockOffset)*.82;
float2 q = p/.637;
float inner = 1.-smoothstep(.90,1.,length(q));
float upper = .25 + .20*sin(2.7*q.x-t) + .06*sin(4.1*q.x+.64*t);
float lower = -.30 + .17*sin(2.4*q.x+.71*t+1.3) + .07*sin(4.8*q.x-t);
float d1 = q.y-upper;
float d2 = q.y-lower;
float w1=.102+.035*cos(2.3*q.x-t);
float w2=.090+.030*cos(2.0*q.x+.71*t);
float flow1=1.-smoothstep(w1-.025,w1+.037,abs(d1));
float flow2=1.-smoothstep(w2-.021,w2+.035,abs(d2));
float broad=max(flow1,.88*flow2);
float crest=max(exp2(-pow((d1-.65*w1)/.038,2.)),.84*exp2(-pow((d2+.58*w2)/.038,2.)));
float highlight=crest*(.42+.58*pow(.5+.5*cos(3.8*q.x-t),2.));
float3 copper=lerp(float3(.23,.058,.012),float3(.99,.31,.041),broad);
float4 circulating=float4(lerp(copper,float3(1.96,.82,.20),highlight),
                          (.22+.40*broad+.22*highlight)*inner);
if (Charge < 0.) return circulating;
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
return lerp(circulating,float4(color,alpha),smoothstep(0.,.6,Charge));
""", (time_input,))
    packet = material('M_EnergyPulsePacket', ['Travel'], """
float3 p=Pos*.02;
float2 yz=p.yz;
float hotTime=Travel*2.5;
float2 warp=float2(sin(3.3*p.z+.8*sin(2.7*p.y+hotTime)),
                   cos(3.5*p.y-1.6*p.z-.9*hotTime));
if (abs(p.x)>.996)
{
    // Warped cells make the interior look refractive; UV.x follows the actual polygon outline.
    float2 uv=yz*float2(2.8,2.3) + .39*warp + float2(.27,-.36)*Travel;
    float2 cell=floor(uv), f=frac(uv);
    float closest=8., second=8.;
    [unroll] for (int j=-1;j<=1;++j)
    {
        [unroll] for (int i=-1;i<=1;++i)
        {
            float2 grid=float2(i,j);
            float3 h=frac((cell+grid).xyx*float3(.1031,.1030,.0973));
            h+=dot(h,h.yzx+33.33);
            float2 offset=.16+.68*frac((h.xx+h.yz)*h.zy);
            float2 delta=grid+offset-f;
            float dist=dot(delta,delta);
            second=min(second,max(closest,dist));
            closest=min(closest,dist);
        }
    }
    float gap=sqrt(second)-sqrt(closest);
    float refractLine=exp2(-gap*24.);
    float plume=.5+.5*sin(4.3*p.y-2.2*p.z+1.65*warp.y+hotTime);
    float core=exp2(-2.6*dot(yz-float2(-.12,-.24),yz-float2(-.12,-.24)));
    float3 cap=lerp(float3(.23,.039,.010),float3(1.26,.31,.026),
                    saturate(.13+.42*plume+.45*core+.20*exp2(-8.*gap)));
    cap=lerp(cap,float3(2.18,.89,.14),refractLine*(.37+.56*core));
    cap=lerp(cap,float3(1.50,.42,.041),smoothstep(.90,.95,FaceUV.x));
    cap=lerp(cap,float3(2.90,1.49,.43),smoothstep(.958,.986,FaceUV.x));
    return float4(cap*(p.x>0. ? 1. : .48),.97);
}
// A dark return behind each physical ridge separates the shoulders from the striking face.
float ridges=max(exp2(-pow((p.x+.58)/.086,2.)), exp2(-pow((p.x-.035)/.072,2.)));
float groove=max(exp2(-pow((p.x+.38)/.15,2.)),exp2(-pow((p.x-.20)/.14,2.)));
float facet=.20+.61*saturate(NormalWS.z)+.19*saturate(abs(dot(normalize(Eye),normalize(NormalWS))));
float layers=.5+.5*sin(4.3*p.y+5.7*p.z+2.4*p.x+warp.x+.65*hotTime);
float3 flank=lerp(float3(.15,.031,.009),float3(.74,.162,.016),facet*(.49+.51*layers));
flank=lerp(flank,float3(.18,.034,.008),.76*groove);
flank=lerp(flank,float3(1.65,.43,.040),ridges*(.67+.33*facet));
flank=lerp(flank,float3(1.78,.58,.084),smoothstep(.66,.88,p.x)*(.58+.42*facet));
return float4(flank,.96);
""", (('FaceUV', u.MaterialExpressionTextureCoordinate, ''),
      ('Eye', u.MaterialExpressionCameraVectorWS, ''),
      ('NormalWS', u.MaterialExpressionPixelNormalWS, '')), one_sided=True)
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
               packet_asset=packet_mesh(packet),
               spark_material=u.load_asset('/Game/Assets/FX/ArenaNight/M_StageSparkJet'))
    changed = False
    for key, asset in art.items():
        if not asset:
            raise RuntimeError('Missing pulse art for ' + key)
        if defaults.get_editor_property(key) != asset:
            defaults.set_editor_property(key, asset)
            changed = True
    if changed:
        u.BlueprintEditorLibrary.compile_blueprint(bp)
        save(bp)
    u.log('ENERGY_PULSE_ART_READY ' + bp.get_path_name())


build()
