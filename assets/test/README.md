# テスト用のデータ

テストで使うモデルと基準画像。どれもこのリポジトリのスクリプトかテストで作ったもので、第三者の素材は含まない。
`.glb`・`.obj`・`.fbx`・`.png` は Git LFS で管理する（`.gitattributes`）。

| フォルダ | 中身 | 作り方 |
|---|---|---|
| `models/` | 読み込みのテストに使う小さなモデル（glTF・OBJ（+ `.mtl`）・FBX） | `tools/test-models/make_gltf_models.py`、`tools/test-models/make_obj_fbx_models.py` |
| `render/` | 描画のテストの基準画像（ADR-021） | テストを環境変数 `PPA3D_UPDATE_REFERENCE_IMAGES=1` を付けて実行する（基準のオンボード GPU で作り、目で確かめてからコミットする） |

モデルを変えるときは、スクリプトを直して作り直し、テストも合わせる。手で編集しない。

3 形式で同じ見た目になることは、色付きの直方体（`models/color-cuboid.*`）で確かめる（#75）。
glTF・OBJ・FBX（Y-up・m と Z-up・cm）を読み込んで描き、どれも `render/mesh-color-cuboid.png` と一致する。
