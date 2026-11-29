# ロードマップ

各マイルストーンは GitHub の Milestone に対応させ、中身は Issue に分割する。
1 Issue は Claude Code に1回で任せられる大きさ（目安：差分数百行以内）にする。

## M0 土台

- [ ] CMake＋Ninja＋`CMakePresets.json`（windows-msvc-debug / release）
- [ ] vcpkg manifest（`vcpkg.json`）で依存を固定
- [ ] Qt の MainWindow（メニュー、ステータスバー、中央に空のビューポート）
- [ ] `settings.ini` を実行ファイルの隣に保存
- [ ] GitHub Actions：ビルド＋テスト＋clang-format チェック
- [ ] `windeployqt` でポータブル zip を作成し、別フォルダにコピーして起動できる

**完了条件**：zip を任意のフォルダに展開して起動できる

## M1 Vulkan 初期化

- **M1a**：instance / physical device 選択 / device / queue の作成。Validation Layer と debug utils。GPU 名をステータスバーに表示
- **M1b**：Win32 surface と swapchain。画面を単色でクリア。リサイズ・最小化で破綻しない
- **M1c**：三角形の描画。glslc によるシェーダービルド、パイプライン、frames-in-flight の同期

**完了条件**：基準のオンボード GPU で三角形が表示され、Validation Layer の警告ゼロ

## M2 メッシュ表示

- [ ] VMA によるバッファ・テクスチャ確保、ステージングアップロード
- [ ] カメラ UBO、descriptor（BindGroup）
- [ ] assimp による glTF 読込 → `core::Mesh` → GPU
- [ ] オービットカメラ、フレーミング
- [ ] 深度バッファ、簡単なライティング
- [ ] **rhi/ への切り出し開始**（Device / Buffer / Texture / Pipeline / CommandList）

## M3 読込形式の拡充

- [ ] OBJ / FBX の読込（assimp。glTF と同じ変換経路）
- [ ] assimp の後処理フラグを確定（三角形化、法線生成、頂点結合など）
- [ ] 座標系・単位・UV の向きの正規化
- [ ] インポーターの単体テスト（`assets/test/` の小さなモデル）

## M4 ペイント（MVP 完成）

- [ ] BVH の構築とレイキャスト
- [ ] UV 空間へのブラシスタンプ（色・サイズ・不透明度・硬さ）
- [ ] ストロークの補間（一定間隔でスタンプ）
- [ ] UV シームの dilation
- [ ] PNG 書き出し

**完了条件**：モデルを読み込み、塗って、PNG で保存できる

## M5 編集機能

- [ ] タイル単位の Undo / Redo
- [ ] レイヤー（追加・削除・不透明度・表示切替・合成）
- [ ] プロジェクトの保存 / 再開

## M6 筆圧

- [ ] `QTabletEvent` → `StrokeSample.pressure / tilt`
- [ ] 筆圧でサイズ・不透明度を変える設定

## その後

- テクスチャブラシ、消しゴム、スポイト
- GPU 選択 UI
- macOS / Linux 対応（Vulkan / MoltenVK、または自作 RHI に Metal バックエンド）
- Vulkan 非対応環境の救済が必要なら D3D11 / OpenGL バックエンド
