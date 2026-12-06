"""Author the four match-floor fixtures and their artwork in Unreal Editor."""
import math
import unreal as u

FOLDER = '/Game/Assets/FX/ArenaNight'
MAP = '/Game/Maps/MVPB_Match'
LIB = u.EditorAssetLibrary
EDIT = u.MaterialEditingLibrary


def existing(name):
    path = FOLDER + '/' + name
    return LIB.load_asset(path) if LIB.does_asset_exist(path) else None


def save(asset):
    if not LIB.save_loaded_asset(asset, False):
        raise RuntimeError('Unable to save ' + asset.get_path_name())


def surface(name, spark=False):
    mat = existing(name)
    if mat:
        return mat
    mat = u.AssetToolsHelpers.get_asset_tools().create_asset(name, FOLDER, u.Material, u.MaterialFactoryNew())
    color = EDIT.create_material_expression(mat, u.MaterialExpressionVertexColor, -500, 0)
    if spark:
        mat.set_editor_property('blend_mode', u.BlendMode.BLEND_ADDITIVE)
        mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
        mat.set_editor_property('two_sided', True)
        intensity = EDIT.create_material_expression(mat, u.MaterialExpressionScalarParameter, -500, 160)
        intensity.set_editor_property('parameter_name', 'SparkIntensity')
        intensity.set_editor_property('default_value', 3.1)
        glow = EDIT.create_material_expression(mat, u.MaterialExpressionMultiply, -220, 0)
        assert EDIT.connect_material_expressions(color, '', glow, 'A')
        assert EDIT.connect_material_expressions(intensity, '', glow, 'B')
        assert EDIT.connect_material_property(glow, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
        assert EDIT.connect_material_property(color, 'A', u.MaterialProperty.MP_OPACITY)
    else:
        assert EDIT.connect_material_property(color, '', u.MaterialProperty.MP_BASE_COLOR)
        for index, (target, value) in enumerate([(u.MaterialProperty.MP_ROUGHNESS, .43),
                                                 (u.MaterialProperty.MP_METALLIC, .58)]):
            scalar = EDIT.create_material_expression(mat, u.MaterialExpressionConstant, -260, 120 + index * 95)
            scalar.set_editor_property('r', value)
            assert EDIT.connect_material_property(scalar, '', target)
    EDIT.recompile_material(mat)
    save(mat)
    return mat


def nozzle_mesh():
    name = 'SM_InfieldSparkNozzle'
    mesh = existing(name)
    if mesh:
        return mesh
    vertices, colors, triangles, uvs = [], [], [], []

    def face(points, color):
        start = len(vertices)
        for x, y, z in points:
            vertices.append(u.Vector(x, y, z))
            colors.append(u.LinearColor(*color, 1.))
            uvs.append(u.Vector2D(.5 + x / 150., .5 + y / 180.))
        for index in range(1, len(points) - 1):
            triangles.append(u.IntVector(start, start + index + 1, start + index))

    def rim(x, y, cut, z):
        return [(-x + cut,-y,z), (x-cut,-y,z), (x,-y+cut,z), (x,y-cut,z),
                (x-cut,y,z), (-x+cut,y,z), (-x,y-cut,z), (-x,-y+cut,z)]

    def bevel(lower, upper, sides):
        for i in range(len(lower)):
            j = (i + 1) % len(lower)
            face([lower[i], lower[j], upper[j], upper[i]], sides)

    steel = (.085, .108, .14)
    lower, top = rim(55, 82, 13, .4), rim(50, 77, 10, 3.8)
    bevel(lower, top, (.18, .21, .24))
    face(top, steel)
    lip, mouth = rim(11, 48, 4, 4.1), rim(7, 44, 2.5, 4.6)
    bevel(lip, mouth, (.52, .29, .08))
    face(mouth, (.009, .012, .018))

    for x in (-37., 37.):
        for y in (-62., 62.):
            bolt = [(x + 5.5 * math.cos(i*math.tau/6), y + 5.5 * math.sin(i*math.tau/6), 4.4) for i in range(6)]
            face(bolt, (.34, .37, .40))
            face([(x-2.8,y-.8,4.6),(x+2.8,y-.8,4.6),(x+2.8,y+.8,4.6),(x-2.8,y+.8,4.6)], (.02,.025,.033))
    for x in (-28., 28.):
        for y in (-30., -10., 10., 30.):
            face([(x-3.,y-3.,4.),(x+3.,y-3.,4.),(x+3.,y+3.,4.),(x-3.,y+3.,4.)], (.012,.016,.023))

    buffers = u.GeometryScriptSimpleMeshBuffers()
    buffers.vertices, buffers.vertex_colors, buffers.triangles, buffers.uv0 = vertices, colors, triangles, uvs
    dynamic = u.DynamicMesh()
    u.GeometryScript_MeshEdits.append_buffers_to_mesh(dynamic, buffers)
    options = u.GeometryScriptCreateNewStaticMeshAssetOptions()
    options.enable_collision = False
    options.enable_recompute_normals = True
    options.enable_recompute_tangents = True
    mesh, outcome = u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(dynamic, FOLDER+'/'+name, options)
    if not mesh or outcome != u.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Unable to create ' + name)
    mesh.set_material(0, surface('M_InfieldSparkNozzle'))
    save(mesh)
    return mesh


def configure():
    levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    assert levels.load_level(MAP)
    fixed = {a.get_actor_label(): a for a in actors.get_all_level_actors()}
    floor, extent = fixed['Floor'].get_actor_bounds(False)
    z = floor.z + extent.z + .6
    mesh, jet = nozzle_mesh(), surface('M_InfieldSparkJet', spark=True)
    # Each jet leans into the arena from its own quadrant. All four share the first infield Fever beat.
    placements = [('NE', 1810, 2030, -151), ('SW', -1740, -1920, 24),
                  ('NW', -2020, 2180, -26), ('SE', 2440, -2140, 153)]
    for index, (name, x, y, yaw) in enumerate(placements):
        label = 'InfieldSpark_' + name
        if label in fixed:
            continue  # A designer may have moved or retuned the installed fixture.
        rotation = u.Rotator(roll=0, pitch=0, yaw=yaw)
        point = actors.spawn_actor_from_class(u.HALStageSparkFountain, u.Vector(x,y,z), rotation)
        assert point
        point.set_actor_label(label)
        point.set_folder_path('Presentation/Match Fireworks/Infield')
        point.set_editor_property('infield', True)
        point.set_editor_property('pair', 0)
        point.set_editor_property('pattern_seed', 331 + index*37)
        point.set_editor_property('elevation', 50.)
        point.set_editor_property('spark_speed', 2100.)
        point.set_editor_property('jet_seconds', .94)
        point.set_editor_property('nozzle_mesh', mesh)
        point.set_editor_property('spark_material', jet)
    assert levels.save_current_level()
    u.log('INFIELD_FIREWORKS_AUTHORED')


if __name__ == '__main__':
    configure()
