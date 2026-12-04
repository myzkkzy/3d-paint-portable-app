"""読み込みのテストに使う小さな OBJ・FBX モデルを作る（#69、#70、#71、#74、#75）。

- quad：make_gltf_models.py の quad.glb と同じ正方形を、OBJ（+ .mtl）と FBX（ASCII、7.4）で書く。
  3 形式で同じ値になることをテストで確かめる
- 後処理（ADR-032）を確かめる OBJ：UV の継ぎ目・法線の生成・面積 0 の三角形
- 座標系・単位（ADR-033）を確かめる FBX：同じ形を、軸の向き・単位・右手系／左手系の違う設定で書く
- マテリアルの分け方（#74）を確かめる OBJ・FBX：make_gltf_models.py の multi-primitive.glb と同じ形・マテリアル
- 3 形式で見た目を比べる（#75）色付きの直方体：color-cuboid（make_gltf_models.py もここの定義を使う）
標準ライブラリだけで書く。
出力先は assets/test/models/（.obj・.fbx は LFS）。モデルを変えたらこのスクリプトを直して作り直し、テストも合わせる。

    python tools/test-models/make_obj_fbx_models.py

UV の向き：OBJ・FBX の UV は左下が原点（glTF は左上）。同じ見た目にするため、quad.glb の V を 1 - V にして書く。
"""

import math
import pathlib

OUTPUT_DIR = pathlib.Path(__file__).resolve().parents[2] / "assets" / "test" / "models"

# quad.glb と同じ正方形（xy 平面、+Z 向き、反時計回り）。UV は左下原点で書く
QUAD_POSITIONS = [(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)]
QUAD_UVS = [(0, 0), (1, 0), (1, 1), (0, 1)]
QUAD_NORMAL = (0, 0, 1)
QUAD_MATERIAL = "Red"
QUAD_COLOR = (1.0, 0.0, 0.0)

# 軸ごとに長さの違う四面体（アプリの座標、m）。軸の取り違え・単位・鏡映を見分けられる。
# 面は外から見て反時計回り
TETRA_POSITIONS = [(0, 0, 0), (1, 0, 0), (0, 2, 0), (0, 0, 3)]
TETRA_FACES = [(0, 2, 1), (0, 1, 3), (0, 3, 2), (1, 2, 3)]


def write_text(path, text):
    # 改行は LF にそろえる（作る環境で中身が変わらないように）
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    print(f"wrote {path} ({len(text.encode('utf-8'))} bytes)")


def numbers(values):
    return ",".join(f"{value:g}" for value in values)


def subtract(a, b):
    return [a[i] - b[i] for i in range(3)]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def unit(vector):
    length = math.sqrt(sum(value * value for value in vector))
    return [value / length for value in vector]


def quad_obj():
    """quad.obj と quad.mtl。面は 1 つの四角形（assimp が三角形にする）。"""
    lines = ["# 3DPPA test model generator", "mtllib quad.mtl", "o Quad"]
    lines += [f"v {x} {y} {z}" for x, y, z in QUAD_POSITIONS]
    lines += [f"vt {u} {v}" for u, v in QUAD_UVS]
    lines.append("vn {} {} {}".format(*QUAD_NORMAL))
    lines.append(f"usemtl {QUAD_MATERIAL}")
    lines.append("f " + " ".join(f"{i}/{i}/1" for i in range(1, 5)))
    obj = "\n".join(lines) + "\n"
    mtl = "\n".join(
        [
            "# 3DPPA test model generator",
            f"newmtl {QUAD_MATERIAL}",
            "Kd {} {} {}".format(*QUAD_COLOR),
            "d 1",
        ]
    ) + "\n"
    return obj, mtl


class FbxAxes:
    """FBX の GlobalSettings の座標系。軸は 0 = X、1 = Y、2 = Z。符号は +1 / -1。
    unit_scale は 1 単位が何 cm か（UnitScaleFactor。1 = cm、100 = m）。"""

    def __init__(self, up, up_sign, front, front_sign, coord, coord_sign, unit_scale):
        self.up, self.up_sign = up, up_sign
        self.front, self.front_sign = front, front_sign
        self.coord, self.coord_sign = coord, coord_sign
        self.unit_scale = unit_scale

    @staticmethod
    def axis(index, sign):
        vector = [0, 0, 0]
        vector[index] = sign
        return vector

    def basis(self):
        """ファイルの座標での、右（CoordAxis）・上（UpAxis）・前（FrontAxis）の向き。
        アプリの X・Y・Z に当たる。"""
        return (
            self.axis(self.coord, self.coord_sign),
            self.axis(self.up, self.up_sign),
            self.axis(self.front, self.front_sign),
        )

    def to_file(self, vector, scale=1.0):
        """アプリの座標（右手系・Y が上・m）のベクトルを、このファイルの座標にする。"""
        right, up, front = self.basis()
        return [
            (vector[0] * right[i] + vector[1] * up[i] + vector[2] * front[i]) * scale
            for i in range(3)
        ]

    def left_handed(self):
        right, up, front = self.basis()
        return sum(c * f for c, f in zip(cross(right, up), front)) < 0


