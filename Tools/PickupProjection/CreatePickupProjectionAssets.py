"""Author the pickup icon projection. Idempotent: reruns rebuild both material graphs in place.

Run inside the Unreal Editor (Python). Creates/updates:
  /Game/Assets/FX/PickupProjection/T_PickupProjection_{Heal,Energy,Guard,Boost}  placeholder icons
  /Game/Assets/FX/PickupProjection/M_PickupProjection_Panel                      camera facing holographic ball
  /Game/Assets/FX/PickupProjection/M_PickupProjection_Ground                     flat ring under it
  /Game/Assets/FX/PickupProjection/M_PickupPad_Orbit                             pad's floating ring, spun in the shader
UHALPickupProjectionComponent sets Icon / Kind / colours / Phase / Blink / layout once per instance; nothing is animated from C++.
"""
from pathlib import Path
import unreal as u

FX = '/Game/Assets/FX/PickupProjection'
ART = Path(__file__).parent / 'Art' if '__file__' in globals() else Path(u.Paths.project_dir()) / 'Tools/PickupProjection/Art'
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary

# UV is the quad's 0..1 space with V down; P is world cm from the quad centre, which is the ball's centre.
# The component holds the quad at the ball's real height over the pad, so the ball stays over the pad from any camera.
# Every pickup is a see-through holographic ball around its icon: bright rim, dim body, a highlight and an equator line.
# A ball looks the same from every side, so one camera facing quad draws it; the icon inside always faces the player.
# Each kind adds one extra of its own (Kind follows EHALPickupProjectionKind): 0 heal, small crosses rising beside the ball;
# 1 energy, a tilted orbit with a satellite; 2 ram guard, hexagon plating on the ball; 3 speed boost, streaks down both sides.
# When the pickup is taken the component sets BurstStart to the world clock: the ball fades while a ring and eight shards fly out.
# Everything is drawn in the pickup's own accent colour; FrameColor only lifts the icon and the highlight towards white.
PANEL = """
float2 P=(UV-.5)*PanelSize.xy;
float S=IconSize;
float px=max(length(ddx(P)),length(ddy(P)));
float bob=sin(Clock*2.4+Phase)*S*.05;
float2 q=P-float2(0,bob);
float R=S*.5;

float d=length(q);
float fd=d-R;
float inside=1.-smoothstep(-px,px,fd);
float nz=sqrt(saturate(1.-d*d/(R*R)));
float fres=pow(1.-nz,1.5);
float rim=1.-smoothstep(S*.02,S*.02+px*1.5,abs(fd+S*.02));
float halo=exp(-max(fd,0.)/(S*.07))*.4*(1.-inside);
float2 hq=(q-float2(-R*.4,-R*.44))/R;
float spec=exp(-dot(hq,hq)*11.)*inside;
float eq=(1.-smoothstep(.03,.06,abs(length(float2(q.x,q.y*3.5))/R-1.)))*inside*.35;

float3 col=AccentColor*.42; float a=inside*(.74+.24*fres);
col=lerp(col,AccentColor,inside*saturate(fres*1.2+eq)); a=max(a,eq*.5);
col=lerp(col,AccentColor,saturate(halo*2.5)); a=max(a,halo);

float heal=0.;
for(int i=0;i<3;i++)
{
float t=frac(Clock*.3+Phase*.159+i*.3333);
float2 c=float2((i==1?-1.:1.)*R*(1.18+.06*i),lerp(R*.7,-R*1.05,t));
float2 p=abs(q-c);
float l=S*.06; float th=S*.018;
float cross=max((1.-smoothstep(l,l+px,p.x))*(1.-smoothstep(th,th+px,p.y)),(1.-smoothstep(l,l+px,p.y))*(1.-smoothstep(th,th+px,p.x)));
heal=max(heal,cross*sin(t*3.14159));
}

float2 qr=float2(q.x*.951-q.y*.309,q.x*.309+q.y*.951);
float2 ea=float2(R*1.38,R*.34);
float e=length(qr/ea);
float orbit=1.-smoothstep(S*.012,S*.012+px*1.5,abs(e-1.)*e/max(length(qr/(ea*ea)),1e-4));
orbit*=1.-inside*step(qr.y,0.);
float an=Clock*1.8+Phase;
float sat=(1.-smoothstep(S*.035,S*.035+px*1.5,length(qr-float2(cos(an),sin(an))*ea)))*(1.-inside*step(sin(an),0.));
float energy=max(orbit*.8,sat);

float2 hs=float2(1.,1.7320508);
float2 hp=q/R/(.6+.4*nz)*3.2;
float2 ha=hp-hs*floor(hp/hs)-hs*.5;
float2 hb=hp-hs*.5-hs*floor((hp-hs*.5)/hs)-hs*.5;
float2 hg=abs(dot(ha,ha)<dot(hb,hb)?ha:hb);
float hex=smoothstep(.42,.48,max(dot(hg,hs*.5),hg.x))*inside;

float ax=abs(q.x);
float l1=1.-smoothstep(S*.012,S*.012+px,abs(ax-R*1.2));
float l2=1.-smoothstep(S*.012,S*.012+px,abs(ax-R*1.4));
float st=q.y/(R*1.5)-Clock*1.1+Phase*.159;
float boost=max(l1*step(frac(st),.5),l2*step(frac(st+.5),.4)*.7)*(1.-smoothstep(R*.6,R,abs(q.y)));

float deco=heal*(1.-saturate(abs(Kind)))+energy*(1.-saturate(abs(Kind-1.)))+boost*(1.-saturate(abs(Kind-3.)));
deco=max(deco,hex*.3*(1.-saturate(abs(Kind-2.))));
col=lerp(col,AccentColor*1.2,deco); a=max(a,deco*.9);

float iw=S*.54;
float2 iq=q/iw+.5;
float box=step(0.,iq.x)*step(iq.x,1.)*step(0.,iq.y)*step(iq.y,1.);
float ia=Texture2DSample(Icon,IconSampler,saturate(iq)).a*box;
col=lerp(col,lerp(AccentColor,FrameColor,.35)*1.35,ia); a=max(a,ia);

col=lerp(col,FrameColor*1.4,spec*.85); a=max(a,spec*.8);
col=lerp(col,AccentColor*1.25,rim); a=max(a,rim);

float on=step(-100.,BurstStart);
float b=saturate((Clock-BurstStart)/max(BurstSeconds,.01))*on;
float rr=lerp(R,R*1.42,1.-(1.-b)*(1.-b));
float pop=(1.-smoothstep(S*.03,S*.03+px*1.5,abs(d-rr)))*(1.-b);
float ang=atan2(q.y,q.x);
float shard=smoothstep(.9,.97,cos(ang*8.+.4))*step(rr*.5,d)*step(d,rr*.88)*(1.-b);
float core=exp(-b*6.)*inside*.8;
a*=lerp(1.,1.-smoothstep(0.,.5,b),on);
col=lerp(col,AccentColor*1.4,max(pop,shard)*on); a=max(a,max(pop,shard)*on);
col=lerp(col,FrameColor*1.5,core*on); a=max(a,core*on);

float scan=.80+.20*sin(P.y/S*95.-Clock*5.);
float flick=.96+.04*sin(Clock*41.+Phase);
float blink=lerp(1.,.3+.7*step(.5,frac(Clock*3.)),Blink);
return float4(col*Glow*scan*flick,saturate(a)*Opacity*lerp(.86,1.,scan)*blink);
"""

