# topic-map: 何を聞かれたら、どこを読むか

解説の前に読む資料の入口。ここは地図であり、正しい内容は各ファイルにある。
ファイルが移動・追加されていたら、`src/` などを実際に確認して読み替える。
ADR の一覧と状態（置換されていないか）は、いつも `docs/adr/README.md` で確かめる。

## モジュール別

| モジュール | 主なファイル | 先に読む資料 |
|---|---|---|
| `src/app`（Qt の UI） | `main.cpp`（起動・部品の組み立て）、`MainWindow`（メニュー・「ファイル > 開く」）、`PortableSettings`（`settings.ini`）、`QtLogBridge`（Qt のログを core へ） | architecture 3 章・6 章・7 章、ADR-002・011・016・029 |
| `src/viewport`（ネイティブ窓） | `ViewportWidget`（HWND の受け渡し、`paintEvent`、マウス→カメラ操作） | architecture 3 章、ADR-017・027 |
| `src/render`（描く中身） | `MeshRenderer`（メッシュ表示）、`TriangleRenderer`（M1 の確認用）、`ShaderLoading` | architecture 3 章・7 章、ADR-019（→030）・025・028・030 |
| `src/rhi`（RHI の抽象） | `Device`、`CommandList`、`Handle`、`ResourcePool`、`Surface`、`FrameRecorder`、`Types`、`InitError` | architecture 4 章、ADR-001・030 |
| `src/rhi/vulkan`（Vulkan 実装） | `Instance`、`GpuSelection`、`Device`・`DeviceResources`、`Surface`・`SwapchainConfig`、`CommandList`、`GraphicsPipeline`、`ShaderModule`、`Buffer`・`Texture`・`Uploader`、`DepthBuffer`・`DepthFormat`、`BindGroup`、`Convert`、`Volk.cpp`・`Vma.cpp` | architecture 4.3、ADR-005・017・023・024 |
| `src/core`（ドメイン） | `Camera`・`OrbitCamera`、`Mesh`・`Primitives`、`Lighting`、`Log`、`StrokeSample`、`Version`、`Bounds` | architecture 5 章・6 章・7 章、ADR-016・025・026・027・028 |
| `src/io`（読み書き） | `IImporter`（窓口）、`AssimpImporter`（glTF / OBJ / FBX） | architecture 7 章、ADR-003（→006）・006・026 |
| `shaders/` | `mesh.vert/frag`、`triangle.vert/frag`、`include/color.glsl` | architecture 4.3「シェーダー」、ADR-012・025・028 |
| `tests/` | `core/`・`io/`（単体）、`rhi/`（Vulkan。`gpu` ラベル）、`render/`（画像比較）、`shaders/` | `docs/development-workflow.md`、ADR-021・031 |
| ビルド | `CMakeLists.txt`、`CMakePresets.json`、`cmake/`、`vcpkg.json` | `docs/development-workflow.md`、CLAUDE.md「開発環境」、ADR-007 |

## 概念別 → ADR

| 概念・疑問 | ADR | 補足 |
|---|---|---|
| なぜ Qt の描画機能（QRhi・Qt Quick・Qt 3D）を使わず自作するのか | 001 | |
| なぜ Qt を動的リンクするのか・使えないモジュール | 002 | LGPL v3 |
| なぜ Windows・Vulkan だけなのか | 004 | |
| オンボード GPU 基準・コンピュートシェーダーを使わない・読み戻ししない | 005 | |
| モデル読み込みのライブラリ選び | 003（→006）、006 | |
| 端末固有の値・CLAUDE.local.md | 007 | |
| レイヤー・PBR のチャンネル構成 | 008、013 | 未実装（M4 以降） |
| ペイントの方式（スクリーン空間投影・深度による遮蔽） | 009 | 未実装。architecture 5.2 |
| Undo の方式（タイル単位） | 010 | 未実装 |
| UI の文字列と翻訳（`tr()`） | 011 | |
| 色空間（リニアで合成・sRGB で保存） | 012 | |
| プロジェクトファイルの形式 | 014 | 未実装 |
| バージョン・リリース | 015、022 | |
| ログ（spdlog を core の窓口に閉じ込める） | 016 | |
| swapchain・フレームの同期・必要なときだけ描く | 017 | |
| 製品名・接頭辞（3DPPA と ppa3d が逆な理由） | 018 | |
| 描く中身を Surface から分ける（FrameRecorder） | 019（→030） | |
| PR のスクリーンショット | 020 | |
| 描画テスト（オフスクリーン・基準画像） | 021 | |
| GPU へのデータ転送・メモリの選び方 | 023 | |
| 深度バッファ・reverse-Z | 024 | |
| 座標系・カメラ行列・UBO | 025 | |
| メッシュの持ち方・UV の原点 | 026 | |
| カメラ操作（オービット・マウスの割り当て） | 027 | |
| ビューポートのライティング | 028 | |
| 「ファイル > 開く」・同期読み込み | 029 | |
| RHI のハンドル・抽象化の粒度 | 030 | |
| CI での描画テスト（lavapipe） | 031 | |

## 追いかけると全体が分かる流れ

行番号は変わるので、関数名から `Grep` で探す。

### 1. 起動から最初の表示まで
1. `src/app/main.cpp`：ログ・設定・Vulkan の instance / device・renderer を作り、`MainWindow` に渡す
2. `src/app/MainWindow`：`ViewportWidget` を作って配置する（`SurfaceFactory` を渡す）
3. `src/viewport/ViewportWidget`：`showEvent` で surface を作る（HWND を `rhi::SurfaceDesc` で渡す）
4. `src/rhi/vulkan/Surface`：最初の `renderFrame` で swapchain を作り、`FrameRecorder::prepare` を呼ぶ

### 2. 1 フレームが描かれるまで
1. Qt が `ViewportWidget::paintEvent` を呼ぶ（表示・露出・リサイズ・`update()`）
2. `ViewportWidget::renderFrame`：大きさとカメラを `rhi::FrameDesc` に詰めて `Surface::renderFrame` を呼ぶ
3. `rhi::vk::Surface::renderFrame`：fence を待つ → 画像を取得（acquire）→ command buffer の記録開始 →
   レイアウト移行・クリア・dynamic rendering 開始 → `FrameRecorder::record` → 終了 → submit → present
4. `render::MeshRenderer::record`：UBO にカメラとライトを書き、パイプライン・BindGroup・頂点バッファを設定して区分ごとに draw
5. `shaders/mesh.vert` / `mesh.frag`：頂点を画面に投影し、Lambert で陰を付ける

### 3. ファイルを開いて表示されるまで
1. `MainWindow::openModel`：`QFileDialog` でファイルを選ぶ（最後のフォルダは `settings.ini`）
2. `MainWindow::loadModel` → `io::AssimpImporter::importModel`：ファイルを `core::Model` に変換する（UI のスレッドで同期的に）
3. `main.cpp` が渡した `ModelUploader` → `render::MeshRenderer::setModel`：GPU に転送して入れ替える（失敗したら前のモデルを残す）
4. `ViewportWidget::setSceneBounds`：モデルの大きさを渡し、次に描くときにフレーミングする（`core::OrbitCamera`）
5. 失敗の表示は app で `tr()` の文字列にする（io はエラーコード `ImportErrorCode` を返すだけ。ADR-011）

### 4. マウスでカメラを動かすまで
1. `ViewportWidget` のマウスイベント → ボタンと修飾キーで操作を決める（ADR-027）
2. `core::OrbitCamera` の回転・パン・ズーム → `update()` で再描画を依頼
3. 次の `paintEvent` で新しいカメラが `FrameDesc.camera` に載る