# Y-up・右手系・m（アプリと同じ。変換しなくてよい）
FBX_Y_UP_METERS = FbxAxes(up=1, up_sign=1, front=2, front_sign=1, coord=0, coord_sign=1, unit_scale=100)
# Z-up・右手系・cm（3ds Max や Blender の Z-up の書き出しと同じ向き。前は -Y）
FBX_Z_UP_CENTIMETERS = FbxAxes(up=2, up_sign=1, front=1, front_sign=-1, coord=0, coord_sign=1, unit_scale=1)
# Y-up・左手系（前が -Z）・m。アプリの座標に直すと鏡に映したように反転するので、面の向きも直す必要がある
FBX_LEFT_HANDED = FbxAxes(up=1, up_sign=1, front=2, front_sign=-1, coord=0, coord_sign=1, unit_scale=100)


def fbx_text(axes, name, positions, polygons, with_normals=True, uvs=None, material=None,
             materials=None, polygon_materials=None):
    """アプリの座標（右手系・Y が上・m）で表した形を、axes の座標系・単位の FBX（ASCII、FBX 7.4）にする。
    読み込んでアプリの座標に直すと、元の形に戻る。

    polygons：外から見て反時計回りの頂点の番号の組
    with_normals：面の法線を書くか（False なら読み込みで作る）
    uvs：(UV の値, polygons と同じ形の UV の番号の組)
    material：(名前, (r, g, b))。すべての面がこのマテリアルを使う
    materials・polygon_materials：マテリアルの一覧と、面ごとに使うマテリアルの番号（material の代わり）
    """
    # 1 単位が unit_scale cm なので、m の値は 100 / unit_scale 倍の数で書く
    scale = 100.0 / axes.unit_scale
    file_positions = [value for position in positions for value in axes.to_file(position, scale)]
    # 左手系のファイルでは、同じ面を表すために頂点の順番が逆になる（先頭はそのまま）
    def file_order(polygon):
        return [polygon[0]] + list(reversed(polygon[1:])) if axes.left_handed() else list(polygon)

    ordered = [file_order(polygon) for polygon in polygons]
    # 多角形の最後の頂点は、番号を -(番号 + 1) にして終わりを示す
    polygon_indices = [
        value for polygon in ordered for value in polygon[:-1] + [-(polygon[-1] + 1)]
    ]

    layers = []
    elements = ""
    if with_normals:
        normals = []
        for polygon, file_polygon in zip(polygons, ordered):
            a, b, c = (positions[i] for i in polygon[:3])
            normal = axes.to_file(unit(cross(subtract(b, a), subtract(c, a))))
            normals += normal * len(file_polygon)
        elements += f"""\t\tLayerElementNormal: 0 {{
\t\t\tVersion: 101
\t\t\tName: ""
\t\t\tMappingInformationType: "ByPolygonVertex"
\t\t\tReferenceInformationType: "Direct"
\t\t\tNormals: *{len(normals)} {{
\t\t\t\ta: {numbers(normals)}
\t\t\t}}
\t\t}}
"""
        layers.append("LayerElementNormal")
    if uvs is not None:
        uv_values, uv_polygons = uvs
        uv_flat = [value for uv in uv_values for value in uv]
        uv_indices = [value for uv_polygon in uv_polygons for value in file_order(uv_polygon)]
        elements += f"""\t\tLayerElementUV: 0 {{
\t\t\tVersion: 101
\t\t\tName: "UVMap"
\t\t\tMappingInformationType: "ByPolygonVertex"
\t\t\tReferenceInformationType: "IndexToDirect"
\t\t\tUV: *{len(uv_flat)} {{
\t\t\t\ta: {numbers(uv_flat)}
\t\t\t}}
\t\t\tUVIndex: *{len(uv_indices)} {{
\t\t\t\ta: {numbers(uv_indices)}
\t\t\t}}
\t\t}}
"""
        layers.append("LayerElementUV")
    material_object = ""
    material_connection = ""
    if material is not None:
        materials, polygon_materials = [material], None
    if materials is not None:
        # 面ごとのマテリアルの番号。AllSame なら 1 つだけ書く
        mapping = "AllSame" if polygon_materials is None else "ByPolygon"
        material_indices = [0] if polygon_materials is None else polygon_materials
        elements += f"""\t\tLayerElementMaterial: 0 {{
\t\t\tVersion: 101
\t\t\tName: ""
\t\t\tMappingInformationType: "{mapping}"
\t\t\tReferenceInformationType: "IndexToDirect"
\t\t\tMaterials: *{len(material_indices)} {{
\t\t\t\ta: {numbers(material_indices)}
\t\t\t}}
\t\t}}
"""
        layers.append("LayerElementMaterial")
        # Model につなぐ順が、マテリアルの番号になる
        for number, (material_name, color) in enumerate(materials):
            object_id = 3000 + number
            material_object += f"""\tMaterial: {object_id}, "Material::{material_name}", "" {{
\t\tVersion: 102
\t\tShadingModel: "phong"
\t\tMultiLayer: 0
\t\tProperties70:  {{
\t\t\tP: "DiffuseColor", "Color", "", "A",{numbers(color)}
\t\t\tP: "DiffuseFactor", "Number", "", "A",1
\t\t}}
\t}}
"""
            material_connection += f'\tC: "OO",{object_id},2000\n'
    layer = "".join(
        f"""\t\t\tLayerElement:  {{
\t\t\t\tType: "{element}"
\t\t\t\tTypedIndex: 0
\t\t\t}}
"""
        for element in layers
    )
    return f"""; FBX 7.4.0 project file
; 3DPPA test model generator
FBXHeaderExtension:  {{
\tFBXHeaderVersion: 1003
\tFBXVersion: 7400
\tCreator: "3DPPA test model generator"
}}
GlobalSettings:  {{
\tVersion: 1000
\tProperties70:  {{
\t\tP: "UpAxis", "int", "Integer", "",{axes.up}
\t\tP: "UpAxisSign", "int", "Integer", "",{axes.up_sign}
\t\tP: "FrontAxis", "int", "Integer", "",{axes.front}
\t\tP: "FrontAxisSign", "int", "Integer", "",{axes.front_sign}
\t\tP: "CoordAxis", "int", "Integer", "",{axes.coord}
\t\tP: "CoordAxisSign", "int", "Integer", "",{axes.coord_sign}
\t\tP: "UnitScaleFactor", "double", "Number", "",{axes.unit_scale:g}
\t}}
}}
Objects:  {{
\tGeometry: 1000, "Geometry::{name}", "Mesh" {{
\t\tVertices: *{len(file_positions)} {{
\t\t\ta: {numbers(file_positions)}
\t\t}}
\t\tPolygonVertexIndex: *{len(polygon_indices)} {{
\t\t\ta: {numbers(polygon_indices)}
\t\t}}
\t\tGeometryVersion: 124
{elements}\t\tLayer: 0 {{
\t\t\tVersion: 100
{layer}\t\t}}
\t}}
\tModel: 2000, "Model::{name}", "Mesh" {{
\t\tVersion: 232
\t\tProperties70:  {{
\t\t}}
\t\tCulling: "CullingOff"
\t}}
{material_object}}}
Connections:  {{
\tC: "OO",2000,0
\tC: "OO",1000,2000
{material_connection}}}
"""


