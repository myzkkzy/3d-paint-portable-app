# ADR-006: モデル読込を assimp に統一し、ライブラリは vcpkg で完結させる

- 状態：承認
- 日付：2026-11-28
- 置換対象：[ADR-003](003-model-importers.md)

## 背景

ADR-003 では形式ごとに cgltf / tinyobjloader / ufbx を使う方針だったが、ufbx は vcpkg にポートがなく、
`third_party/` へのソース同梱が必要になる。依存ライブラリの管理は vcpkg で完結させたい。

## 決定

- glTF 2.0 / OBJ / FBX の読込は **assimp**（vcpkg ポート `assimp`、6.x）に統一する
- `io::IImporter` の抽象は残し、実装は `AssimpImporter` の1つにする（将来、形式別の実装に差し替え可能）
- assimp の `aiScene` は `io/` の中だけで扱い、`core::Mesh` / `core::Material` に変換して外に出す
- 依存ライブラリ（Qt と Vulkan SDK を除く）は **すべて vcpkg** で取得する。`third_party/` へのソース同梱は原則しない
- vcpkg の triplet は `x64-windows-static-md` とし、assimp を含む依存を静的リンクする（追加 DLL を配布しない）

## 検討した選択肢

| 選択肢 | 評価 |
|---|---|
| cgltf / tinyobjloader / ufbx（ADR-003） | 軽量だが、ufbx が vcpkg で取得できない |
| **assimp** | vcpkg で完結し、3 形式を1つの API で扱える。依存はやや重い |
| Autodesk FBX SDK | 再配布の制約があり不採用（ADR-003 と同じ） |

## 結果

- 良い点：
  - 依存管理が vcpkg だけで済む
  - 読込コードが1つになり、座標系・単位・UV の正規化も1か所で済む
  - 将来ほかの形式（DAE、3DS など）も設定だけで対応できる
- 悪い点：
  - 初回の vcpkg ビルドが長い（assimp と依存ライブラリ：zlib、minizip、pugixml、rapidjson、poly2tri、clipper など）
  - 実行ファイルが数 MB 大きくなる
  - assimp の FBX 読込は FBX 2011 以降（7.x）が前提。古い FBX は読めない場合がある
- 対策：
  - 使わない形式の importer は、必要になれば vcpkg の overlay port / CMake オプションで無効化を検討する
  - `assets/test/` に3形式のテストモデルを置き、読込結果（頂点数、UV の有無、マテリアル数）を単体テストで確認する
  - UV の向き（`aiProcess_FlipUVs` の要否）と座標系は M2 で決め、`io/` の中で統一する
