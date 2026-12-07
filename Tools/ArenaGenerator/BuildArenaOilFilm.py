"""Build the arena oil film, or pass -HALGreenOilTrail to build and bind the vehicle trail only."""
from pathlib import Path

import unreal as ue


PROJECT = Path(ue.Paths.project_dir()).resolve()
MATERIALS = '/Game/Assets/FX/Materials'
TEXTURES = '/Game/Assets/FX/Textures'
AREA_BP = '/Game/Blueprints/MapMechanic/BP_ExpandingSlipperyArea'
ART = Path(__file__).resolve().parent / 'Art'
GRAPH = ue.MaterialEditingLibrary
ASSETS = ue.EditorAssetLibrary
TOOLS = ue.AssetToolsHelpers.get_asset_tools()


def load_or_create(folder, name, cls, factory):
    path = f'{folder}/{name}'
    if ASSETS.does_asset_exist(path):
        return ue.load_asset(path)
    return TOOLS.create_asset(name, folder, cls, factory())


def import_flow_texture():
    name = 'T_ArenaOil_Flow'
    source = PROJECT / 'SourceArt' / 'ArenaOil' / (name + '.png')
    task = ue.AssetImportTask()
    for prop, value in dict(filename=source.as_posix(), destination_path=TEXTURES, destination_name=name,
                            automated=True, replace_existing=True, replace_existing_settings=False, save=False).items():
        task.set_editor_property(prop, value)
    TOOLS.import_asset_tasks([task])
    texture = ue.load_asset(f'{TEXTURES}/{name}')
    assert texture and texture.get_path_name() in task.imported_object_paths, task.imported_object_paths
    texture.set_editor_property('sRGB', True)
    texture.set_editor_property('address_x', ue.TextureAddress.TA_CLAMP)
    texture.set_editor_property('address_y', ue.TextureAddress.TA_CLAMP)
    assert ASSETS.save_loaded_asset(texture, False)
    return texture


