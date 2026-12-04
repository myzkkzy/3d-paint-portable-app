#pragma once

// タンジェントの計算（#72、ADR-034）
//   法線マップ（ADR-013）を、ベイクしたツールと同じ向きで使えるよう、MikkTSpace の原作のコードで計算する。
//   mikktspace のヘッダはこのファイルの実装（Tangents.cpp）の中だけで使う

namespace ppa3d::core {

struct Mesh;

/// mesh.tangents を MikkTSpace で計算する。UV が無ければ tangents を空にして false を返す。
///   - UV は左上原点（Mesh の約束）のまま受け取り、MikkTSpace には左下原点に直して渡す。
///     bitangent（w × cross(normal, tangent)）がテクスチャの上を指す（glTF・Blender と同じ）
///   - 同じ頂点でも三角形ごとにタンジェントが違えば（UV の鏡映の継ぎ目など）、頂点を分ける。
///     そのため positions・normals・uvs が増え、indices が書き換わることがある（Submesh の範囲は変わらない）
///   - タンジェントが決まらない頂点（UV が 1 点につぶれた三角形だけで使う頂点など）には、法線に直交する向きを入れる
bool computeTangents(Mesh& mesh);

} // namespace ppa3d::core