def quad_fbx(axes):
    """quad.glb と同じ正方形を、axes の座標系・単位で書いた FBX。"""
    return fbx_text(
        axes,
        "Quad",
        QUAD_POSITIONS,
        [(0, 1, 2, 3)],
        uvs=(QUAD_UVS, [(0, 1, 2, 3)]),
        material=(QUAD_MATERIAL, QUAD_COLOR),
    )


def tetra_fbx(axes, with_normals=True):
    """TETRA_POSITIONS の四面体を、axes の座標系・単位で書いた FBX。"""
    return fbx_text(axes, "Tetra", TETRA_POSITIONS, TETRA_FACES, with_normals=with_normals)


def write_obj(name, positions, faces, uvs=None):
    """マテリアルの無い OBJ を書く。faces は頂点の番号（0 から）の組。uvs があれば、faces と同じ形の UV の番号の組。
    法線は書かない（読み込みで作る）。"""
    lines = ["# 3DPPA test model generator", f"o {name}"]
    lines += ["v {:g} {:g} {:g}".format(*position) for position in positions]
    if uvs is not None:
        uv_values, uv_faces = uvs
        lines += ["vt {:g} {:g}".format(*uv) for uv in uv_values]
        for face, uv_face in zip(faces, uv_faces):
            lines.append("f " + " ".join(f"{v + 1}/{t + 1}" for v, t in zip(face, uv_face)))
    else:
        lines += ["f " + " ".join(str(v + 1) for v in face) for face in faces]
    write_text(OUTPUT_DIR / f"{name}.obj", "\n".join(lines) + "\n")


