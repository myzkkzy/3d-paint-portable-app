"""読み込みのテストに使う小さな OBJ・FBX モデルを作る（#69、#70）。

- quad：make_gltf_models.py の quad.glb と同じ正方形を、OBJ（+ .mtl）と FBX（ASCII、7.4）で書く。
  3 形式で同じ値になることをテストで確かめる
- 後処理（ADR-032）を確かめる OBJ：UV の継ぎ目・法線の生成・面積 0 の三角形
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


def write_text(path, text):
    # 改行は LF にそろえる（作る環境で中身が変わらないように）
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    print(f"wrote {path} ({len(text.encode('utf-8'))} bytes)")


def numbers(values):
    return ",".join(f"{value:g}" for value in values)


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


def quad_fbx():
    """quad.fbx（ASCII、FBX 7.4）。Y-up・右手系・単位は 1（cm）の既定の設定。"""
    positions = [value for position in QUAD_POSITIONS for value in position]
    uvs = [value for uv in QUAD_UVS for value in uv]
    normals = list(QUAD_NORMAL) * len(QUAD_POSITIONS)
    # 多角形の最後の頂点は、番号を -(番号 + 1) にして終わりを示す
    polygon = [0, 1, 2, -(3 + 1)]
    color = numbers(QUAD_COLOR)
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
\t\tP: "UpAxis", "int", "Integer", "",1
\t\tP: "UpAxisSign", "int", "Integer", "",1
\t\tP: "FrontAxis", "int", "Integer", "",2
\t\tP: "FrontAxisSign", "int", "Integer", "",1
\t\tP: "CoordAxis", "int", "Integer", "",0
\t\tP: "CoordAxisSign", "int", "Integer", "",1
\t\tP: "UnitScaleFactor", "double", "Number", "",1
\t}}
}}
Objects:  {{
\tGeometry: 1000, "Geometry::Quad", "Mesh" {{
\t\tVertices: *{len(positions)} {{
\t\t\ta: {numbers(positions)}
\t\t}}
\t\tPolygonVertexIndex: *{len(polygon)} {{
\t\t\ta: {numbers(polygon)}
\t\t}}
\t\tGeometryVersion: 124
\t\tLayerElementNormal: 0 {{
\t\t\tVersion: 101
\t\t\tName: ""
\t\t\tMappingInformationType: "ByPolygonVertex"
\t\t\tReferenceInformationType: "Direct"
\t\t\tNormals: *{len(normals)} {{
\t\t\t\ta: {numbers(normals)}
\t\t\t}}
\t\t}}
\t\tLayerElementUV: 0 {{
\t\t\tVersion: 101
\t\t\tName: "UVMap"
\t\t\tMappingInformationType: "ByPolygonVertex"
\t\t\tReferenceInformationType: "IndexToDirect"
\t\t\tUV: *{len(uvs)} {{
\t\t\t\ta: {numbers(uvs)}
\t\t\t}}
\t\t\tUVIndex: *{len(QUAD_UVS)} {{
\t\t\t\ta: {numbers(range(len(QUAD_UVS)))}
\t\t\t}}
\t\t}}
\t\tLayerElementMaterial: 0 {{
\t\t\tVersion: 101
\t\t\tName: ""
\t\t\tMappingInformationType: "AllSame"
\t\t\tReferenceInformationType: "IndexToDirect"
\t\t\tMaterials: *1 {{
\t\t\t\ta: 0
\t\t\t}}
\t\t}}
\t\tLayer: 0 {{
\t\t\tVersion: 100
\t\t\tLayerElement:  {{
\t\t\t\tType: "LayerElementNormal"
\t\t\t\tTypedIndex: 0
\t\t\t}}
\t\t\tLayerElement:  {{
\t\t\t\tType: "LayerElementUV"
\t\t\t\tTypedIndex: 0
\t\t\t}}
\t\t\tLayerElement:  {{
\t\t\t\tType: "LayerElementMaterial"
\t\t\t\tTypedIndex: 0
\t\t\t}}
\t\t}}
\t}}
\tModel: 2000, "Model::Quad", "Mesh" {{
\t\tVersion: 232
\t\tProperties70:  {{
\t\t}}
\t\tCulling: "CullingOff"
\t}}
\tMaterial: 3000, "Material::{QUAD_MATERIAL}", "" {{
\t\tVersion: 102
\t\tShadingModel: "phong"
\t\tMultiLayer: 0
\t\tProperties70:  {{
\t\t\tP: "DiffuseColor", "Color", "", "A",{color}
\t\t\tP: "DiffuseFactor", "Number", "", "A",1
\t\t}}
\t}}
}}
Connections:  {{
\tC: "OO",2000,0
\tC: "OO",1000,2000
\tC: "OO",3000,2000
}}
"""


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


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    obj, mtl = quad_obj()
    write_text(OUTPUT_DIR / "quad.obj", obj)
    write_text(OUTPUT_DIR / "quad.mtl", mtl)
    write_text(OUTPUT_DIR / "quad.fbx", quad_fbx())
    two_quads_seam()
    two_quads_shared()
    two_quads_fold()
    cube_no_normals()
    degenerate()


if __name__ == "__main__":
    main()