# P is -1..1 across the plane; the ring's outer edge is the configured ground radius.
# The emitter under the hologram: thin accent rings, a hot core and ripples running outward from it.
GROUND = """
float2 P=(UV-.5)*2.;
float r=length(P);
float px=max(length(ddx(P)),length(ddy(P)));
float disc=1.-smoothstep(.97-px,.97,r);
float ring=1.-smoothstep(.025,.025+px*1.5,abs(r-.94));
float ang=atan2(P.y,P.x)/6.2831853+Clock*.05;
float dash=smoothstep(.42,.5,abs(frac(ang*8.)-.5)*2.);
float seg=(1.-smoothstep(.03,.03+px*1.5,abs(r-.66)))*dash;
float pulse=.8+.2*sin(Clock*2.4+Phase);
float core=1.-smoothstep(.12,.36,r);
float w=frac(Clock*.45+Phase*.159);
float wave=(1.-smoothstep(.02,.05+px,abs(r-lerp(.3,.94,w))))*(1.-w)*disc;

float3 col=AccentColor*.18; float a=disc*.2;
col=lerp(col,AccentColor,wave*.8); a=max(a,wave*.6);
col=lerp(col,AccentColor,seg*.8); a=max(a,seg*.7);
col=lerp(col,lerp(AccentColor,FrameColor,core*.5)*pulse*1.3,core); a=max(a,core*.9);
col=lerp(col,AccentColor*1.25,ring); a=max(a,ring);
float flick=.96+.04*sin(Clock*41.+Phase);
float blink=lerp(1.,.3+.7*step(.5,frac(Clock*3.)),Blink);
return float4(col*Glow*flick,saturate(a)*Opacity*blink);
"""

