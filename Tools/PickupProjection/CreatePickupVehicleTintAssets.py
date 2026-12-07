"""Author the car tint shown after a pickup is taken. Idempotent: reruns rebuild the material and rewrite the recipes in place.

Run inside the Unreal Editor (Python). Creates/updates:
  /Game/Assets/FX/Materials/M_FX_PickupTint_Overlay         standalone status overlay: tint, rim light and one pattern per pickup
  /Game/Assets/FX/Materials/M_FX_PickupCrystal_Overlay      ram guard only: a crystal shell that grows from the nose and fuses into one piece
  /Game/Data/StatusFX/DA_StatusFX_Pickup{Heal,Energy,Guard,Boost}  one recipe per pickup, in the pickup's own colour
  /Game/Data/StatusFX/DA_VehicleStatusFX_Default            gains the four State.Visual.Pickup.* entries, other entries untouched
  /Game/Assets/FX/Materials/M_FX_PickupMote, MI_FX_PickupMote_* one sprite material, one shape per pickup's particles
Healing and energy are played as a short local flash by the pickup; ram guard and boost follow the tag their own GE grants.

Each recipe also carries one particle layer around the car. Its Niagara system (/Game/Assets/FX/NS_StatusFX_Pickup*) is not
made here: run this script once for the sprite materials, build the systems from PickupVehicleParticles.json, then run it
again to attach them. A recipe whose system is missing is saved without particles and reported.
"""
import unreal as u

MATERIALS = '/Game/Assets/FX/Materials'
DATA = '/Game/Data/StatusFX'
OVERLAY = 'M_FX_PickupTint_Overlay'
CATALOG = DATA + '/DA_VehicleStatusFX_Default'
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary

