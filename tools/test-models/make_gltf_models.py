"""読み込みのテストに使う小さな glTF モデル（.glb）を作る（#32、#71、#74、#75、#110）。

標準ライブラリだけで書き、値が分かっているモデルを作る（テストで頂点数・UV・マテリアル・変換を確かめる）。
出力先は assets/test/models/（LFS）。モデルを変えたらこのスクリプトを直して作り直し、テストも合わせる。

    python tools/test-models/make_gltf_models.py
"""

import json
import pathlib
import struct
import zlib

# 3 形式で見た目を比べる直方体（#75）は、OBJ・FBX と同じ定義を使う
from make_obj_fbx_models import CUBOID_FACES, CUBOID_MATERIALS, CUBOID_UVS, cuboid_face_corners

OUTPUT_DIR = pathlib.Path(__file__).resolve().parents[2] / "assets" / "test" / "models"

FLOAT = 5126
UNSIGNED_SHORT = 5123
ARRAY_BUFFER = 34962
ELEMENT_ARRAY_BUFFER = 34963
MODE_POINTS = 0
MODE_TRIANGLES = 4


class GltfBuilder:
    """バッファ・accessor・メッシュを順に足して glTF を組み立てる。"""

    def __init__(self):
        self.binary = bytearray()
        self.gltf = {
            "asset": {"version": "2.0", "generator": "3DPPA test model generator"},
            "buffers": [],
            "bufferViews": [],
            "accessors": [],
            "meshes": [],
            "nodes": [],
            "scenes": [{"nodes": []}],
            "scene": 0,
        }

    def _add_view(self, data, target):
        while len(self.binary) % 4 != 0:
            self.binary.append(0)
        offset = len(self.binary)
        self.binary.extend(data)
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
        if target is not None:  # 画像には target を付けない
            view["target"] = target
        self.gltf["bufferViews"].append(view)
        return len(self.gltf["bufferViews"]) - 1

    def add_floats(self, rows, kind):
        """rows（同じ長さの数の組）を VEC2 / VEC3 の accessor にする。"""
        data = b"".join(struct.pack("<" + "f" * len(row), *row) for row in rows)
        view = self._add_view(data, ARRAY_BUFFER)
        size = len(rows[0])
        accessor = {
            "bufferView": view,
            "componentType": FLOAT,
            "count": len(rows),
            "type": kind,
        }
        if kind == "VEC3":  # POSITION には min / max が必須
            accessor["min"] = [min(row[i] for row in rows) for i in range(size)]
            accessor["max"] = [max(row[i] for row in rows) for i in range(size)]
        self.gltf["accessors"].append(accessor)
        return len(self.gltf["accessors"]) - 1

    def add_indices(self, indices):
        data = struct.pack("<" + "H" * len(indices), *indices)
        view = self._add_view(data, ELEMENT_ARRAY_BUFFER)
        self.gltf["accessors"].append(
            {
                "bufferView": view,
                "componentType": UNSIGNED_SHORT,
                "count": len(indices),
                "type": "SCALAR",
            }
        )
        return len(self.gltf["accessors"]) - 1

    def add_material(self, name, color, metallic=None, roughness=None):
        """metallic・roughness を省くと書かない（glTF の決まりで、どちらも 1.0 とみなされる）。"""
        materials = self.gltf.setdefault("materials", [])
        pbr = {"baseColorFactor": color}
        if metallic is not None:
            pbr["metallicFactor"] = metallic
        if roughness is not None:
            pbr["roughnessFactor"] = roughness
        materials.append({"name": name, "pbrMetallicRoughness": pbr})
        return len(materials) - 1

    def add_texture(self, name, png):
        """PNG を埋め込み、それを使うテクスチャの番号を返す。"""
        images = self.gltf.setdefault("images", [])
        textures = self.gltf.setdefault("textures", [])
        images.append({"name": name, "mimeType": "image/png", "bufferView": self._add_view(png, None)})
        textures.append({"source": len(images) - 1})
        return len(textures) - 1

    def add_primitive(self, positions, indices=None, normals=None, uvs=None, material=None,
                      mode=MODE_TRIANGLES):
        """メッシュの部分（primitive）を作る。add_mesh_primitives に渡す。"""
        attributes = {"POSITION": self.add_floats(positions, "VEC3")}
        if normals is not None:
            attributes["NORMAL"] = self.add_floats(normals, "VEC3")
        if uvs is not None:
            attributes["TEXCOORD_0"] = self.add_floats(uvs, "VEC2")
        primitive = {"attributes": attributes, "mode": mode}
        if indices is not None:
            primitive["indices"] = self.add_indices(indices)
        if material is not None:
            primitive["material"] = material
        return primitive

    def add_mesh_primitives(self, name, primitives):
        """複数の primitive（マテリアルの違う部分など）からなるメッシュを足す。"""
        self.gltf["meshes"].append({"name": name, "primitives": primitives})
        return len(self.gltf["meshes"]) - 1

    def add_mesh(self, name, positions, indices=None, normals=None, uvs=None, material=None,
                 mode=MODE_TRIANGLES):
        primitive = self.add_primitive(positions, indices, normals, uvs, material, mode)
        return self.add_mesh_primitives(name, [primitive])

    def add_node(self, mesh=None, translation=None, rotation=None, scale=None, children=None,
                 root=True):
        """ノードを足す。root が True ならシーンの直下に置く（False なら children で親につなぐ）。"""
        node = {}
        if mesh is not None:
            node["mesh"] = mesh
        if translation is not None:
            node["translation"] = translation
        if rotation is not None:
            node["rotation"] = rotation  # クォータニオン (x, y, z, w)
        if scale is not None:
            node["scale"] = scale
        if children is not None:
            node["children"] = children
        self.gltf["nodes"].append(node)
        index = len(self.gltf["nodes"]) - 1
        if root:
            self.gltf["scenes"][0]["nodes"].append(index)
        return index

    def write_glb(self, path):
        self.gltf["buffers"] = [{"byteLength": len(self.binary)}]
        json_bytes = json.dumps(self.gltf, separators=(",", ":")).encode("utf-8")
        json_bytes += b" " * ((4 - len(json_bytes) % 4) % 4)
        binary = bytes(self.binary) + b"\0" * ((4 - len(self.binary) % 4) % 4)
        length = 12 + 8 + len(json_bytes) + 8 + len(binary)
        with open(path, "wb") as file:
            file.write(struct.pack("<4sII", b"glTF", 2, length))
            file.write(struct.pack("<I4s", len(json_bytes), b"JSON"))
            file.write(json_bytes)
            file.write(struct.pack("<I4s", len(binary), b"BIN\0"))
            file.write(binary)
        print(f"wrote {path} ({length} bytes)")