ICONS = ['T_PickupProjection_Heal', 'T_PickupProjection_Energy', 'T_PickupProjection_Guard', 'T_PickupProjection_Boost']
COLOURS = [('FrameColor', (.87, .86, .80)), ('AccentColor', (.479, .791, .027))]
MATERIALS = [
    ('M_PickupProjection_Panel', PANEL,
     [('IconSize', 110.), ('Kind', 0.), ('Phase', 0.), ('Blink', 0.), ('BurstStart', -1000.), ('BurstSeconds', .4), ('Glow', 1.6), ('Opacity', .92)],
     COLOURS + [('PanelSize', (165., 165., 0.))], True),
    ('M_PickupProjection_Ground', GROUND,
     [('Phase', 0.), ('Blink', 0.), ('Glow', 1.6), ('Opacity', .92)], COLOURS, False),
]


def existing(path):
    return assets.load_asset(path) if assets.does_asset_exist(path) else None


def save(obj):
    if not assets.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError('Could not save ' + obj.get_path_name())


def icon(name):
    source = ART / (name + '.png')
    if not source.exists():
        raise RuntimeError('Missing %s; run MakePlaceholderIcons.py first' % source)
    task = u.AssetImportTask()
    task.filename = str(source)
    task.destination_path = FX
    task.destination_name = name
    task.replace_existing = True
    task.automated = True
    task.save = False
    tools.import_asset_tasks([task])
    texture = existing(FX + '/' + name)
    if not texture:
        raise RuntimeError('Could not import ' + name)
    texture.set_editor_property('compression_settings', u.TextureCompressionSettings.TC_EDITOR_ICON)
    texture.set_editor_property('lod_group', u.TextureGroup.TEXTUREGROUP_UI)
    texture.set_editor_property('address_x', u.TextureAddress.TA_CLAMP)
    texture.set_editor_property('address_y', u.TextureAddress.TA_CLAMP)
    texture.set_editor_property('srgb', True)
    save(texture)
    return texture