# LP is the car's local position in cm (X forward), so every pattern rides with the body. Fres is 0 facing the camera, 1 at the silhouette.
# FX_Intensity is the status system's fade envelope, FX_Age the seconds since this tint started.
# The fill stays thin so the car's own seat colour still reads; the rim carries most of the pickup colour.
# Style: 0 heal, bands rising up the body; 1 energy, crackling cells; 2 hexagon plating (unused: ram guard has its own material); 3 speed boost, stripes running to the tail.
SHADER = """
float k0=1.-saturate(abs(Style)); float k1=1.-saturate(abs(Style-1.)); float k2=1.-saturate(abs(Style-2.)); float k3=1.-saturate(abs(Style-3.));
float heal=.5+.5*sin(LP.z*.08-FX_Age*9.);
float2 cell=floor(LP.xy*.06)+floor(FX_Age*18.);
float crackle=step(.6,frac(sin(dot(cell,float2(12.9898,78.233)))*43758.5453));
float2 hs=float2(1.,1.7320508);
float2 hp=LP.xy/22.;
float2 ha=hp-hs*floor(hp/hs)-hs*.5;
float2 hb=hp-hs*.5-hs*floor((hp-hs*.5)/hs)-hs*.5;
float2 hg=abs(dot(ha,ha)<dot(hb,hb)?ha:hb);
float hex=smoothstep(.40,.47,max(dot(hg,hs*.5),hg.x));
float stripes=step(.5,frac(LP.x*.02+FX_Age*3.));
float pat=k0*heal*.6+k1*crackle*.8+k2*hex+k3*stripes*.6;
float flash=exp(-FX_Age*10.);
float a=saturate(Fill+.5*pat+Fres*.9+flash*.6);
float3 col=lerp(TintColor*(.7+1.3*Fres+.8*pat),float3(1.6,1.6,1.6),flash*.8);
return float4(col*Glow,a*FX_Intensity*Opacity*(1.-.5*FX_Residue));
"""
# Ram guard: every vertex of the overlay is moved onto an arch over the car's bounds, so the shield stands off the body rather
# than lying on it. Seen from above it is a pair of brackets, one down each side of the car, bulging outwards at mid length:
# each side has a thick bright plate along its outer edge, and from the plates the colour thins towards the car's centre line
# until it is nearly clear, so the two sides read as one piece. Nose and tail are left open.
# It crystallises from both sides towards the centre line in hexagons laid over the arch: each appears whole, glows white with
# bright edges, then the edges fade and it is part of the one piece. No hexagon pattern is left once the sweep has passed.
# U is the arch unrolled flat, in cm: x along the car, y across it from the centre line, running on down the side walls.
# N is the arch's own flat face normal, V the view vector. Bmin/Bmax are the local bounds of the mesh it is drawn on (the recipe's shell mesh, fitted to the car).
# SeedSeconds is the wait before the first hexagons, SweepSeconds the run from the sides to the centre line.
CRYSTAL = 'M_FX_PickupCrystal_Overlay'
SHELL = '/Engine/BasicShapes/Sphere'
CRYSTAL_SHADER = """
float3 sc=float3(length(TransformLocalVectorToWorld(Parameters,float3(1.,0.,0.))),length(TransformLocalVectorToWorld(Parameters,float3(0.,1.,0.))),length(TransformLocalVectorToWorld(Parameters,float3(0.,0.,1.))));
float3 e=max((Bmax-Bmin)*.5,1.)*sc;
float2 hs=float2(1.,1.7320508); float2 hp=U.xy/max(CellSize,1.);
float2 ha=hp-hs*floor(hp/hs)-hs*.5;
float2 hb=hp-hs*.5-hs*floor((hp-hs*.5)/hs)-hs*.5;
float2 hg=dot(ha,ha)<dot(hb,hb)?ha:hb;
float2 hc=(hp-hg)*max(CellSize,1.); float2 ag=abs(hg);
float hd=max(dot(ag,hs*.5),ag.x);
float h1=frac(sin(dot(floor(hc+.5),float2(12.9898,78.233)))*43758.5453);
float xc=hc.x/(e.x*EndX);
float vc=saturate(abs(hc.y)/(e.y*lerp(EndWidth,MidWidth,saturate(1.-xc*xc))));
float a=FX_Age-(SeedSeconds+(1.-vc)*SweepSeconds+h1*.03);
float grow=saturate(a/.07); float merge=saturate((a-.08)/.1);
float shard=step(0.,a)*step(hd,.06+grow*.5);
float seam=smoothstep(.40,.48,hd)*(1.-merge);
float hot=1.-saturate(a/.12);
float done=SeedSeconds+SweepSeconds+.06;
float close=exp(-pow((FX_Age-done)/.05,2.));
float xn=U.x/(e.x*EndX); float bulge=saturate(1.-xn*xn);
float v=saturate(abs(U.y)/(e.y*lerp(EndWidth,MidWidth,bulge)));
float vin=1.-PlateThickness*bulge;
float plate=smoothstep(vin-.015,vin+.015,v);
float edge=smoothstep(.035,.0,abs(v-vin))*bulge;
float thin=lerp(MidOpacity,EdgeOpacity,pow(saturate(v/max(vin,.01)),GradientPower));
float ends=smoothstep(0.,max(EndFade,.01),1.-abs(xn));
float3 vv=normalize(V); float3 nn=normalize(N+1e-6); nn=dot(nn,vv)<0.?-nn:nn;
float rim=pow(1.-saturate(dot(nn,vv)),2.);
float white=saturate(hot*.9+seam+close*.5*v+edge*.7);
float alpha=saturate(lerp(thin,PlateOpacity,plate)+rim*.3*v+white*.8)*shard*ends;
float3 col=TintColor*(.7+.5*plate+.8*rim)+float3(1.5,1.5,1.5)*white;
return float4(col*Glow,alpha*FX_Intensity*Opacity*(1.-.5*FX_Residue));
"""
CRYSTAL_SCALARS = [('FX_Intensity', 0.), ('FX_Age', 0.), ('FX_Residue', 0.), ('Glow', 1.3), ('Opacity', .9),
                   ('PlateOpacity', .8), ('PlateThickness', .22), ('EdgeOpacity', .5), ('MidOpacity', .03), ('GradientPower', 1.6),
                   ('EndFade', .12), ('CellSize', 26.), ('SeedSeconds', .05), ('SweepSeconds', .3)]
