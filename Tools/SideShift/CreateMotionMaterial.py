"""Author Car07's UV-coded speed strokes, keeping existing mounts and driving settings."""
import unreal as u

NAME = 'M_SideShift_MotionInk'
FOLDER = '/Game/Assets/FX/SideShift'
LIB = u.EditorAssetLibrary
EDIT = u.MaterialEditingLibrary
RAMP = """float t = saturate(UV.x);
float3 fire = lerp(float3(.94,.079,.008),float3(2.,.51,.035),smoothstep(.14,.54,t));
return lerp(fire,float3(3.,2.08,.76),smoothstep(.53,.96,t));"""


def author():
    path = FOLDER + '/' + NAME
    skill = u.load_asset('/Game/Data/Abilities/DA_Ability_Car07_SideShift')
    fx = skill.get_editor_property('fx')
    if LIB.does_asset_exist(path):
        material = u.load_asset(path)
    else:
        material = u.AssetToolsHelpers.get_asset_tools().create_asset(NAME, FOLDER, u.Material, u.MaterialFactoryNew())
        material.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
        material.set_editor_property('two_sided', True)
        material.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
        material.set_editor_property('enable_responsive_aa', True)
        uv = EDIT.create_material_expression(material, u.MaterialExpressionTextureCoordinate, -700, 0)
        coverage = EDIT.create_material_expression(material, u.MaterialExpressionComponentMask, -360, 240)
        for channel in 'rgba':
            coverage.set_editor_property(channel, channel == 'g')
        ramp = EDIT.create_material_expression(material, u.MaterialExpressionCustom, -360, 0)
        pin = u.CustomInput()
        pin.set_editor_property('input_name', 'UV')
        ramp.set_editor_property('inputs', [pin])
        ramp.set_editor_property('description', 'Side shift luminous ink')
        ramp.set_editor_property('code', RAMP)
        ramp.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT3)
        stable = EDIT.create_material_expression(material, u.MaterialExpressionEyeAdaptationInverse, -120, 0)
        if not all((EDIT.connect_material_expressions(uv, '', ramp, 'UV'),
                    EDIT.connect_material_expressions(uv, '', coverage, ''),
                    EDIT.connect_material_expressions(ramp, '', stable, EDIT.get_material_expression_input_names(stable)[0]),
                    EDIT.connect_material_property(stable, '', u.MaterialProperty.MP_EMISSIVE_COLOR),
                    EDIT.connect_material_property(coverage, '', u.MaterialProperty.MP_OPACITY))):
            raise RuntimeError('Cannot wire motion ink')
        errors = EDIT.recompile_material(material)
        if errors or not LIB.save_loaded_asset(material):
            raise RuntimeError('Cannot save motion ink ' + str(errors))
    if not fx.get_editor_property('motion_material'):
        fx.set_editor_property('motion_material', material)
        skill.set_editor_property('fx', fx)
        if not LIB.save_loaded_asset(skill):
            raise RuntimeError('Cannot save SideShift DA')
    u.log('Car07 motion ink ' + skill.get_editor_property('fx').get_editor_property('motion_material').get_path_name())


author()
