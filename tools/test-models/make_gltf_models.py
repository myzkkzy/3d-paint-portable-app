"""読み込みのテストに使う小さな glTF モデル（.glb）を作る（#32）。

標準ライブラリだけで書き、値が分かっているモデルを作る（テストで頂点数・UV・マテリアル・変換を確かめる）。
出力先は assets/test/models/（LFS）。モデルを変えたらこのスクリプトを直して作り直し、テストも合わせる。

    python tools/test-models/make_gltf_models.py
"""

import json
import pathlib
import struct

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
        self.gltf["bufferViews"].append(
            {"buffer": 0, "byteOffset": offset, "byteLength": len(data), "target": target}
        )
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

    def add_material(self, name, color):
        materials = self.gltf.setdefault("materials", [])
        materials.append({"name": name, "pbrMetallicRoughness": {"baseColorFactor": color}})
        return len(materials) - 1

    def add_mesh(self, name, positions, indices=None, normals=None, uvs=None, material=None,
                 mode=MODE_TRIANGLES):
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
        self.gltf["meshes"].append({"name": name, "primitives": [primitive]})
        return len(self.gltf["meshes"]) - 1

    def add_node(self, mesh, translation=None):
        node = {"mesh": mesh}
        if translation is not None:
            node["translation"] = translation
        self.gltf["nodes"].append(node)
        self.gltf["scenes"][0]["nodes"].append(len(self.gltf["nodes"]) - 1)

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


def quad():
    """xy 平面の正方形（+Z 向き、反時計回り）。UV は左上が (0, 0)。マテリアル Red。"""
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
    builder.add_node(mesh)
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


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    quad().write_glb(OUTPUT_DIR / "quad.glb")
    two_materials().write_glb(OUTPUT_DIR / "two-materials.glb")
    no_uv().write_glb(OUTPUT_DIR / "no-uv.glb")
    points_only().write_glb(OUTPUT_DIR / "points-only.glb")


if __name__ == "__main__":
    main()
