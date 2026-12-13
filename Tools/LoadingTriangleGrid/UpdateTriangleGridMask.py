"""Update the existing UI material through Editor APIs; preserve its instances and widget assets."""
from pathlib import Path
import hashlib
import json
import shutil
import unreal

MAT = unreal.MaterialEditingLibrary
MATERIAL_PATH = '/Game/UI/Materials/M_UI_Loading_TriangleGrid'


def configure_mask(material):
    """Idempotent mask branch shared with initial material authoring."""
    expressions = list(MAT.get_material_expressions(material))

    def parameter(name, cls, x, y, **defaults):
        matches = []
        for expression in expressions:
            try:
                if str(expression.get_editor_property('parameter_name')) == name:
                    matches.append(expression)
            except Exception:
                pass
        assert len(matches) <= 1, 'Duplicate parameter ' + name
        if matches:
            assert isinstance(matches[0], cls), 'Unexpected parameter type: ' + name
            return matches[0]
        result = MAT.create_material_expression(material, cls, x, y)
        result.set_editor_property('parameter_name', name)
        result.set_editor_property('group', '05 Mask')
        for prop, value in defaults.items():
            result.set_editor_property(prop, value)
        return result

    white = unreal.load_asset('/Engine/EngineResources/WhiteSquareTexture')
    assert white
    texture = parameter('MaskTexture', unreal.MaterialExpressionTextureSampleParameter2D, -500, 1150,
                        texture=white, sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    switch = parameter('UseMask', unreal.MaterialExpressionStaticSwitchParameter, 450, 1150, default_value=False)
    # Reuse helper nodes when the script is run again.
    tagged = {e.get_editor_property('desc'): e for e in expressions if isinstance(e, (unreal.MaterialExpressionConstant, unreal.MaterialExpressionMultiply))}
    opaque = tagged.get('HAL mask disabled: full coverage')
    if opaque is None:
        opaque = MAT.create_material_expression(material, unreal.MaterialExpressionConstant, 100, 1400)
        opaque.set_editor_property('r', 1.0)
        opaque.set_editor_property('desc', 'HAL mask disabled: full coverage')
    coverage = tagged.get('HAL mask coverage: red times alpha')
    if coverage is None:
        coverage = MAT.create_material_expression(material, unreal.MaterialExpressionMultiply, 100, 1150)
        coverage.set_editor_property('desc', 'HAL mask coverage: red times alpha')
    assert MAT.connect_material_expressions(texture, 'R', coverage, 'A')
    assert MAT.connect_material_expressions(texture, 'A', coverage, 'B')
    assert MAT.connect_material_expressions(coverage, '', switch, 'True')
    assert MAT.connect_material_expressions(opaque, '', switch, 'False')
    assert MAT.connect_material_property(switch, '', unreal.MaterialProperty.MP_OPACITY)
    # UE 5.8 keeps the inline-constant flag, which takes precedence over a wire.
    # Its protected editor-only struct needs this narrow Editor scripting API.
    assert unreal.HALMaterialAuthoringLibrary.enable_connected_opacity(material)
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    return texture, switch


def main():
    root = Path(unreal.Paths.project_dir()).resolve()
    out = root / 'Saved/Diagnostics/TriangleGridMask_20261213'
    out.mkdir(parents=True, exist_ok=True)
    material = unreal.load_asset(MATERIAL_PATH)
    assert isinstance(material, unreal.Material)
    assert material.get_editor_property('material_domain') == unreal.MaterialDomain.MD_UI
    # The caller reads the current graph before this operation; retain a local copy of the saved asset.
    saved_file = root / 'Content/UI/Materials/M_UI_Loading_TriangleGrid.uasset'
    backup = out / 'M_UI_Loading_TriangleGrid_Before.uasset'
    if not backup.exists():
        shutil.copy2(saved_file, backup)
    before = {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest() for p in root.joinpath('Content/UI').rglob('*.uasset')}
    expressions = list(MAT.get_material_expressions(material))
    custom = [e for e in expressions if isinstance(e, unreal.MaterialExpressionCustom)
              and {'UV', 'TriangleSize', 'LoopPeriod'}.issubset({str(i.get_editor_property('input_name')) for i in e.get_editor_property('inputs')})]
    assert len(custom) == 1, 'Expected one existing triangle lattice Custom node'
    with unreal.ScopedEditorTransaction('Add triangle grid opacity mask and pixel-correct lattice'):
        custom[0].set_editor_property('code', (root / 'Tools/LoadingTriangleGrid/TriangleGrid.hlsl').read_text(encoding='utf-8'))
        custom[0].set_editor_property('description', 'HAL pixel-correct equilateral lattice, real-time, exact loop')
        texture, switch = configure_mask(material)
        errors = list(MAT.recompile_material(material))
        assert not errors, errors
        assert unreal.EditorAssetLibrary.save_loaded_asset(material)
    task = unreal.AssetExportTask()
    task.object = material
    task.exporter = unreal.ObjectExporterT3D()
    task.filename = str(out / 'M_UI_Loading_TriangleGrid_After.t3d')
    task.automated = True
    task.prompt = False
    task.replace_identical = True
    assert unreal.Exporter.run_asset_export_task(task)
    after = {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest() for p in root.joinpath('Content/UI').rglob('*.uasset')}
    report = {'engine': unreal.SystemLibrary.get_engine_version(), 'material': material.get_path_name(), 'errors': errors,
              'blend_mode': str(material.get_editor_property('blend_mode')), 'default_mask': texture.get_editor_property('texture').get_path_name(),
              'default_use_mask': switch.get_editor_property('default_value'), 'opacity': 'UseMask ? MaskTexture.R * MaskTexture.A : 1',
              'protected_count': len(before), 'changed': [p for p, digest in before.items() if after.get(p) != digest],
              'added': sorted(set(after)-set(before)), 'dirty_after': [p.get_name() for p in unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages()]}
    assert {p.replace('\\', '/') for p in report['changed']}.issubset({'Content/UI/Materials/M_UI_Loading_TriangleGrid.uasset'}), report['changed']
    assert not report['added'], report['added']
    (out / 'Authoring.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    print('TRIANGLE_GRID_MASK_UPDATED ' + json.dumps(report))


if __name__ == '__main__':
    main()
