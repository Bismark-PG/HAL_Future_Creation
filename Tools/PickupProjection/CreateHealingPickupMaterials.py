"""Author healing-only hologram materials inside Unreal Editor.

Run: py "<project>/Tools/PickupProjection/CreateHealingPickupMaterials.py"
Updates only M_PickupHealing_Panel and M_PickupHealing_Ground. No textures,
blueprints or maps are modified. Animation uses material time, not actor Tick.
"""
import unreal as u

FX = '/Game/Assets/FX/PickupProjection'
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary

PANEL = r"""
float2 p=(UV-.5)*PanelSize.xy;
float S=max(IconSize,10.);
float aa=max(max(length(ddx(p)),length(ddy(p))),.3);
float t=Clock+Phase;
float age=(Clock-BurstStart)/max(BurstSeconds,.05);
float burst=step(-999.,BurstStart);
float b=saturate(age);
float alive=1.-burst*smoothstep(.05,.85,b);
float bob=sin(t*2.0)*S*.025;
float2 q=p+float2(0,bob);
float R=S*.46;
float d=length(q);
float ring=1.-smoothstep(S*.016,S*.016+aa,abs(d-R));
float inner=1.-smoothstep(S*.004,S*.004+aa,abs(d-R*.88));
float disk=1.-smoothstep(R-aa,R+aa,d);
float angle=atan2(q.y,q.x);
float ticks=step(.62,frac(angle*12./6.283185+Clock*.08));
float segments=(1.-smoothstep(S*.008,S*.008+aa,abs(d-R*1.08)))*ticks;
// Rounded medical plus, wholly procedural so it stays sharp at match-camera distances.
float2 h=abs(q)-float2(S*.245,S*.073);
float2 v=abs(q)-float2(S*.073,S*.245);
float dh=length(max(h,0.))+min(max(h.x,h.y),0.)-S*.012;
float dv=length(max(v,0.))+min(max(v.x,v.y),0.)-S*.012;
float cross=1.-smoothstep(-aa,aa,min(dh,dv));
float scan=.5+.5*sin((q.y/S*64.+Clock*1.8)*6.283185);
float dissolve=1.-burst*smoothstep(b-.12,b+.12,frac(q.y/S*3.+q.x/S*.35));
float frame=max(ring,max(inner*.35,segments*.7))*alive;
float symbol=cross*alive*dissolve*(.86+.14*scan);
float glass=disk*.045*alive;
// A restrained triangular projection beam; the floor remains visible through it.
float start=R*.72;
float beamY=saturate((p.y-start)/max(GroundDistance-start,1.));
float width=lerp(S*.32,S*.045,beamY);
float inHeight=step(start,p.y)*step(p.y,GroundDistance);
float edge=1.-smoothstep(S*.004,S*.004+aa,abs(abs(p.x)-width));
float body=1.-smoothstep(width-aa,width+aa,abs(p.x));
float beam=(body*.035+edge*.16)*inHeight*sin(beamY*3.141593)*alive;
float motes=0.;
for(int i=0;i<4;i++)
{
    float rise=frac(Clock*.32+Phase*.159+i*.25);
    float2 center=float2(sin(i*2.4+Phase)*S*.25,lerp(GroundDistance-S*.04,R*.55,rise));
    center.y-=burst*b*S*.7;
    float2 m=abs(p-center);
    float size=S*(.024+.007*i);
    float plus=max((1.-smoothstep(size,size+aa,m.x))*(1.-smoothstep(size*.3,size*.3+aa,m.y)),
                   (1.-smoothstep(size,size+aa,m.y))*(1.-smoothstep(size*.3,size*.3+aa,m.x)));
    motes=max(motes,plus*sin(rise*3.141593)*(1.-burst*b));
}
float pulse=(1.-smoothstep(S*.012,S*.012+aa,abs(d-S*(.43+.4*b))))*burst*(1.-b);
float3 color=FrameColor*(frame+beam)+AccentColor*(symbol*1.35+motes+glass+pulse);
float a=saturate(frame+symbol+motes+beam+glass+pulse);
float preview=lerp(1.,.35+.65*(.5+.5*sin(Clock*4.+Phase)),saturate(Blink));
return float4(color*Glow,a*Opacity*preview);
"""