# The arch's outline, in half-lengths of the car's bounds from their centre. It runs from -EndX to EndX along the car. Its half
# width is EndWidth at the two ends and MidWidth at mid length. Roof is its height above the centre, Floor how far it goes down,
# Slope how far the roof has dropped by the time it reaches the side walls (0 flat, 1 down to mid height).
CRYSTAL_SHAPE = [('EndX', 1.4), ('EndWidth', 1.1), ('MidWidth', 1.9), ('Roof', 1.25), ('Floor', 1.), ('Slope', .15)]
# P: where a point of the body lands on the arch, in the car's own space.
CASE = """
float3 c=(Bmin+Bmax)*.5; float3 e=max((Bmax-Bmin)*.5,1.);
float3 d=(LP-c)/e;
float xs=lerp(-EndX,EndX,saturate((d.x+1.)*.5));
float xk=xs/max(EndX,.01);
float w=lerp(EndWidth,MidWidth,saturate(1.-xk*xk));
float2 dir=d.yz; float dl=length(dir); dir=dl>1e-3?dir/dl:float2(0.,1.);
float a=abs(dir.x)/max(w,1e-3);
float t=1./max(a,1e-4);
if(dir.y>0.){t=min(t,1./max(dir.y/max(Roof,1e-3)+Slope*a,1e-4));}else{t=min(t,1./max(-dir.y/max(Floor,1e-3),1e-4));}
float3 P=c+e*float3(xs,dir.x*t,dir.y*t);
"""
CASE_OFFSET = CASE + "return P-LP;"
# Flat per face, from how the arch's own surface runs across the screen.
CASE_NORMAL = CASE + "return cross(ddx(P),ddy(P));"
# The arch unrolled: across the roof, then on down the wall by however far the point sits below the roof's edge.
# Measured in world cm, so the hexagons keep their size whatever the mesh's own scale is.
CASE_UNROLLED = CASE + "float3 sc=float3(length(TransformLocalVectorToWorld(Parameters,float3(1.,0.,0.))),length(TransformLocalVectorToWorld(Parameters,float3(0.,1.,0.))),length(TransformLocalVectorToWorld(Parameters,float3(0.,0.,1.)))); float3 es=e*sc; float side=dir.x<0.?-1.:1.; float drop=abs(dir.x*t)>=w-1e-3?max(Roof*(1.-Slope)-dir.y*t,0.)*es.z:0.; return float3(es.x*xs,side*(abs(dir.x*t)*es.y+drop),0.);"

# One camera-facing sprite, tinted by the particle colour. Shape: 0 cross, 1 jagged arc, 2 hexagon tile, 3 streak along the sprite's up axis, 4 crystal chip.
MOTE = 'M_FX_PickupMote'
MOTE_SHADER = """
float2 p=UV*2.-1.; float2 a=abs(p);
float k0=1.-saturate(abs(Shape)); float k1=1.-saturate(abs(Shape-1.)); float k2=1.-saturate(abs(Shape-2.)); float k3=1.-saturate(abs(Shape-3.)); float k4=1.-saturate(abs(Shape-4.));
float cross=smoothstep(.86,.78,max(a.x,a.y))*smoothstep(.30,.22,min(a.x,a.y));
float2 pts[4]={float2(-.82,-.45),float2(-.2,.3),float2(.15,-.22),float2(.82,.45)};
float d=10.;
for(int i=0;i<3;i++){float2 pa=p-pts[i]; float2 ba=pts[i+1]-pts[i]; d=min(d,length(pa-ba*saturate(dot(pa,ba)/dot(ba,ba))));}
float arc=smoothstep(.08,.02,d)+.4*exp(-d*9.)*smoothstep(1.,.7,max(a.x,a.y));
float h=max(a.x*.8660254+a.y*.5,a.y);
float hex=smoothstep(.07,.01,abs(h-.78))+.14*smoothstep(.8,.7,h);
float streak=exp(-p.x*p.x*60.)*smoothstep(1.,.1,a.y);
float sd=a.x*1.9+a.y;
float chip=smoothstep(.95,.85,sd)*(.55+.45*step(0.,p.x*.6+p.y));
float m=saturate(k0*cross+k1*arc+k2*hex+k3*streak+k4*chip);
return float4(PC.rgb*Glow*(1.+.7*m*m),m*PC.a);
"""
# asset suffix -> Shape
MOTES = [('Cross', 0.), ('Arc', 1.), ('Hex', 2.), ('Streak', 3.), ('Chip', 4.)]
NIAGARA = '/Game/Assets/FX'
# recipe -> (layer id, system, sprite, padding fraction, particles per second, most particles alive). The ram guard has no particles: its shield is the whole effect.
LAYERS = {
    'DA_StatusFX_PickupHeal': ('Crosses', 'NS_StatusFX_PickupHeal', 'Cross', .15, 36., 40),
    'DA_StatusFX_PickupEnergy': ('Arcs', 'NS_StatusFX_PickupEnergy', 'Arc', .2, 60., 20),
    'DA_StatusFX_PickupBoost': ('Streaks', 'NS_StatusFX_PickupBoost', 'Streak', .2, 50., 28),
}

SCALARS = [('FX_Intensity', 0.), ('FX_Age', 0.), ('FX_Residue', 0.), ('Style', 0.), ('Fill', .22), ('Glow', 1.4), ('Opacity', .85)]