def build_material(texture, trail=False):
    name = 'M_SlipperyTrail_GreenOil' if trail else 'M_SlipperyArea_OilFilm'
    mat = load_or_create(MATERIALS, name, ue.Material, ue.MaterialFactoryNew)
    GRAPH.delete_all_material_expressions(mat)
    mat.set_editor_property('blend_mode', ue.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('translucency_lighting_mode', ue.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('shading_model', ue.MaterialShadingModel.MSM_DEFAULT_LIT)
    # The steel deck's render surface crosses the supporting collision plane at panel crowns.
    # Resolve the actual scene depth below so the ground effect can span those intersections.
    mat.set_editor_property('disable_depth_test', True)

    def node(cls, x, y, **properties):
        result = GRAPH.create_material_expression(mat, cls, x, y)
        for key, val in properties.items():
            result.set_editor_property(key, val)
        return result

    def scalar(name, default, x, y, group='Runtime Ground', **limits):
        return node(ue.MaterialExpressionScalarParameter, x, y, parameter_name=name,
                    default_value=default, group=group, **limits)

    def tint(name, color, y):
        return node(ue.MaterialExpressionVectorParameter, -1200, y, parameter_name=name,
                    default_value=ue.LinearColor(*color, 1), group='Oil Film')

    def custom(title, code, result_type, sockets, x, y):
        expr = node(ue.MaterialExpressionCustom, x, y, description=title, code=code, output_type=result_type)
        inputs = []
        for name in sockets:
            pin = ue.CustomInput()
            pin.set_editor_property('input_name', name)
            inputs.append(pin)
        expr.set_editor_property('inputs', inputs)
        for name, source in sockets.items():
            assert GRAPH.connect_material_expressions(source, '', expr, name), name
        return expr

    def output(source, prop, pin=''):
        assert GRAPH.connect_material_property(source, pin, getattr(ue.MaterialProperty, 'MP_' + prop)), prop

    types = ue.CustomMaterialOutputType
    uv = node(ue.MaterialExpressionTextureCoordinate, -1200, 850, coordinate_index=0)
    edge = node(ue.MaterialExpressionTextureCoordinate, -1200, -440, coordinate_index=2)
    period = scalar('FlowPeriodSeconds', 4, -1540, -1370, 'Oil Film', slider_min=1, slider_max=12)
    clock = node(ue.MaterialExpressionTime, -1540, -1510)
    view = node(ue.MaterialExpressionCameraVectorWS, -810, -640)
    paint = scalar('HAL_GroundPaintEdgeEnabled', 0, -1200, -280)
    if trail:
        phase = custom('Oil sheen clock', 'return frac(TimeSeconds / max(Period, 0.25));',
                       types.CMOT_FLOAT1, dict(TimeSeconds=clock, Period=period), -1070, -1160)
        film = custom('Green oil along the driven path', (ART / 'GreenTrailOil.hlsl').read_text(encoding='utf-8'),
                      types.CMOT_FLOAT4, dict(
                          PathUV=node(ue.MaterialExpressionTextureCoordinate, -1200, -550, coordinate_index=3),
                          Edge=edge, Phase=phase, ViewWS=view, PaintEnabled=paint,
                          Body=tint('BottleGreen', (0.0018, 0.021, 0.008), 200),
                          Jade=tint('JadeReflection', (0.017, 0.16, 0.060), 390),
                          Mint=tint('MintReflection', (0.075, 0.24, 0.115), 580)), -350, -330)
    else:
        position = node(ue.MaterialExpressionLocalPosition, -1200, -550)
        travel = scalar('HAL_GroundRippleTravel', 0, -1540, -1040)
        hold = scalar('HAL_GroundRippleHoldSeconds', -1, -1540, -1190)
        phase = custom('Expansion travel and hold clock',
                       'float seconds = Hold < 0 ? TimeSeconds : Hold;\n'
                       'return frac(seconds / max(Period, 0.25) + TravelCm / 4000.0);',
                       types.CMOT_FLOAT1, dict(Hold=hold, TimeSeconds=clock, Period=period, TravelCm=travel), -1070, -1160)
        film = custom('Thin-film reflection and wet edge', (ART / 'ArenaOilFilm.hlsl').read_text(encoding='utf-8'),
                      types.CMOT_FLOAT4, dict(
                          Position=position, Edge=edge, Phase=phase, TravelCm=travel,
                          PaintEnabled=paint,
                          CartoonMix=scalar('CartoonMix', 0.38, -1200, -100, 'Oil Film', slider_min=0, slider_max=1),
                          FilmGain=scalar('FilmGain', 1, -1200, 50, 'Oil Film', slider_min=0, slider_max=2),
                          Teal=tint('TealReflection', (0.010, 0.071, 0.073), 200),
                          Violet=tint('VioletReflection', (0.057, 0.022, 0.078), 390),
                          Copper=tint('CopperReflection', (0.088, 0.048, 0.022), 580),
                          FlowTexture=node(ue.MaterialExpressionTextureObject, -810, -490, texture=texture),
                          ViewWS=view),
                      -350, -330)
    rgb = node(ue.MaterialExpressionComponentMask, -90, -390, r=True, g=True, b=True, a=False)
    assert GRAPH.connect_material_expressions(film, '', rgb, '')
    output(rgb, 'EMISSIVE_COLOR')
    alpha = node(ue.MaterialExpressionComponentMask, -90, -230, r=False, g=False, b=False, a=True)
    assert GRAPH.connect_material_expressions(film, '', alpha, '')

    dissolve_code = (ART.parents[1] / 'SlipperyTrailGraffiti' / 'DissolveMask.hlsl').read_text(encoding='utf-8')
    dissolve = custom('Ground breakup in fixed centimeters', dissolve_code, types.CMOT_FLOAT2, dict(
        UV=uv, InvTile=scalar('HAL_GroundInvTileSize', 1 / 320, -1200, 1010),
        Progress=scalar('HAL_GroundDissolveProgress', 0, -1200, 1170),
        CellSize=scalar('DissolveCellSize', 160, -1200, 1330, 'Dissolve', slider_min=20, slider_max=1000),
        Softness=node(ue.MaterialExpressionConstant, -850, 1400, r=0.04),
        EdgeWidth=node(ue.MaterialExpressionConstant, -850, 1530, r=0.06)), -610, 1010)
    coverage = node(ue.MaterialExpressionComponentMask, -350, 950, r=True, g=False, b=False, a=False)
    assert GRAPH.connect_material_expressions(dissolve, '', coverage, '')
    surface = node(ue.MaterialExpressionMaterialFunctionCall, -580, 320, material_function=ue.load_asset(
        '/Engine/Functions/Engine_MaterialFunctions02/UVs/WorldPositionBehindTranslucency'))
    # Opaque geometry ahead of the oil normally occludes it. Only the top of a shallow,
    # upward-facing road panel is allowed through; tires, car bodies and pillars occlude.
    opacity = custom('Deck contact and opaque occlusion',
                     'float gap = dot(Behind - Surface, Eye);\n'
                     'float3 n = cross(ddx(Behind), ddy(Behind));\n'
                     'float up = abs(n.z) * rsqrt(max(dot(n,n), 1.e-8));\n'
                     'float depth = gap * max(0.5, Eye.z);\n'
                     'float limit = clamp(Tolerance, 1, 20);\n'
                     'float deck = smoothstep(0.56, 0.85, up) * (1 - smoothstep(limit-1, limit, depth));\n'
                     'return Alpha * Coverage * lerp(1, deck, smoothstep(0, 0.6, gap));',
                     types.CMOT_FLOAT1, dict(Behind=surface, Surface=node(ue.MaterialExpressionWorldPosition, -580, 500),
                         Eye=view, Alpha=alpha, Coverage=coverage,
                         Tolerance=scalar('DeckContactCm', 12, -580, 670, 'Ground Contact', slider_min=1, slider_max=20)),
                     140, -160)
    output(opacity, 'OPACITY')
    output(node(ue.MaterialExpressionConstant3Vector, 110, 100, constant=ue.LinearColor(0.0028, 0.0031, 0.0035, 1)),
           'BASE_COLOR')
    output(node(ue.MaterialExpressionConstant, 110, 250, r=0.24), 'ROUGHNESS')
    output(node(ue.MaterialExpressionConstant, 110, 370, r=0.115), 'SPECULAR')

    if not trail:
        normal = custom('Broad surface ripples',
                        'float2 p = Position.xy / max(TravelCm > 0 ? TravelCm : length(Position.xy) - Edge.x, 1.0);\n'
                        'float t = Phase * 6.2831853;\n'
                        'float2 n = float2(.070*sin(3.2*p.x+2.5*p.y+.9*sin(t))+.032*sin(7.4*p.y-t),\n'
                        '                  .065*cos(3.8*p.y-2.0*p.x+.6*cos(t))+.027*cos(8.0*p.x+t));\n'
                        'return normalize(float3(n, 1));', types.CMOT_FLOAT3,
                        dict(Position=position, Phase=phase, TravelCm=travel, Edge=edge), -340, -720)
        output(normal, 'NORMAL')
    shape = custom('Ground surface deformation',
                   'float wave = 0.5 + 0.5 * sin(6.2831853 * (dot(UV, WaveUV.xy) - Phase));\n'
                   'return float3(0, 0, Weight.r * (Height + Amplitude * wave));', types.CMOT_FLOAT3, dict(
                       UV=uv, Weight=node(ue.MaterialExpressionVertexColor, -1200, 1670),
                       Height=scalar('HAL_GroundBulgeHeight', 0, -1200, 1820),
                       Amplitude=scalar('HAL_GroundWaveAmplitude', 0, -1200, 1980),
                       Phase=scalar('HAL_GroundWavePhase', 0, -1200, 2140),
                       WaveUV=node(ue.MaterialExpressionVectorParameter, -1200, 2300, parameter_name='HAL_GroundWaveUV',
                                   default_value=ue.LinearColor(0, 0, 0, 0), group='Runtime Ground')), -500, 1780)
    output(shape, 'WORLD_POSITION_OFFSET')
    GRAPH.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat, False)
    return mat


def bind_area_material(material):
    instance = load_or_create(MATERIALS, 'MI_SlipperyArea_OilFilm', ue.MaterialInstanceConstant,
                              ue.MaterialInstanceConstantFactoryNew)
    if instance.parent != material:
        GRAPH.set_material_instance_parent(instance, material)
        GRAPH.update_material_instance(instance)
        assert ASSETS.save_loaded_asset(instance, False)
    bp = ue.load_asset(AREA_BP)
    actor = ue.get_default_object(bp.generated_class())
    presentation = actor.get_editor_property('presentation').copy()
    if presentation.get_editor_property('ground_material') != instance:
        actor.modify()
        presentation.set_editor_property('ground_material', instance)
        actor.set_editor_property('presentation', presentation)
        ue.BlueprintEditorLibrary.compile_blueprint(bp)
        assert bp.status == ue.BlueprintStatus.BS_UP_TO_DATE, bp.status
        assert ASSETS.save_loaded_asset(bp, False)
    saved = ue.get_default_object(bp.generated_class()).get_editor_property('presentation')
    assert saved.get_editor_property('ground_material') == instance


def build_trail():
    config = ue.load_asset('/Game/Data/Abilities/DA_Ability_SlipperyTrail')
    presentation = config.get_editor_property('presentation').copy()
    ue.log('GREEN_OIL_PREVIOUS ' + presentation.export_text())
    material = build_material(None, trail=True)
    instance = load_or_create(MATERIALS, 'MI_SlipperyTrail_GreenOil', ue.MaterialInstanceConstant,
                              ue.MaterialInstanceConstantFactoryNew)
    GRAPH.set_material_instance_parent(instance, material)
    GRAPH.update_material_instance(instance)
    assert ASSETS.save_loaded_asset(instance, False)
    presentation.set_editor_property('ground_material', instance)
    deformation = presentation.get_editor_property('deformation')
    deformation.set_editor_property('enabled', False)
    presentation.set_editor_property('deformation', deformation)
    config.modify()
    config.set_editor_property('presentation', presentation)
    assert ASSETS.save_loaded_asset(config, False)
    assert config.get_editor_property('presentation').get_editor_property('ground_material') == instance
    ue.log('GREEN_OIL_TRAIL_BUILT ' + presentation.export_text())


if '-halgreenoiltrail' in ue.SystemLibrary.get_command_line().lower():
    build_trail()
else:
    bind_area_material(build_material(import_flow_texture()))
    ue.log('ARENA_OIL_MATERIAL_BUILT')