# 2 枚の正方形を x = 0 の辺でつないだ長方形（xy 平面、+Z 向き）。位置は 6 つ
TWO_QUADS_POSITIONS = [(-1, -1, 0), (0, -1, 0), (0, 1, 0), (-1, 1, 0), (1, -1, 0), (1, 1, 0)]
TWO_QUADS_FACES = [(0, 1, 2, 3), (1, 4, 5, 2)]


def two_quads_seam():
    """つないだ辺で UV が分かれている（左右が別の UV アイランド）。結合しても頂点は 8 つのまま。"""
    uvs = [(0, 0), (0.4, 0), (0.4, 1), (0, 1), (0.6, 0), (1, 0), (1, 1), (0.6, 1)]
    write_obj("two-quads-seam", TWO_QUADS_POSITIONS, TWO_QUADS_FACES,
              (uvs, [(0, 1, 2, 3), (4, 5, 6, 7)]))


def two_quads_shared():
    """つないだ辺で UV も同じ（1 つの UV アイランド）。結合すると頂点は 6 つになる。"""
    uvs = [((x + 1) / 2, (y + 1) / 2) for x, y, _ in TWO_QUADS_POSITIONS]
    write_obj("two-quads-shared", TWO_QUADS_POSITIONS, TWO_QUADS_FACES, (uvs, TWO_QUADS_FACES))


def two_quads_fold():
    """右の正方形を x = 0 の辺で 30 度折った形（UV は 1 つのアイランド、法線なし）。
    30 度は法線をつなぐ角度（80 度）より小さいので、折り目の頂点の法線はなめらかにつながる。"""
    angle = math.radians(30)
    x, z = math.cos(angle), -math.sin(angle)
    positions = TWO_QUADS_POSITIONS[:4] + [(x, -1, z), (x, 1, z)]
    uvs = [(u, (y + 1) / 2) for u, (_, y, _) in zip([0, 0.5, 0.5, 0, 1, 1], positions)]
    write_obj("two-quads-fold", positions, TWO_QUADS_FACES, (uvs, TWO_QUADS_FACES))


def cube_no_normals():
    """法線の無い立方体（一辺 2、中心が原点）。面ごとに UV の正方形を使う。
    角は 90 度で、法線をつなぐ角度（80 度）より大きいので、面ごとに頂点が分かれる（24 頂点）。"""
    positions = [(x, y, z) for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)]

    def index(x, y, z):
        return positions.index((x, y, z))

    faces = [
        (index(1, -1, -1), index(1, 1, -1), index(1, 1, 1), index(1, -1, 1)),  # +X
        (index(-1, -1, 1), index(-1, 1, 1), index(-1, 1, -1), index(-1, -1, -1)),  # -X
        (index(-1, 1, 1), index(1, 1, 1), index(1, 1, -1), index(-1, 1, -1)),  # +Y
        (index(-1, -1, -1), index(1, -1, -1), index(1, -1, 1), index(-1, -1, 1)),  # -Y
        (index(-1, -1, 1), index(1, -1, 1), index(1, 1, 1), index(-1, 1, 1)),  # +Z
        (index(1, -1, -1), index(-1, -1, -1), index(-1, 1, -1), index(1, 1, -1)),  # -Z
    ]
    uvs = [(0, 0), (1, 0), (1, 1), (0, 1)]
    write_obj("cube-no-normals", positions, faces, (uvs, [(0, 1, 2, 3)] * len(faces)))