def material(name, code, scalars, vectors, texture):
    mat = existing(FX + '/' + name)
    if mat:
        edit.delete_all_material_expressions(mat)
    else:
        mat = tools.create_asset(name, FX, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('two_sided', True)
    shader = edit.create_material_expression(mat, u.MaterialExpressionCustom, 0, 0)
    shader.set_editor_property('description', name)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    wires, pins, row = [], [], 0

    def add(cls, key, output=''):
        nonlocal row
        node = edit.create_material_expression(mat, cls, -420, row * 84)
        row += 1
        pin = u.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
        wires.append((node, output, key))
        return node

    add(u.MaterialExpressionTextureCoordinate, 'UV')
    add(u.MaterialExpressionTime, 'Clock')
    for key, value in scalars:
        node = add(u.MaterialExpressionScalarParameter, key)
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', value)
    for key, value in vectors:
        node = add(u.MaterialExpressionVectorParameter, key, 'RGB')
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', u.LinearColor(*value, 1.))
    if texture:
        node = add(u.MaterialExpressionTextureObjectParameter, 'Icon')
        node.set_editor_property('parameter_name', 'Icon')
        node.set_editor_property('texture', texture)
        node.set_editor_property('sampler_type', u.MaterialSamplerType.SAMPLERTYPE_COLOR)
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
            # Same convention as the other arena FX: keep authored colours under the night map's auto exposure.
            exposure = edit.create_material_expression(mat, u.MaterialExpressionEyeAdaptationInverse, 460, 0)
            ok = edit.connect_material_expressions(mask, '', exposure, '') \
                and edit.connect_material_property(exposure, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
        if not ok:
            raise RuntimeError('Missing material binding')
    edit.recompile_material(mat)
    save(mat)
    return mat


def orbit():
    """Opaque unlit ring that turns about world up through its own pivot: the pad's ring spins with no component ticking."""
    name = 'M_PickupPad_Orbit'
    mat = existing(FX + '/' + name)
    if mat:
        edit.delete_all_material_expressions(mat)
    else:
        mat = tools.create_asset(name, FX, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property('two_sided', True)

    def scalar(key, value, y):
        node = edit.create_material_expression(mat, u.MaterialExpressionScalarParameter, -700, y)
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', value)
        return node

    def link(a, b, pin):
        if not edit.connect_material_expressions(a, '', b, pin):
            raise RuntimeError('Missing orbit input ' + pin)

    colour = edit.create_material_expression(mat, u.MaterialExpressionVectorParameter, -700, 0)
    colour.set_editor_property('parameter_name', 'Color')
    colour.set_editor_property('default_value', u.LinearColor(.87, .86, .80, 1.))
    glow = edit.create_material_expression(mat, u.MaterialExpressionMultiply, -420, 0)
    if not edit.connect_material_expressions(colour, 'RGB', glow, 'A'):
        raise RuntimeError('Missing orbit colour')
    link(scalar('Glow', 1., 120), glow, 'B')
    exposure = edit.create_material_expression(mat, u.MaterialExpressionEyeAdaptationInverse, -200, 0)
    link(glow, exposure, '')
    # Turns per second; RotateAboutAxis with period 1 reads its angle in whole turns.
    angle = edit.create_material_expression(mat, u.MaterialExpressionMultiply, -420, 320)
    link(edit.create_material_expression(mat, u.MaterialExpressionTime, -700, 320), angle, 'A')
    link(scalar('TurnsPerSecond', .12, 420), angle, 'B')
    axis = edit.create_material_expression(mat, u.MaterialExpressionConstant3Vector, -420, 240)
    axis.set_editor_property('constant', u.LinearColor(0., 0., 1., 0.))
    spin = edit.create_material_expression(mat, u.MaterialExpressionRotateAboutAxis, -200, 300)
    spin.set_editor_property('period', 1.)
    link(axis, spin, 'NormalizedRotationAxis')
    link(angle, spin, 'RotationAngle')
    link(edit.create_material_expression(mat, u.MaterialExpressionObjectPositionWS, -420, 440), spin, 'PivotPoint')
    link(edit.create_material_expression(mat, u.MaterialExpressionWorldPosition, -420, 520), spin, 'Position')
    if not (edit.connect_material_property(exposure, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
            and edit.connect_material_property(spin, '', u.MaterialProperty.MP_WORLD_POSITION_OFFSET)):
        raise RuntimeError('Missing orbit binding')
    edit.recompile_material(mat)
    save(mat)
    return mat


assets.make_directory(FX)
textures = [icon(name) for name in ICONS]
for name, code, scalars, vectors, textured in MATERIALS:
    print('PickupProjection asset ready:', material(name, code, scalars, vectors, textures[0] if textured else None).get_path_name())
print('PickupProjection asset ready:', orbit().get_path_name())