# name, tag, style, linear colour, fade in s, fade out s, surface priority.
# Colours match the Pickup Projection settings' defaults; editor Python cannot read that settings class, so keep the two in step.
RECIPES = [
    ('DA_StatusFX_PickupHeal', 'State.Visual.Pickup.Heal', 0., (.176, .85, .128), .05, .35, -1),
    ('DA_StatusFX_PickupEnergy', 'State.Visual.Pickup.Energy', 1., (.843, .9, .045), .05, .35, -1),
    ('DA_StatusFX_PickupGuard', 'State.Visual.Pickup.Guard', None, (.82, .88, 1.), .02, .4, -2),
    ('DA_StatusFX_PickupBoost', 'State.Visual.Pickup.Boost', 3., (.462, .216, 1.), .1, .4, -3),
]


def existing(path):
    return assets.load_asset(path) if assets.does_asset_exist(path) else None


def save(obj):
    if not assets.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError('Could not save ' + obj.get_path_name())


def clear_graph(mat):
    """delete_all_material_expressions skips nodes while it walks its own list; repeat until the graph is really empty."""
    for _ in range(8):
        if edit.get_num_material_expressions(mat) == 0:
            return
        edit.delete_all_material_expressions(mat)
    raise RuntimeError('Could not empty ' + mat.get_path_name())


