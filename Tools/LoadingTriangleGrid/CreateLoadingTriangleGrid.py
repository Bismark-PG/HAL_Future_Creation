"""Run inside Unreal Editor to author the loading background and update its existing Image.

The two material assets are owned by this script. The loading WBP is read and exported
before changing only IMG_Background's brush and tint. Reports stay in ignored Saved.
"""
import hashlib
import json
import runpy
from pathlib import Path
import unreal

ROOT = Path(unreal.Paths.project_dir()).resolve()
OUT = ROOT / 'Saved/Diagnostics/LoadingTriangleGrid_20261210'
OUT.mkdir(parents=True, exist_ok=True)
DEST = '/Game/UI/Materials'
WIDGET = '/Game/UI/GameFlow/Screens/MatchFlow/WBP_GF_Loading'
MAT = unreal.MaterialEditingLibrary
ASSET = unreal.EditorAssetLibrary
TOOLS = unreal.AssetToolsHelpers.get_asset_tools()
SCALARS = (
    ('TriangleSize', 600.0 / 1080.0, .05, 2.0, '01 Geometry'),
    ('BrightnessIntensity', .5, 0.0, 1.0, '02 Appearance'),
    ('AnimationSpeed', 1.0, 0.0, 3.0, '03 Animation'),
    ('LoopPeriod', 60.0, 1.0, 300.0, '03 Animation'),
    ('Seed', 17.0, 0.0, 65535.0, '03 Animation'),
    ('UsePreviewTime', 0.0, 0.0, 1.0, '04 Preview Only'),
    ('PreviewTime', 0.0, 0.0, 60.0, '04 Preview Only'),
)


def color(hex_rgb):
    rgb = [int(hex_rgb[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    return unreal.LinearColor(*[v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4 for v in rgb], 1.0)


def ensure(path, cls, factory):
    asset = unreal.load_asset(path)
    if asset is None:
        folder, name = path.rsplit('/', 1)
        asset = TOOLS.create_asset(name, folder, cls, factory)
    assert isinstance(asset, cls), path
    return asset


def node(material, cls, x, y, **props):
    result = MAT.create_material_expression(material, cls, x, y)
    assert result
    for name, value in props.items():
        result.set_editor_property(name, value)
    return result


def wire(source, target, pin, output=''):
    assert MAT.connect_material_expressions(source, output, target, pin), pin


baseline = {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in (ROOT / 'Content/UI').rglob('*.uasset')}
report = {'engine': unreal.SystemLibrary.get_engine_version(), 'success': False}
try:
    bp = unreal.load_asset(WIDGET)
    tree = unreal.find_object(bp, 'WidgetTree')
    image = unreal.find_object(tree, 'IMG_Background')
    assert isinstance(image, unreal.Image), 'Existing background Image not found'
    assert image.get_parent().get_name() != 'WBP_MapLoadingText'
    task = unreal.AssetExportTask()
    task.object = bp
    task.exporter = unreal.ObjectExporterT3D()
    task.filename = str(OUT / 'WBP_GF_Loading_Before.t3d')
    task.automated = True
    task.prompt = False
    task.replace_identical = True
    assert unreal.Exporter.run_asset_export_task(task)
    old_brush = image.get_editor_property('brush')
    report['before'] = {'brush': old_brush.export_text(),
                        'tint': image.get_editor_property('color_and_opacity').export_text(),
                        'slot': image.get_editor_property('slot').get_editor_property('layout_data').export_text()}
    material = ensure(DEST + '/M_UI_Loading_TriangleGrid', unreal.Material, unreal.MaterialFactoryNew())
    material.set_editor_property('material_domain', unreal.MaterialDomain.MD_UI)
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    for _ in range(16):
        expressions = list(MAT.get_material_expressions(material))
        if not expressions:
            break
        for expression in expressions:
            MAT.delete_material_expression(material, expression)
    assert not MAT.get_material_expressions(material)
    pins = ['UV', 'RealSeconds'] + [item[0] for item in SCALARS] + ['BaseColor', 'HighlightColor']
    inputs = []
    for name in pins:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name', name)
        inputs.append(pin)
    custom = node(material, unreal.MaterialExpressionCustom, 400, 0,
                  code=(ROOT / 'Tools/LoadingTriangleGrid/TriangleGrid.hlsl').read_text(encoding='utf-8'),
                  output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  inputs=inputs, description='HAL fixed equilateral lattice, real-time, exact loop')
    wire(node(material, unreal.MaterialExpressionTextureCoordinate, -500, -200), custom, 'UV')
    wire(node(material, unreal.MaterialExpressionTime, -500, -100, ignore_pause=True), custom, 'RealSeconds')
    for index, (name, default, minimum, maximum, group) in enumerate(SCALARS):
        wire(node(material, unreal.MaterialExpressionScalarParameter, -500, index * 100,
                  parameter_name=name, default_value=default, slider_min=minimum,
                  slider_max=maximum, group=group), custom, name)
    for index, (name, hex_rgb) in enumerate((('BaseColor', '411D87'), ('HighlightColor', '9C73E6'))):
        wire(node(material, unreal.MaterialExpressionVectorParameter, -500, 750 + index * 150,
                  parameter_name=name, default_value=color(hex_rgb), group='02 Appearance'), custom, name, 'RGB')
    assert MAT.connect_material_property(custom, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    runpy.run_path(str(ROOT / 'Tools/LoadingTriangleGrid/UpdateTriangleGridMask.py'),
                   run_name='hal_triangle_grid_mask')['configure_mask'](material)
    MAT.recompile_material(material)
    instance = ensure(DEST + '/MI_UI_Loading_TriangleGrid', unreal.MaterialInstanceConstant,
                      unreal.MaterialInstanceConstantFactoryNew())
    MAT.set_material_instance_parent(instance, material)
    # Explicit defaults make the intended 50% preview intensity reviewable in the MI.
    for name, default, *_ in SCALARS:
        MAT.set_material_instance_scalar_parameter_value(instance, name, default)
    for asset in (material, instance):
        assert ASSET.save_loaded_asset(asset)
    brush = image.get_editor_property('brush')
    brush.set_editor_property('resource_object', instance)
    brush.set_editor_property('draw_as', unreal.SlateBrushDrawType.IMAGE)
    brush.set_editor_property('tint_color', unreal.SlateColor(specified_color=unreal.LinearColor.WHITE))
    image.set_editor_property('brush', brush)
    image.set_editor_property('color_and_opacity', unreal.LinearColor.WHITE)
    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    assert bp.get_editor_property('status') != unreal.BlueprintStatus.BS_ERROR
    assert ASSET.save_loaded_asset(bp)
    report['after'] = {'brush': image.get_editor_property('brush').export_text(),
                       'tint': image.get_editor_property('color_and_opacity').export_text(),
                       'slot': image.get_editor_property('slot').get_editor_property('layout_data').export_text()}
    report['parameters'] = [str(p) for p in MAT.get_scalar_parameter_names(instance)]
    report['success'] = True
finally:
    after = {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in (ROOT / 'Content/UI').rglob('*.uasset')}
    report['changed'] = [p for p, digest in baseline.items() if after.get(p) != digest]
    report['added'] = sorted(set(after) - set(baseline))
    (OUT / 'Authoring.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
unreal.log('LOADING_TRIANGLE_GRID_AUTHORING_COMPLETE')