def degenerate():
    """quad と同じ正方形に、面積 0 の三角形（一直線に並んだ 3 点）を足したもの。"""
    positions = QUAD_POSITIONS + [(2, 0, 0), (3, 0, 0), (4, 0, 0)]
    write_obj("degenerate", positions, [(0, 1, 2, 3), (4, 5, 6)])


# マテリアルの分け方の確認用（#74）：x = 0 でつないだ 2 枚の正方形。左は Left（緑）、右は Right（青）。
# マテリアルの一覧には、どの面も使わない Unused が間にある（multi-primitive.glb と同じ）
MATERIALS = [("Left", (0.0, 1.0, 0.0)), ("Unused", (0.5, 0.5, 0.5)), ("Right", (0.0, 0.0, 1.0))]
SPLIT_QUAD_UVS = [(0, 0), (1, 0), (1, 1), (0, 1)]


def two_quads_materials_obj(name, left_material):
    """左と右の正方形を、別々のマテリアルで書いた OBJ（.mtl は two-quads-materials.mtl）。
    left_material が None なら、左の面を最初の usemtl より前に書く
    （assimp は、その後の最初の usemtl のマテリアルにまとめる）。"""
    lines = ["# 3DPPA test model generator", "mtllib two-quads-materials.mtl", "o TwoQuads"]
    lines += ["v {:g} {:g} {:g}".format(*position) for position in TWO_QUADS_POSITIONS]
    lines += ["vt {:g} {:g}".format(*uv) for uv in SPLIT_QUAD_UVS]
    lines.append("vn 0 0 1")
    for material, face in ((left_material, TWO_QUADS_FACES[0]), ("Right", TWO_QUADS_FACES[1])):
        if material is not None:
            lines.append(f"usemtl {material}")
        lines.append("f " + " ".join(f"{v + 1}/{t + 1}/1" for t, v in enumerate(face)))
    write_text(OUTPUT_DIR / f"{name}.obj", "\n".join(lines) + "\n")


def two_quads_materials_mtl():
    lines = ["# 3DPPA test model generator"]
    for name, color in MATERIALS:
        lines += [f"newmtl {name}", "Kd {:g} {:g} {:g}".format(*color), "d 1"]
    write_text(OUTPUT_DIR / "two-quads-materials.mtl", "\n".join(lines) + "\n")


def two_quads_materials_fbx():
    """1 つのメッシュで、面ごとにマテリアルを変えた FBX（左は 0 番の Left、右は 2 番の Right）。"""
    return fbx_text(
        FBX_Y_UP_METERS,
        "TwoQuads",
        TWO_QUADS_POSITIONS,
        TWO_QUADS_FACES,
        uvs=(SPLIT_QUAD_UVS, [(0, 1, 2, 3), (0, 1, 2, 3)]),
        materials=MATERIALS,
        polygon_materials=[0, 2],
    )


# 3 形式で見た目を比べる色付きの直方体（#75）。中心が原点で、軸ごとに長さが違う（x 2・y 1.2・z 1.6）。
# +X は赤・+Y は緑・+Z は青、裏側の 3 面は灰色。斜め上（+X・+Y・+Z の側）から見ると赤・緑・青の 3 面だけが見え、
# 軸の向きや面の向きを間違えると灰色の面が見える
CUBOID_HALF = (1.0, 0.6, 0.8)
CUBOID_MATERIALS = [
    ("Red", (1.0, 0.0, 0.0)),
    ("Green", (0.0, 1.0, 0.0)),
    ("Blue", (0.0, 0.0, 1.0)),
    ("Gray", (0.5, 0.5, 0.5)),
]
# 面ごとの (外向きの法線, 右, 上, マテリアルの番号)。右 × 上 = 法線（外から見て反時計回り）
CUBOID_FACES = [
    ((1, 0, 0), (0, 0, -1), (0, 1, 0), 0),
    ((-1, 0, 0), (0, 0, 1), (0, 1, 0), 3),
    ((0, 1, 0), (1, 0, 0), (0, 0, -1), 1),
    ((0, -1, 0), (1, 0, 0), (0, 0, 1), 3),
    ((0, 0, 1), (1, 0, 0), (0, 1, 0), 2),
    ((0, 0, -1), (-1, 0, 0), (0, 1, 0), 3),
]
# 面の角の順（左下・右下・右上・左上）と、その UV（左下原点）
CUBOID_CORNER_SIGNS = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
CUBOID_UVS = [(0, 0), (1, 0), (1, 1), (0, 1)]


