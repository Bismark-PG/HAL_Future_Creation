"""Author the pickup icon projection. Idempotent: reruns rebuild both material graphs in place.

Run inside the Unreal Editor (Python). Creates/updates:
  /Game/Assets/FX/PickupProjection/T_PickupProjection_{Heal,Energy,Guard,Boost}  placeholder icons
  /Game/Assets/FX/PickupProjection/M_PickupProjection_Panel                      camera facing hologram quad
  /Game/Assets/FX/PickupProjection/M_PickupProjection_Ground                     flat ring under it
UHALPickupProjectionComponent sets Icon / Shape / colours / Phase / layout once per instance; nothing is animated from C++.
"""
from pathlib import Path
import unreal as u

FX = '/Game/Assets/FX/PickupProjection'
ART = Path(__file__).parent / 'Art' if '__file__' in globals() else Path(u.Paths.project_dir()) / 'Tools/PickupProjection/Art'
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary

# UV is the quad's 0..1 space with V down; P is world cm from the quad centre, which is the beam's tip on the pad.
# The frame floats above the tip (up-screen), so the lower half of the quad stays empty at any camera pitch.
PANEL = """
float2 P=(UV-.5)*PanelSize.xy;
float S=IconSize;
float px=max(length(ddx(P)),length(ddy(P)));
float bob=sin(Clock*2.4+Phase)*S*.05;
float2 q=P-float2(0,-S*1.3+bob);

float dc=length(q)-S*.5;
float2 r=abs(float2(q.x+q.y,q.x-q.y))*.7071;
float2 rb=r-S*.36;
float dd=length(max(rb,0.))+min(max(rb.x,rb.y),0.)-S*.1;
float fd=lerp(dc,dd,Shape);
float inside=1.-smoothstep(-px,px,fd);
float rim=1.-smoothstep(S*.036,S*.036+px*1.5,abs(fd+S*.036));

float3 col=FrameColor*.5; float a=inside*.3;

float y0=-S*.72;
float bt=saturate((P.y-y0)/(-y0));
float bw=lerp(S*.42,S*.05,bt);
float beam=step(y0,P.y)*step(P.y,0.)*(1.-smoothstep(bw*.6,bw,abs(P.x)))*(.2+.3*bt)*(1.-inside);
col=lerp(col,FrameColor,saturate(beam*4.)); a=max(a,beam);

float iw=S*lerp(.62,.56,Shape);
float2 iq=q/iw+.5;
float box=step(0.,iq.x)*step(iq.x,1.)*step(0.,iq.y)*step(iq.y,1.);
float ia=Texture2DSample(Icon,IconSampler,saturate(iq)).a*box;
col=lerp(col,AccentColor,ia); a=max(a,ia);

col=lerp(col,FrameColor,rim); a=max(a,rim);

float scan=lerp(1.,.86+.14*sin(P.y/S*80.-Clock*4.),inside*(1.-rim));
return float4(col*Glow*scan,saturate(a)*Opacity);
"""

# P is -1..1 across the plane; the ring's outer edge is the configured ground radius.
GROUND = """
float2 P=(UV-.5)*2.;
float r=length(P);
float px=max(length(ddx(P)),length(ddy(P)));
float disc=1.-smoothstep(.97-px,.97,r);
float ring=1.-smoothstep(.05,.05+px*1.5,abs(r-.92));
float ang=atan2(P.y,P.x)/6.2831853+Clock*.05;
float dash=smoothstep(.42,.5,abs(frac(ang*8.)-.5)*2.);
float seg=(1.-smoothstep(.035,.035+px*1.5,abs(r-.66)))*dash;
float pulse=.8+.2*sin(Clock*2.4+Phase);
float core=1.-smoothstep(.34-px,.34+px,r);

float3 col=FrameColor*.5; float a=disc*.16;
col=lerp(col,FrameColor,seg*.8); a=max(a,seg*.7);
col=lerp(col,AccentColor*pulse,core); a=max(a,core*.9);
col=lerp(col,FrameColor,ring); a=max(a,ring);
return float4(col*Glow,saturate(a)*Opacity);
"""

ICONS = ['T_PickupProjection_Heal', 'T_PickupProjection_Energy', 'T_PickupProjection_Guard', 'T_PickupProjection_Boost']
COLOURS = [('FrameColor', (.87, .86, .80)), ('AccentColor', (.479, .791, .027))]
MATERIALS = [
    ('M_PickupProjection_Panel', PANEL,
     [('IconSize', 110.), ('Shape', 0.), ('Phase', 0.), ('Glow', 1.), ('Opacity', .95)],
     COLOURS + [('PanelSize', (165., 440., 0.))], True),
    ('M_PickupProjection_Ground', GROUND,
     [('Phase', 0.), ('Glow', 1.), ('Opacity', .95)], COLOURS, False),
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


assets.make_directory(FX)
textures = [icon(name) for name in ICONS]
for name, code, scalars, vectors, textured in MATERIALS:
    print('PickupProjection asset ready:', material(name, code, scalars, vectors, textures[0] if textured else None).get_path_name())
