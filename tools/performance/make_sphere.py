"""性能の計測に使う球のモデル（OBJ）を作る（#87、ADR-049）。

三角形の数だけが違い、形・UV・画面での大きさが同じモデルを作れるので、ポリゴン数の影響を比べられる。
UV はテクスチャ全体に重なりなく広げる（緯度・経度）。標準ライブラリだけで書く。
大きいのでリポジトリには入れない。出力先は Git 管理外の build/ の下などにする。

    python tools/performance/make_sphere.py 100000 build/performance/sphere-100k.obj
"""

import math
import pathlib
import sys


def make_sphere(triangles):
    """三角形がおよそ triangles 個の球を OBJ の文字列で返す。実際の数も返す"""
    # 経度を緯度の 2 倍に分ける。両極の段は三角形 1 枚ずつなので、全部で 2 × 経度 ×（緯度 - 1）枚
    rings = max(3, round((1 + math.sqrt(1 + triangles)) / 2))
    segments = rings * 2
    lines = ["o Sphere"]
    for ring in range(rings + 1):
        theta = math.pi * ring / rings
        for segment in range(segments + 1):
            phi = 2 * math.pi * segment / segments
            x = math.sin(theta) * math.sin(phi)
            y = math.cos(theta)
            z = math.sin(theta) * math.cos(phi)
            lines.append(f"v {x:.6f} {y:.6f} {z:.6f}")
            lines.append(f"vt {segment / segments:.6f} {1 - ring / rings:.6f}")
            lines.append(f"vn {x:.6f} {y:.6f} {z:.6f}")
    count = 0

    def face(a, b, c):
        nonlocal count
        lines.append(f"f {a}/{a}/{a} {b}/{b}/{b} {c}/{c}/{c}")
        count += 1

    for ring in range(rings):
        for segment in range(segments):
            top = ring * (segments + 1) + segment + 1
            bottom = top + segments + 1
            # 外から見て反時計回り
            if ring != rings - 1:
                face(top, bottom, bottom + 1)
            if ring != 0:
                face(top, bottom + 1, top + 1)
    return "\n".join(lines) + "\n", count


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    text, count = make_sphere(int(sys.argv[1]))
    path = pathlib.Path(sys.argv[2])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {path} ({count} triangles)")


if __name__ == "__main__":
    main()