def cuboid_face_corners(face):
    """面の 4 つの角の位置（アプリの座標、m）。"""
    normal, right, up, _ = face
    return [
        tuple(CUBOID_HALF[i] * (normal[i] + sign_right * right[i] + sign_up * up[i]) for i in range(3))
        for sign_right, sign_up in CUBOID_CORNER_SIGNS
    ]


def cuboid_positions():
    """8 つの角の位置と、面ごとの角の番号。"""
    positions = []
    faces = []
    for face in CUBOID_FACES:
        corners = []
        for corner in cuboid_face_corners(face):
            if corner not in positions:
                positions.append(corner)
            corners.append(positions.index(corner))
        faces.append(tuple(corners))
    return positions, faces


def color_cuboid_obj():
    """color-cuboid.obj と color-cuboid.mtl。面ごとに usemtl を書く（灰色は 3 か所に分かれる）。"""
    positions, faces = cuboid_positions()
    lines = ["# 3DPPA test model generator", "mtllib color-cuboid.mtl", "o ColorCuboid"]
    lines += ["v {:g} {:g} {:g}".format(*position) for position in positions]
    lines += ["vt {:g} {:g}".format(*uv) for uv in CUBOID_UVS]
    lines += ["vn {:g} {:g} {:g}".format(*face[0]) for face in CUBOID_FACES]
    for number, (face, corners) in enumerate(zip(CUBOID_FACES, faces)):
        lines.append(f"usemtl {CUBOID_MATERIALS[face[3]][0]}")
        lines.append("f " + " ".join(f"{v + 1}/{t + 1}/{number + 1}" for t, v in enumerate(corners)))
    obj = "\n".join(lines) + "\n"
    mtl_lines = ["# 3DPPA test model generator"]
    for name, color in CUBOID_MATERIALS:
        mtl_lines += [f"newmtl {name}", "Kd {:g} {:g} {:g}".format(*color), "d 1"]
    return obj, "\n".join(mtl_lines) + "\n"


def color_cuboid_fbx(axes):
    """色付きの直方体を、axes の座標系・単位で書いた FBX（1 つのメッシュで、面ごとにマテリアルを変える）。"""
    positions, faces = cuboid_positions()
    return fbx_text(
        axes,
        "ColorCuboid",
        positions,
        faces,
        uvs=(CUBOID_UVS, [(0, 1, 2, 3)] * len(faces)),
        materials=CUBOID_MATERIALS,
        polygon_materials=[face[3] for face in CUBOID_FACES],
    )


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    obj, mtl = quad_obj()
    write_text(OUTPUT_DIR / "quad.obj", obj)
    write_text(OUTPUT_DIR / "quad.mtl", mtl)
    write_text(OUTPUT_DIR / "quad.fbx", quad_fbx(FBX_Y_UP_METERS))
    write_text(OUTPUT_DIR / "quad-zup-cm.fbx", quad_fbx(FBX_Z_UP_CENTIMETERS))
    write_text(OUTPUT_DIR / "tetra-yup-m.fbx", tetra_fbx(FBX_Y_UP_METERS))
    write_text(OUTPUT_DIR / "tetra-zup-cm.fbx", tetra_fbx(FBX_Z_UP_CENTIMETERS))
    write_text(OUTPUT_DIR / "tetra-left-handed.fbx", tetra_fbx(FBX_LEFT_HANDED))
    write_text(
        OUTPUT_DIR / "tetra-left-handed-no-normals.fbx",
        tetra_fbx(FBX_LEFT_HANDED, with_normals=False),
    )
    two_quads_seam()
    two_quads_shared()
    two_quads_fold()
    cube_no_normals()
    degenerate()
    two_quads_materials_mtl()
    two_quads_materials_obj("two-quads-materials", "Left")
    two_quads_materials_obj("default-material", None)
    write_text(OUTPUT_DIR / "two-quads-materials.fbx", two_quads_materials_fbx())
    obj, mtl = color_cuboid_obj()
    write_text(OUTPUT_DIR / "color-cuboid.obj", obj)
    write_text(OUTPUT_DIR / "color-cuboid.mtl", mtl)
    write_text(OUTPUT_DIR / "color-cuboid.fbx", color_cuboid_fbx(FBX_Y_UP_METERS))
    write_text(OUTPUT_DIR / "color-cuboid-zup-cm.fbx", color_cuboid_fbx(FBX_Z_UP_CENTIMETERS))


if __name__ == "__main__":
    main()