def make_png(size, color_at):
    """1 辺 size の RGB の PNG を作る。color_at(x, y) は 0〜255 の (R, G, B)。"""

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    rows = b"".join(
        b"\0" + bytes(value for x in range(size) for value in color_at(x, y)) for y in range(size)
    )
    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(rows, 9))
        + chunk(b"IEND", b"")
    )


def textured_quad():
    """テクスチャの付いた正方形（#110）。画像の左上が、正方形の左上（-1, 1）に来る。
    ベースカラー：左上が赤、右上が緑、左下が青、右下が白。
    メタリック／ラフネス：左半分はざらざらの非金属、右半分はなめらかな金属。
    法線：横の帯（上から 3/8〜5/8）だけ、上（+Y）に傾ける。"""
    size = 64
    builder = GltfBuilder()
    corners = [[(255, 0, 0), (0, 255, 0)], [(0, 0, 255), (255, 255, 255)]]
    base_color = make_png(size, lambda x, y: corners[y * 2 // size][x * 2 // size])
    surface = make_png(size, lambda x, y: (0, 230, 0) if x < size // 2 else (0, 77, 255))
    normal = make_png(
        size, lambda x, y: (128, 218, 218) if size * 3 // 8 <= y < size * 5 // 8 else (128, 128, 255)
    )
    material = builder.add_material("Textured", [1.0, 1.0, 1.0, 1.0])
    settings = builder.gltf["materials"][material]
    pbr = settings["pbrMetallicRoughness"]
    pbr["baseColorTexture"] = {"index": builder.add_texture("base", base_color)}
    pbr["metallicRoughnessTexture"] = {"index": builder.add_texture("surface", surface)}
    settings["normalTexture"] = {"index": builder.add_texture("normal", normal)}
    mesh = builder.add_mesh(
        "Quad",
        positions=[(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)],
        normals=[(0, 0, 1)] * 4,
        uvs=[(0, 1), (1, 1), (1, 0), (0, 0)],
        indices=[0, 1, 2, 0, 2, 3],
        material=material,
    )
    builder.add_node(mesh)
    return builder


def quad(scale=None):
    """xy 平面の正方形（+Z 向き、反時計回り）。UV は左上が (0, 0)。マテリアル Red。
    scale を渡すと、ノードの拡大率にする（鏡映のタンジェントの確認用）。"""
    builder = GltfBuilder()
    red = builder.add_material("Red", [1.0, 0.0, 0.0, 1.0])
    mesh = builder.add_mesh(
        "Quad",
        positions=[(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)],
        normals=[(0, 0, 1)] * 4,
        uvs=[(0, 1), (1, 1), (1, 0), (0, 0)],
        indices=[0, 1, 2, 0, 2, 3],
        material=red,
    )
    builder.add_node(mesh, scale=scale)
    return builder


def two_materials():
    """マテリアルの違う 2 つの三角形。2 つ目はノードで x に +3 動かす。"""
    builder = GltfBuilder()
    left = builder.add_material("Left", [0.0, 1.0, 0.0, 1.0])
    right = builder.add_material("Right", [0.0, 0.0, 1.0, 0.5])
    triangle = [(0, 0, 0), (1, 0, 0), (0, 1, 0)]
    uvs = [(0, 1), (1, 1), (0, 0)]
    normals = [(0, 0, 1)] * 3
    first = builder.add_mesh("Left", triangle, [0, 1, 2], normals, uvs, left)
    second = builder.add_mesh("Right", triangle, [0, 1, 2], normals, uvs, right)
    builder.add_node(first)
    builder.add_node(second, translation=[3.0, 0.0, 0.0])
    return builder


def no_uv():
    """法線・UV・マテリアルの無い三角形（インデックスも無い）。"""
    builder = GltfBuilder()
    mesh = builder.add_mesh("Bare", positions=[(0, 0, 0), (1, 0, 0), (0, 0, -1)])
    builder.add_node(mesh)
    return builder


def points_only():
    """点だけのメッシュ（三角形が無い）。"""
    builder = GltfBuilder()
    mesh = builder.add_mesh("Points", positions=[(0, 0, 0), (1, 0, 0), (0, 1, 0)], mode=MODE_POINTS)
    builder.add_node(mesh)
    return builder


# 軸ごとに長さの違う四面体（make_obj_fbx_models.py と同じ形）。面は外から見て反時計回り
TETRA_POSITIONS = [(0, 0, 0), (1, 0, 0), (0, 2, 0), (0, 0, 3)]
TETRA_FACES = [(0, 2, 1), (0, 1, 3), (0, 3, 2), (1, 2, 3)]


def tetra_mesh(builder, name, with_normals):
    """四面体のメッシュ。法線を付けるときは、面ごとに頂点を分けて面の向きの法線にする。"""
    positions = [TETRA_POSITIONS[i] for face in TETRA_FACES for i in face]
    normals = None
    if with_normals:
        normals = []
        for face in TETRA_FACES:
            a, b, c = (TETRA_POSITIONS[i] for i in face)
            u = [b[i] - a[i] for i in range(3)]
            v = [c[i] - a[i] for i in range(3)]
            n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
            length = sum(value * value for value in n) ** 0.5
            normals += [tuple(value / length for value in n)] * 3
    return builder.add_mesh(name, positions, list(range(len(positions))), normals=normals)


def nested_nodes():
    """親子のノードの変換。子は x に +1 動かし、親は y 軸で 90 度回して 2 倍にする。
    頂点は 親 × 子 の変換で動く：(x, y, z) → 2 × (z, y, -(x + 1))。"""
    builder = GltfBuilder()
    mesh = tetra_mesh(builder, "Tetra", with_normals=True)
    child = builder.add_node(mesh, translation=[1.0, 0.0, 0.0], root=False)
    half = 0.5 ** 0.5
    builder.add_node(rotation=[0.0, half, 0.0, half], scale=[2.0, 2.0, 2.0], children=[child])
    return builder


def mirrored_node(with_normals):
    """x を反転するノード（scale = (-1, 1, 1)）。鏡に映すと面の向きが逆になるので、読み込みで直す必要がある。"""
    builder = GltfBuilder()
    mesh = tetra_mesh(builder, "Tetra", with_normals=with_normals)
    builder.add_node(mesh, scale=[-1.0, 1.0, 1.0])
    return builder


def scaled_nodes():
    """とても小さい拡大率のノード（行列式 1e-15）と、y を 0 につぶすノード。
    小さいほうは正しく読み込み、つぶれたほうは面が無いので使わない。"""
    builder = GltfBuilder()
    mesh = tetra_mesh(builder, "Tetra", with_normals=False)
    builder.add_node(mesh, scale=[1e-5, 1e-5, 1e-5])
    builder.add_node(mesh, translation=[5.0, 0.0, 0.0], scale=[1.0, 0.0, 1.0])
    return builder


# マテリアルの分け方の確認用（#74）：x = 0 でつないだ 2 枚の正方形（xy 平面、+Z 向き）。
# OBJ・FBX（make_obj_fbx_models.py）でも同じ形・同じマテリアルで書く
LEFT_QUAD = [(-1, -1, 0), (0, -1, 0), (0, 1, 0), (-1, 1, 0)]
RIGHT_QUAD = [(0, -1, 0), (1, -1, 0), (1, 1, 0), (0, 1, 0)]
QUAD_INDICES = [0, 1, 2, 0, 2, 3]
QUAD_UVS = [(0, 1), (1, 1), (1, 0), (0, 0)]
GREEN = [0.0, 1.0, 0.0, 1.0]
BLUE = [0.0, 0.0, 1.0, 1.0]
GRAY = [0.5, 0.5, 0.5, 1.0]


def quad_primitive(builder, positions, material):
    return builder.add_primitive(positions, QUAD_INDICES, [(0, 0, 1)] * 4, QUAD_UVS, material)


def multi_primitive():
    """1 つのメッシュの中に、マテリアルの違う 2 つの部分（primitive）がある（Blender で複数のマテリアルを
    付けて書き出したときの形）。マテリアルの一覧には、どの面も使わない Unused が間にある。"""
    builder = GltfBuilder()
    left = builder.add_material("Left", GREEN)
    builder.add_material("Unused", GRAY)
    right = builder.add_material("Right", BLUE)
    mesh = builder.add_mesh_primitives(
        "TwoQuads",
        [quad_primitive(builder, LEFT_QUAD, left), quad_primitive(builder, RIGHT_QUAD, right)],
    )
    builder.add_node(mesh)
    return builder


def shared_material():
    """3 つのメッシュのうち、左と上の 2 つが同じマテリアル Shared を使う（1 つの区分にまとまる）。
    右は Other。上の正方形は左の正方形をノードで y に +2 動かしたもの。"""
    builder = GltfBuilder()
    shared = builder.add_material("Shared", GREEN)
    other = builder.add_material("Other", BLUE)
    left = builder.add_mesh_primitives("Left", [quad_primitive(builder, LEFT_QUAD, shared)])
    right = builder.add_mesh_primitives("Right", [quad_primitive(builder, RIGHT_QUAD, other)])
    builder.add_node(left)
    builder.add_node(right)
    builder.add_node(left, translation=[0.0, 2.0, 0.0])
    return builder


def color_cuboid():
    """色付きの直方体（make_obj_fbx_models.py の color-cuboid と同じ）。マテリアルごとに 1 つの primitive にする。
    UV は glTF の左上原点に直す（V を 1 - V にする）。"""
    builder = GltfBuilder()
    # OBJ・FBX にはメタリック・ラフネスが無く、アプリの既定の値になる。3 形式で同じ見た目にするため、同じ値を書く
    materials = [
        builder.add_material(name, [*color, 1.0], metallic=0.0, roughness=0.5)
        for name, color in CUBOID_MATERIALS
    ]
    primitives = []
    for material_index, material in enumerate(materials):
        positions, normals, uvs, indices = [], [], [], []
        for face in CUBOID_FACES:
            if face[3] != material_index:
                continue
            base = len(positions)
            positions += cuboid_face_corners(face)
            normals += [face[0]] * 4
            uvs += [(u, 1 - v) for u, v in CUBOID_UVS]
            indices += [base, base + 1, base + 2, base, base + 2, base + 3]
        primitives.append(builder.add_primitive(positions, indices, normals, uvs, material))
    builder.add_node(builder.add_mesh_primitives("ColorCuboid", primitives))
    return builder


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    quad().write_glb(OUTPUT_DIR / "quad.glb")
    quad(scale=[-1.0, 1.0, 1.0]).write_glb(OUTPUT_DIR / "mirrored-quad.glb")
    two_materials().write_glb(OUTPUT_DIR / "two-materials.glb")
    no_uv().write_glb(OUTPUT_DIR / "no-uv.glb")
    points_only().write_glb(OUTPUT_DIR / "points-only.glb")
    nested_nodes().write_glb(OUTPUT_DIR / "nested-nodes.glb")
    mirrored_node(with_normals=True).write_glb(OUTPUT_DIR / "mirrored-node.glb")
    mirrored_node(with_normals=False).write_glb(OUTPUT_DIR / "mirrored-node-no-normals.glb")
    scaled_nodes().write_glb(OUTPUT_DIR / "scaled-nodes.glb")
    multi_primitive().write_glb(OUTPUT_DIR / "multi-primitive.glb")
    shared_material().write_glb(OUTPUT_DIR / "shared-material.glb")
    color_cuboid().write_glb(OUTPUT_DIR / "color-cuboid.glb")
    textured_quad().write_glb(OUTPUT_DIR / "textured-quad.glb")


if __name__ == "__main__":
    main()