def overlay(name=OVERLAY, code=SHADER, scalars=SCALARS, crystal=False):
    mat = existing(MATERIALS + '/' + name)
    if mat:
        clear_graph(mat)
    else:
        mat = tools.create_asset(name, MATERIALS, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('two_sided', False)
    # Usage flags are only added automatically inside the editor; cars are skeletal meshes at runtime.
    mat.set_editor_property('used_with_skeletal_mesh', True)
    shader = edit.create_material_expression(mat, u.MaterialExpressionCustom, 0, 0)
    shader.set_editor_property('description', name)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    wires, pins, row = [], [], 0

    def add(node, key, output=''):
        pin = u.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
        wires.append((node, output, key))
        return node

    def make(cls):
        nonlocal row
        node = edit.create_material_expression(mat, cls, -520, row * 84)
        row += 1
        return node

    local = make(u.MaterialExpressionTransformPosition)
    local.set_editor_property('transform_source_type', u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    local.set_editor_property('transform_type', u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
    world = edit.create_material_expression(mat, u.MaterialExpressionWorldPosition, -820, 0)
    if not edit.connect_material_expressions(world, '', local, ''):
        raise RuntimeError('Missing local position input')
    add(local, 'LP')
    rim = make(u.MaterialExpressionFresnel)
    rim.set_editor_property('exponent', 2.)
    rim.set_editor_property('base_reflect_fraction', 0.)
    add(rim, 'Fres')
    if crystal:
        # Read the body's position, not the pushed-out shell's, so the cells sit still on the car.
        world.set_editor_property('world_position_shader_offset', u.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        box = make(u.MaterialExpressionObjectLocalBounds)
        add(box, 'Bmin', 'Min')
        add(box, 'Bmax', 'Max')
        shape = []
        for key, value in CRYSTAL_SHAPE:
            node = make(u.MaterialExpressionScalarParameter)
            node.set_editor_property('parameter_name', key)
            node.set_editor_property('default_value', value)
            shape.append((node, '', key))
        sources = [(local, '', 'LP'), (box, 'Min', 'Bmin'), (box, 'Max', 'Bmax')] + shape

        def case(code, column, world=True):
            """A float3 worked out from the arch, turned from the car's own space to world space unless told not to."""
            node = edit.create_material_expression(mat, u.MaterialExpressionCustom, -260, 900 + column * 260)
            node.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT3)
            ins = []
            for _, _, key in sources:
                pin = u.CustomInput()
                pin.set_editor_property('input_name', key)
                ins.append(pin)
            node.set_editor_property('inputs', ins)
            node.set_editor_property('code', code)
            for source, output, key in sources:
                if not edit.connect_material_expressions(source, output, node, key):
                    raise RuntimeError('Missing case input ' + key)
            if not world:
                return node
            turn = edit.create_material_expression(mat, u.MaterialExpressionTransform, 0, 900 + column * 260)
            turn.set_editor_property('transform_source_type', u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
            turn.set_editor_property('transform_type', u.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            if not edit.connect_material_expressions(node, '', turn, ''):
                raise RuntimeError('Missing case transform')
            return turn

        if not edit.connect_material_property(case(CASE_OFFSET, 0), '', u.MaterialProperty.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError('Missing shell offset')
        add(case(CASE_NORMAL, 1), 'N')
        add(case(CASE_UNROLLED, 2, False), 'U')
        for node, _, key in shape:
            add(node, key)
        add(make(u.MaterialExpressionCameraVectorWS), 'V')
    for key, value in scalars:
        node = make(u.MaterialExpressionScalarParameter)
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', value)
        add(node, key)
    tint = make(u.MaterialExpressionVectorParameter)
    tint.set_editor_property('parameter_name', 'TintColor')
    tint.set_editor_property('default_value', u.LinearColor(.176, .85, .128, 1.))
    add(tint, 'TintColor', 'RGB')
    shader.set_editor_property('inputs', pins)
    shader.set_editor_property('code', code)
    for node, output, key in wires:
        if not edit.connect_material_expressions(node, output, shader, key):
            raise RuntimeError('Missing material input ' + key)
    for alpha in (False, True):
        mask = edit.create_material_expression(mat, u.MaterialExpressionComponentMask, 220, 200 if alpha else 0)
        for channel in 'rgba':
            mask.set_editor_property(channel, (channel == 'a') == alpha)
        if not edit.connect_material_expressions(shader, '', mask, ''):
            raise RuntimeError('Missing material output')
        if alpha:
            ok = edit.connect_material_property(mask, '', u.MaterialProperty.MP_OPACITY)
        else:
            exposure = edit.create_material_expression(mat, u.MaterialExpressionEyeAdaptationInverse, 460, 0)
            ok = edit.connect_material_expressions(mask, '', exposure, '') \
                and edit.connect_material_property(exposure, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
        if not ok:
            raise RuntimeError('Missing material binding')
    edit.recompile_material(mat)
    save(mat)
    names = {str(n) for n in edit.get_scalar_parameter_names(mat)} | {str(n) for n in edit.get_vector_parameter_names(mat)}
    missing = [k for k, _ in scalars + (CRYSTAL_SHAPE if crystal else []) if k not in names] + ([] if 'TintColor' in names else ['TintColor'])
    if missing:
        raise RuntimeError('Overlay lost parameters: %s' % missing)
    return mat


def motes():
    mat = existing(MATERIALS + '/' + MOTE)
    if mat:
        clear_graph(mat)
    else:
        mat = tools.create_asset(MOTE, MATERIALS, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_niagara_sprites', True)
    shader = edit.create_material_expression(mat, u.MaterialExpressionCustom, 0, 0)
    shader.set_editor_property('description', MOTE)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    pins, wires = [], []
    sources = [('UV', u.MaterialExpressionTextureCoordinate, '', None), ('PC', u.MaterialExpressionParticleColor, 'RGBA', None),
               ('Shape', u.MaterialExpressionScalarParameter, '', 0.), ('Glow', u.MaterialExpressionScalarParameter, '', 2.2)]
    for row, (key, cls, output, value) in enumerate(sources):
        node = edit.create_material_expression(mat, cls, -520, row * 120)
        if value is not None:
            node.set_editor_property('parameter_name', key)
            node.set_editor_property('default_value', value)
        pin = u.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
        wires.append((node, output, key))
    shader.set_editor_property('inputs', pins)
    shader.set_editor_property('code', MOTE_SHADER)
    for node, output, key in wires:
        if not edit.connect_material_expressions(node, output, shader, key):
            raise RuntimeError('Missing sprite material input ' + key)
    for alpha in (False, True):
        mask = edit.create_material_expression(mat, u.MaterialExpressionComponentMask, 220, 200 if alpha else 0)
        for channel in 'rgba':
            mask.set_editor_property(channel, (channel == 'a') == alpha)
        if not edit.connect_material_expressions(shader, '', mask, ''):
            raise RuntimeError('Missing sprite material output')
        if alpha:
            ok = edit.connect_material_property(mask, '', u.MaterialProperty.MP_OPACITY)
        else:
            exposure = edit.create_material_expression(mat, u.MaterialExpressionEyeAdaptationInverse, 460, 0)
            ok = edit.connect_material_expressions(mask, '', exposure, '') \
                and edit.connect_material_property(exposure, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
        if not ok:
            raise RuntimeError('Missing sprite material binding')
    edit.recompile_material(mat)
    save(mat)
    if 'Shape' not in {str(n) for n in edit.get_scalar_parameter_names(mat)}:
        raise RuntimeError('Sprite material lost its Shape parameter')
    made = [mat]
    for suffix, shape in MOTES:
        name = 'MI_FX_PickupMote_' + suffix
        instance = existing(MATERIALS + '/' + name) or tools.create_asset(name, MATERIALS, u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(instance, mat)
        edit.set_material_instance_scalar_parameter_value(instance, 'Shape', shape)
        edit.update_material_instance(instance)
        save(instance)
        made.append(instance)
    return made


def layers(name):
    """The recipe's particle layer, or none while its Niagara system has not been built yet."""
    if name not in LAYERS:
        return []
    layer_id, system_name, _, padding, rate, most = LAYERS[name]
    system = existing(NIAGARA + '/' + system_name)
    if not system:
        print('PickupTint particles missing, recipe saved without them:', system_name)
        return []
    layer = u.HALStatusFXNiagaraLayer()
    layer.set_editor_property('layer_id', layer_id)
    layer.set_editor_property('binding', u.HALStatusFXBinding.BOUNDS)
    layer.set_editor_property('bounds_system', system)
    layer.set_editor_property('padding_fraction', padding)
    layer.set_editor_property('spawn_rate', rate)
    layer.set_editor_property('maximum_particles', most)
    # A fixed rate keeps the count inside the budget on every car size.
    layer.set_editor_property('scale_rate_by_size', False)
    layer.set_editor_property('emit_during_residue', False)
    return [layer]


def recipe(name, style, colour, fade_in, fade_out, priority, material):
    """style None: the material has no Style switch."""
    cls = u.load_class(None, '/Script/HAL_Future_Creation.HALVehicleStatusFXDefinition')
    data = existing(DATA + '/' + name)
    if not data:
        factory = u.DataAssetFactory()
        factory.set_editor_property('data_asset_class', cls)
        data = tools.create_asset(name, DATA, cls, factory)
    if not data:
        raise RuntimeError('Could not create ' + name)
    scalar = u.HALStatusFXScalar()
    scalar.set_editor_property('parameter', 'Style')
    scalar.set_editor_property('value', style or 0.)
    tint = u.HALStatusFXColor()
    tint.set_editor_property('parameter', 'TintColor')
    tint.set_editor_property('value', colour)
    data.set_editor_property('enable_rendering', True)
    data.set_editor_property('overlay_material', material)
    # The shield is drawn on one closed shape fitted to the car, not on the car's own many-layered body, which would stack it into white streaks.
    data.set_editor_property('shell_mesh', u.load_asset(SHELL) if style is None else None)
    data.set_editor_property('surface_priority', priority)
    data.set_editor_property('scalars', [] if style is None else [scalar])
    data.set_editor_property('colors', [tint])
    data.set_editor_property('niagara_layers', layers(name))
    data.set_editor_property('fade_in_seconds', fade_in)
    data.set_editor_property('fade_out_seconds', fade_out)
    data.set_editor_property('residue_seconds', 0.)
    save(data)
    return data


def tag_name(tag):
    return str(tag.get_editor_property('tag_name'))


def catalog(recipes):
    data = existing(CATALOG)
    if not data:
        raise RuntimeError('Missing ' + CATALOG)
    wanted = {name for name, _ in recipes}
    entries = [e for e in data.get_editor_property('effects') if tag_name(e.get_editor_property('tag')) not in wanted]
    for name, definition in recipes:
        tag = u.GameplayTag()
        tag.import_text('(TagName="%s")' % name)
        if tag_name(tag) != name:
            raise RuntimeError('Gameplay tag %s is not registered' % name)
        entry = u.HALStatusFXCatalogEntry()
        entry.set_editor_property('tag', tag)
        entry.set_editor_property('definition', definition)
        entries.append(entry)
    data.set_editor_property('effects', entries)
    save(data)
    return [tag_name(e.get_editor_property('tag')) for e in data.get_editor_property('effects')]


for made_sprite in motes():
    print('PickupTint asset ready:', made_sprite.get_path_name())
material = overlay()
print('PickupTint asset ready:', material.get_path_name())
crystal = overlay(CRYSTAL, CRYSTAL_SHADER, CRYSTAL_SCALARS, True)
print('PickupTint asset ready:', crystal.get_path_name())
made = []
for name, tag, style, colour, fade_in, fade_out, priority in RECIPES:
    made.append((tag, recipe(name, style, u.LinearColor(*colour, 1.), fade_in, fade_out, priority, material if style is not None else crystal)))
    print('PickupTint asset ready:', made[-1][1].get_path_name())
print('PickupTint catalog tags:', catalog(made))