GROUND = r"""
float2 p=(UV-.5)*2.;
float r=length(p);
float aa=max(max(length(ddx(p)),length(ddy(p))),.003);
float a=atan2(p.y,p.x);
float b=saturate((Clock-BurstStart)/max(BurstSeconds,.05));
float burst=step(-999.,BurstStart);
float alive=1.-burst*smoothstep(.05,.8,b);
float ring=1.-smoothstep(.008,.008+aa,abs(r-.88));
float dash=step(.22,frac(a*16./6.283185+Clock*.08+Phase));
float inner=(1.-smoothstep(.009,.009+aa,abs(r-.72)))*dash;
float sweep=pow(saturate(cos(a-Clock*1.6-Phase)),18.);
float wave=exp(-abs(r-(.2+frac(Clock*.4+Phase)*.62))*65.)*.18;
float pulse=(1.-smoothstep(.015,.015+aa,abs(r-lerp(.22,.97,b))))*burst*(1.-b);
float white=(ring*(.45+.55*sweep)+inner*.45)*alive;
float green=(wave+exp(-r*r*30.)*.1)*alive+pulse;
float preview=lerp(1.,.35+.65*(.5+.5*sin(Clock*4.+Phase)),saturate(Blink));
return float4((FrameColor*white+AccentColor*green)*Glow,saturate(white+green)*Opacity*preview);
"""


def material(name, code, panel=False):
    path = FX + '/' + name
    mat = assets.load_asset(path) if assets.does_asset_exist(path) else None
    if mat:
        if not isinstance(mat, u.Material):
            raise RuntimeError('Expected Material: ' + path)
        edit.delete_all_material_expressions(mat)
    else:
        mat = tools.create_asset(name, FX, u.Material, u.MaterialFactoryNew())
    if not mat:
        raise RuntimeError('Could not create ' + path)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('two_sided', True)
    shader = edit.create_material_expression(mat, u.MaterialExpressionCustom, 0, 0)
    shader.set_editor_property('description', name)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    pins, wires = [], []

    def add(cls, key, output=''):
        node = edit.create_material_expression(mat, cls, -500, len(pins)*85)
        pin = u.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
        wires.append((node, output, key))
        return node

    add(u.MaterialExpressionTextureCoordinate, 'UV')
    add(u.MaterialExpressionTime, 'Clock')
    scalars = [('Phase', 0.), ('Blink', 0.), ('BurstStart', -1000.),
               ('BurstSeconds', .4), ('Glow', 1.6), ('Opacity', .92)]
    if panel:
        scalars += [('IconSize', 220.), ('GroundDistance', 230.)]
    for key, value in scalars:
        node = add(u.MaterialExpressionScalarParameter, key)
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', value)
    vectors = [('FrameColor', (.87, .86, .80)), ('AccentColor', (.176, .85, .128))]
    if panel:
        vectors.append(('PanelSize', (396., 616., 0.)))
    for key, value in vectors:
        node = add(u.MaterialExpressionVectorParameter, key, 'RGB')
        node.set_editor_property('parameter_name', key)
        node.set_editor_property('default_value', u.LinearColor(*value, 1.))
    shader.set_editor_property('inputs', pins)
    shader.set_editor_property('code', code)
    for node, output, key in wires:
        if not edit.connect_material_expressions(node, output, shader, key):
            raise RuntimeError('Missing input ' + key)
    for alpha in (False, True):
        mask = edit.create_material_expression(mat, u.MaterialExpressionComponentMask, 250, 200 if alpha else 0)
        for channel in 'rgba':
            mask.set_editor_property(channel, (channel == 'a') == alpha)
        if not edit.connect_material_expressions(shader, '', mask, ''):
            raise RuntimeError('Missing shader output')
        if alpha:
            ok = edit.connect_material_property(mask, '', u.MaterialProperty.MP_OPACITY)
        else:
            exposure = edit.create_material_expression(mat, u.MaterialExpressionEyeAdaptationInverse, 450, 0)
            ok = edit.connect_material_expressions(mask, '', exposure, '') and edit.connect_material_property(exposure, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
        if not ok:
            raise RuntimeError('Missing material binding')
    # MaterialBillboardComponent uses FLocalVertexFactory, just like the ground plane.
    # Compile that usage before saving instead of waiting for a first scene attachment
    # to request another permutation and temporarily fall back to WorldGridMaterial.
    edit.set_base_material_usage(mat, u.MaterialUsage.MATUSAGE_STATIC_MESH, True)
    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, only_if_is_dirty=False):
        raise RuntimeError('Could not save ' + path)
    u.log('Healing pickup material saved: ' + mat.get_path_name())
    return mat


assets.make_directory(FX)
material('M_PickupHealing_Panel', PANEL, panel=True)
material('M_PickupHealing_Ground', GROUND)
