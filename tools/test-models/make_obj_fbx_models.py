"""読み込みのテストに使う小さな OBJ・FBX モデルを作る（#69）。

make_gltf_models.py の quad.glb と同じ正方形を、OBJ（+ .mtl）と FBX（ASCII、7.4）で書く。
3 形式で同じ値になることをテストで確かめる。標準ライブラリだけで書く。
出力先は assets/test/models/（.obj・.fbx は LFS）。モデルを変えたらこのスクリプトを直して作り直し、テストも合わせる。

    python tools/test-models/make_obj_fbx_models.py

UV の向き：OBJ・FBX の UV は左下が原点（glTF は左上）。同じ見た目にするため、quad.glb の V を 1 - V にして書く。
"""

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


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    obj, mtl = quad_obj()
    write_text(OUTPUT_DIR / "quad.obj", obj)
    write_text(OUTPUT_DIR / "quad.mtl", mtl)
    write_text(OUTPUT_DIR / "quad.fbx", quad_fbx())


if __name__ == "__main__":
    main()
