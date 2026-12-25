# アーキテクチャ

## 1. 基本方針

- **Qt はウィンドウ・UI・入力イベントの管理だけ**に使う。Qt Quick / Qt 3D / QRhi / QVulkanInstance は使わない
- **描画はスクラッチ**。自作の薄い RHI の上に Vulkan 1.3 バックエンドを書く
- 依存の向きを一方向に保ち、`core/` と `io/` は Qt にも Vulkan にも依存しない

## 2. モジュール構成

```
src/
├─ app/        Qt Widgets：MainWindow、ドック、ツールパネル、設定
├─ viewport/   ネイティブウィンドウを持つ QWidget。HWND の受け渡し、リサイズ・入力の転送
├─ render/     描く中身（今は MeshRenderer・TriangleRenderer。今後 PaintPass など）。rhi/ と core/ だけに依存
├─ rhi/        自作 RHI インターフェース
│  └─ vulkan/  Vulkan バックエンド（vulkan.h / volk / VMA に依存するのはここだけ）
├─ core/       Scene、Mesh、Material、UV の検査、Document / TextureSet / Layer / Channel、Brush、StrokeSample、ColorSpace（sRGB とリニアの変換）、Undo、BVH、ログの窓口（Log）
└─ io/         IImporter（glTF / OBJ / FBX）、画像の入出力、プロジェクトファイル、プリセット
shaders/       GLSL ソース（ビルド時に glslc で SPIR-V へ変換）
tests/         core / io の単体テスト、app のウィジェットのテスト、オフスクリーン描画テスト
```

### 依存してよい方向

```
app ──► viewport ──► render ──► rhi ◄── rhi/vulkan
 │                     │
 └──────────► core ◄───┘
              ▲
              io
```

| モジュール | 依存してよいもの | 依存してはいけないもの |
|---|---|---|
| core | 標準ライブラリ、glm（ログの窓口の実装 `Log.cpp` だけ spdlog、タンジェントの計算 `Tangents.cpp` だけ mikktspace） | Qt、Vulkan、その他すべて |
| io | core、assimp、stb_image(_write)、libpng（16bit の PNG。ADR-068）、kubazip、nlohmann-json（プロジェクトファイル。ADR-057） | Qt、Vulkan |
| rhi | core（数学型のみ） | Qt、Vulkan のヘッダ |
| rhi/vulkan | rhi、volk、VMA、Vulkan ヘッダ | Qt |
| render | rhi、core | Vulkan のヘッダ、Qt |
| viewport | render、rhi、Qt Widgets | Vulkan のヘッダ（HWND は `void*` で渡す） |
| app | すべて | — |

## 3. Qt と Vulkan の接続

- `ViewportWidget : QWidget` に `WA_NativeWindow`、`WA_PaintOnScreen`、`WA_NoSystemBackground` を設定し、`paintEngine()` は `nullptr` を返す
- `winId()` で得た HWND と `HINSTANCE` を `rhi::SurfaceDesc` として rhi に渡し、バックエンド側で `vkCreateWin32SurfaceKHR` を呼ぶ
  - viewport は `ppa3d::rhi`（抽象。`rhi/Surface.h`）だけにリンクし、Vulkan のヘッダを読めない。surface の実体（`rhi::vk::Surface`）は app が渡す生成関数（`viewport::SurfaceFactory`）が作る
  - surface は最初の表示（`showEvent`）で作る。ネイティブウィンドウが作り直されたら（`QEvent::WinIdChange`）作り直し、ウィンドウが破棄される直前（`QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed`）に破棄する
  - 作成時に `vkGetPhysicalDeviceSurfaceSupportKHR` で、選んだ queue family がそのウィンドウに表示できることを確かめる
- swapchain とフレームの同期は `rhi::vk::Surface` が持ち、viewport は `rhi::Surface::renderFrame` を呼ぶだけ（#24、ADR-017）
  - swapchain は最初のフレームで、その時点のウィンドウの大きさで作る。形式は sRGB（`B8G8R8A8_SRGB` → `R8G8B8A8_SRGB`）を優先し、色はリニアで渡す（ADR-012）。表示は FIFO（垂直同期）、枚数は最小枚数 + 1
  - frames-in-flight は 2。フレームごとに command pool / command buffer・画像取得の semaphore・fence を持つ。描画完了の semaphore は表示の完了を fence で追えないため、swapchain の画像ごとに持つ
  - 送信は `vkQueueSubmit2`、レイアウトの移行は `vkCmdPipelineBarrier2`（UNDEFINED → COLOR_ATTACHMENT_OPTIMAL → PRESENT_SRC_KHR）、描画は dynamic rendering
- 描く中身は `rhi::FrameRecorder` に任せる（#27、ADR-019、ADR-030）。Surface はクリアと dynamic rendering の開始・終了の間で、記録中の command buffer を `rhi::vk::CommandList` で包んで `record` を呼ぶ
  - swapchain を作る・作り直すたびに `prepare(形式)`（`rhi::RenderTargetFormats`）を呼び、recorder は形式に合わせてパイプラインを用意する（形式が変わったときだけ作り直す）
  - 中身は render の `render::MeshRenderer`（M1 の確認用に `render::TriangleRenderer`）。rhi の抽象だけで書く。app が device と一緒に作って Surface に渡し、Surface より後・device より先に破棄する
- 描くのは必要なときだけ：Qt の `paintEvent`（表示・露出・リサイズ・`update()`）で 1 フレーム描く。常時の再描画ループ（`QTimer`）は使わない
  - 大きさが 0（最小化中など）のフレームは描かない
- swapchain の作り直し（#25）
  - 次のフレームの前に作り直す条件：`FrameDesc` の大きさが前回の作成時と違う（リサイズ）、`VK_ERROR_OUT_OF_DATE_KHR`、`VK_SUBOPTIMAL_KHR`
  - 作り直しは `vkDeviceWaitIdle` のあと、古い swapchain を `oldSwapchain` に渡して作り、古いほうを破棄する。画像の view と描画完了の semaphore も作り直す
  - 取得（acquire）や表示（present）で OUT_OF_DATE を受けたら、その場で作り直して 1 回だけ描き直す（必要なときだけ描くので、描けなかったフレームを放っておけない）
  - 最小化中は surface の大きさが 0 になるので swapchain を破棄したまま描かない。元に戻ったときの `paintEvent` で作り直す
- 画像を取得した後に記録や送信で失敗したら、取得の semaphore を待つだけの空の送信で semaphore を消費して fence を signal させ、swapchain を作り直して画像を手放す。その送信もできない（device lost など）なら描画を止める
- カメラの操作（#33、ADR-027）：viewport がマウスの入力を `core::OrbitCamera` の操作に直し、描くたびにカメラを `rhi::FrameDesc.camera` に載せる。Surface は `FrameContext.camera` として recorder に渡す
  - 中ボタン（Alt＋左ボタン）でオービット、Shift＋中ボタン・右ボタンでパン、ホイールでズーム、View ＞ Frame All（F）でフレーミング。Shift＋右ボタンで環境光を回す（ADR-073）。左ボタンはペイントに空けておく
  - 近い面は距離 × 1e-3（reverse-Z で遠い面は無い。ADR-024）
- 入力（マウス・タブレット）は viewport で `StrokeSample` に変換して core（`StrokeInterpolator`）に渡し、できたスタンプを render に渡す

## 4. 自作 RHI

### 4.1 方針

- 最初から抽象化を作り込まない。**まず Vulkan で直接書き、繰り返し出てくる処理を rhi/ に切り出す**
- 抽象化の粒度は Vulkan / WebGPU に近づける（将来 D3D11 / OpenGL バックエンドを足せる形）
- リソースはハンドル（世代付きインデックス）で扱い、生ポインタを render に漏らさない

### 4.2 主要な型

render は `rhi/` の抽象クラスとハンドルだけを使う（ADR-030）。Vulkan の実装は `rhi/vulkan/` にある。

| 型 | 役割 |
|---|---|
| `rhi::Device` | リソースを作る・壊す窓口（バッファ・テクスチャ・シェーダー・BindGroup・パイプライン）。`waitIdle`。Vulkan では `rhi::vk::Device`（物理デバイスの選択・論理デバイス・queue・VMA も持つ） |
| `rhi::Handle`（`BufferHandle` など） | リソースを指す世代付きの番号。既定値は「無い」。バックエンドは `rhi::ResourcePool` で持ち、壊した後の古いハンドルでは見つからない |
| `rhi::CommandList` | 描画の命令の記録（パイプライン・BindGroup・頂点とインデックスのバッファ・push constant・draw）。画面への描画の開始・終了（dynamic rendering）と同期は Surface・オフスクリーンが受け持つ。テクスチャへの描画（`beginRendering`・`endRendering`）とミップマップの作り直し（`generateMipmaps`）は、画面への描画の前（`FrameRecorder::recordOffscreen`）に記録する（ADR-043） |
| `rhi::Surface` | 表示先。swapchain、リサイズ時の再作成、frames-in-flight（`rhi::kFramesInFlight` = 2）の同期 |
| Buffer / Texture / Sampler | GPU リソース（VMA で確保）。テクスチャは作った直後は透明な黒で、描画の外ではすべての段（ミップマップ）がシェーダーから読める layout にある（ADR-043） |
| Shader / Pipeline | SPIR-V と、dynamic rendering 用の描画パイプライン |
| BindGroup / BindGroupLayout | descriptor set / descriptor set layout 相当。Vulkan では BindGroup ごとに小さな descriptor pool を持つ |

### 4.3 Vulkan バックエンドの方針

| 項目 | 方針 |
|---|---|
| API バージョン | `VK_API_VERSION_1_3`（SDK は 1.4 だが 1.3 の機能だけを使う） |
| 必須機能 | dynamic rendering、synchronization2、`shaderClipDistance`（投影スタンプの範囲を絞る。ADR-050）。`samplerAnisotropy` は使えるときだけ使う（ADR-052） |
| 関数の読み込み | volk（`VK_NO_PROTOTYPES`、`vulkan-1.lib` はリンクしない）。ヘッダだけを使い、実装（`VOLK_IMPLEMENTATION`）は `rhi/vulkan/Volk.cpp` でビルドする。`VK_USE_PLATFORM_WIN32_KHR` は `rhi/vulkan` の中だけで定義し、`windows.h` を外に出さない |
| メモリ | VMA。オンボード GPU では DEVICE_LOCAL かつ HOST_VISIBLE なメモリを優先。allocator は `rhi::vk::Device` が持つ（`Device::allocator()`。device の直後に作り、device の前に破棄する）。Vulkan の関数は `vmaImportVulkanFunctionsFromVolk` で volk のものを渡し、実装（`VMA_IMPLEMENTATION`）は `rhi/vulkan/Vma.cpp` でビルドする。VMA は `rhi/vulkan/Vma.h` から読み込む（ADR-021）。`VK_EXT_memory_budget` があれば有効にし、`rhi::Device::memoryStatus()` で DEVICE_LOCAL のヒープの使用量・budget・確保に失敗した回数を返す。app はステータスバーに出し、budget の 90% を超えたら取り消しの履歴を捨てて空ける（ADR-066） |
| 深度 | reverse-Z（0 でクリアし、`GREATER` で比べる。投影行列も近い面が 1）。形式は `D32_SFLOAT` → `X8_D24_UNORM_PACK32` → `D16_UNORM` の順で、深度の描画先にでき、シェーダーから読めるもの（`Device::depthFormat()`）。深度バッファは描画先と同じ大きさで描画先を持つ側が持ち（画面は `Surface`）、frames-in-flight で 1 枚を使い回す（ADR-024） |
| データの転送 | `rhi::Device::uploadBuffer`・`uploadTexture`（中身は `rhi/vulkan` の `Buffer`・`Texture` に `Uploader` で送る。`Uploader` は Device が持つ）。Buffer は CPU から直接書けるメモリ（DEVICE_LOCAL かつ HOST_VISIBLE）に確保できればステージングを省き、できなければステージングから写す。Texture はいつもステージングを通す。送るたびに fence で完了を待つ（読み込み時だけ。毎フレームの描画では使わない）。メモリの種類は `BufferMemory` で選ぶ（`Device`・`DeviceOnly`・毎フレーム CPU から書く `HostVisible`）（ADR-023、ADR-025） |
| 座標系とカメラ | 右手系・y が上で、カメラは −Z を向く（glTF と同じ）。面の表は反時計回りで、背面カリングを使う。投影は reverse-Z・遠い面なしで、Vulkan の画面の y の向きは投影行列で反転して吸収する（`core::Camera`）（ADR-025） |
| フレームごとの値 | `FrameRecorder::record` は `CommandList` と `FrameContext`（大きさ・frames-in-flight の番号・カメラ）を受け取る。カメラの行列・位置と環境光の回転（`FrameContext::environmentRotation`）は frames-in-flight ごとの UBO（set 0・binding 0）と BindGroup で渡し、記録の中で書く（ADR-025、ADR-072、ADR-073）。前計算した環境光のテクスチャは set 2 で結び付ける。区分（Submesh）ごとに、マテリアルのチャンネルごとの合成のテクスチャの BindGroup（set 1）を結び付ける（ADR-043、ADR-071）。1 チャンネルだけの表示（`FrameContext::displayChannel`）も UBO で渡す |
| ビューポートのライティング | glTF と同じメタリック／ラフネスの PBR（GGX・Smith・Schlick。`shaders/include/pbr.glsl`。F-26、ADR-072）を、同梱の HDRI（実行ファイルの隣の `environments/`。`io::readEnvironmentImage` で読む）の IBL で照らす（ADR-073）。`render::EnvironmentLighting` が最初のフレームで、鏡面反射（正距円筒・6 段の mip）・拡散反射・BRDF の表をフラグメントシェーダーで前計算する。環境はワールドに固定し、Shift＋右ドラッグで縦の軸のまわりに回す。トーンマップは Khronos PBR Neutral。法線チャンネルに高さから作った法線を重ねた向きに、面を傾ける（ADR-074、ADR-075） |
| シェーダー | GLSL → glslc → SPIR-V（ビルド時。`cmake/Ppa3dShaders.cmake` の `ppa3d_add_shaders`）。glslc は Vulkan SDK（環境変数 `VULKAN_SDK`）のものを `find_program` で探す（`find_package(Vulkan)` は使わない。glslc しか使わなくても `vulkan-1.lib` を必須にするため）。`--target-env=vulkan1.3`、Debug は `-g`、それ以外は `-O`、CI は `-Werror`。`#include` の依存は glslc の depfile で追跡する。`.spv` は実行ファイルの隣の `shaders/` に置き、配布物にも同じ配置で入れる（コミットしない）。共通のコードは `shaders/include/` に置く |
| パイプライン | dynamic rendering 用（`VkPipelineRenderingCreateInfo` で描画先の形式を渡す。RenderPass は使わない）。viewport と scissor は動的に設定し、リサイズでは作り直さない（`rhi/vulkan/GraphicsPipeline`）。シェーダーは起動時に `shaders/*.spv` から読み、無ければ起動をやめて「展開し直す」旨を表示する（`rhi::InitErrorCode::ShaderLoadFailed`） |
| デバッグ | Debug ビルドで Validation Layer と debug utils（オブジェクト名・ラベル）を有効化 |
| 補助ライブラリ | vk-bootstrap などは使わず、初期化はすべて自作 |
| GPU の選択 | 必須：Vulkan 1.3、dynamic rendering、synchronization2、`shaderClipDistance`、`VK_KHR_swapchain`、描画と表示を同じ queue family でできること。優先：外部 GPU → オンボード GPU → 仮想 GPU → その他（CPU など）。Dozen（D3D12 上の Vulkan）は最後。起動オプション `--gpu <番号>` で指定できる（使えなければ Warning を出して自動選択） |
| queue | 描画と表示を兼ねる queue を 1 つだけ使う |

## 5. ペイントの仕組み

### 5.1 データ構造（ADR-008、ADR-012、ADR-013、ADR-039、ADR-069）

```
Document（解像度）
└─ TextureSet（マテリアルごと。チャンネルごとの既定値）
   └─ Layer（スタック。ID はドキュメントの中で一意）
      ├─ 不透明度、ブレンドモード、表示、ロック
      └─ Channel ごとのテクスチャ（使うチャンネルだけ確保。有効／無効）。どれも不透明度を持つ（ADR-069）
           ベースカラー  RGBA8 sRGB（A＝不透明度）
           ラフネス      RG8（R＝値、G＝不透明度）
           メタリック    RG8（同上）
           高さ          RG16（同上）
           法線          RGBA8（タンジェント空間。A＝不透明度）
```

- `core/Document.h`・`core/Channel.h` が持つのは構造と設定だけで、塗った画素は GPU のテクスチャだけにある（ADR-039）。render はレイヤーの ID とチャンネルでテクスチャを引く。書き出し・保存では非同期に読み戻す
- 表示の合成は、テクスチャセットの既定値（ベースカラーはマテリアルの基本色）から始め、レイヤーを下から重ねる。新規作成の最初のレイヤーは空
- GPU のテクスチャは `render/PaintTextures` が持つ（ADR-043）。レイヤーのテクスチャはレイヤーの ID とチャンネルで引き、マテリアルごと・チャンネルごとの合成のテクスチャ（形式はレイヤーと同じ、ミップマップ付き）を、変わったチャンネルだけ画面への描画の前に作り直す。ベースカラー以外の合成は、どれかのレイヤーがそのチャンネルを確保するまでベースの値の 1×1 にしておく（ADR-071）。ドキュメントの無いマテリアルは 1×1 を基本色・既定の値で塗りつぶし、メッシュはいつも合成のテクスチャを読む（異方性フィルタと、1 段細かいミップマップ。ADR-052）。重ね方は法線以外のどのチャンネルにも効く
- 合成とシェーディングはリニアで行い、表示・書き出しで sRGB に変換する
- 法線は Reoriented Normal Mapping（`shaders/include/normal_blend.glsl`）で重ね、高さから作った法線を最後に同じ式で重ねる（ADR-075）。不透明度は平らな法線との補間で、レイヤーのブレンドモードは効かない。2 枚目からの法線のレイヤーは `composite_normal.frag` が直前までの合成結果を写して読む。アプリの中の法線はいつも OpenGL の約束（Y+）で、DirectX の向きは書き出すとき（#114）だけで扱う。8bit の 128 をちょうど 0 とする（`core::packNormal`）
- 高さから作る法線（F-24、ADR-074）は、表示のシェーダー（`mesh.frag`）が高さの合成を上下左右に 1 テクセルずらして読み、その場で計算する（式は `shaders/include/height_normal.glsl`。書き出しでも同じ式を使う）。新しいテクスチャは作らない。タンジェントは頂点の 4 本目のバッファで送る。強さはテクスチャセットごとの `core::TextureSet::heightStrength`（既定 1.0、0〜10。高さは平らを 0 とした -1〜1 で表し、その差 1.0 を UV の幅の強さ × 1% の深さとみなす。ブラシの Height の値も -100%〜100% で見せる）で、Layers パネルで変え、`core::SetHeightStrengthCommand` で取り消せる。プロジェクトファイルにも保存する
- 編集操作はすべてコマンドとして Undo 履歴に入れ、テクスチャの変更はタイル単位の差分で持つ（ADR-010）。`core/Command.h` の `CommandHistory` が履歴を持つ。ストロークは塗り終わってから `StrokeCommand` を反映済みとして入れ（`push`）、画素の変化は render が実装する `PixelChange` に任せる（ADR-040）。render はストロークで変わりうるタイル（`core::strokeTiles`）の前後を GPU の命令で CPU 側のメモリのバッファに写し（`render::UndoTiles`）、取り消し・やり直しは次のフレームでバッファからレイヤーに写す。履歴は 1 GiB を超えたら古いものから捨てる（ADR-053）
- レイヤーの追加・削除・不透明度・表示切替・名前の変更・ロック・並べ替え（ADR-063）は `core/LayerCommands.h` のコマンドにする。ロックしたレイヤーの画素は変えない（塗れない）。消したレイヤーは設定ごとコマンドが持ち、取り消すと同じ ID で戻す。GPU のテクスチャは消しても `PaintTextures` に残し、消したまま履歴から捨てられたら `core::LayerReleaser` で手放すよう頼む（GPU が使い終わってから壊す。ADR-054）
- レイヤーの複製・下との結合（ADR-064）も `core/LayerCommands.h` のコマンドで、新しい ID のレイヤーを作り、元のレイヤーのテクスチャは残して取り消しに使う。新しいレイヤーの画素は `core::LayerPixelWriter` で render に頼み、`PaintTextures` が次のフレームで、Undo のタイルの写しと頼まれた順に記録する（複製はテクスチャの写し、結合は `layer_merge.frag` で W3C の source-over の式）。結合は、どちらかのレイヤーが持つチャンネルごとに行う。パイプラインは書き込む形式ごとで、RG の形式は値に同じ重ね方を使う。法線は法線用の式で重ねる（ADR-069、ADR-075）
- GPU を選ぶときに、レイヤーの形式（RG8・RG16・RGBA8・RGBA8 sRGB）に描き込み・混ぜ方・サンプリング・コピーができるかを確かめ、できない GPU は使わない（ADR-069）
- レイヤーの一覧・選択・表示切替・不透明度は右のドックの `app::LayerPanel` で操作する。塗る対象の選択は履歴に入れず、不透明度のスライダーはドラッグの間は値を直接変え、離したときに 1 回のコマンドにする。サムネイルは `render::LayerThumbnails` が塗ったレイヤーを GPU で 64 × 64 に縮めて描き、その小さなテクスチャだけを非同期に読み戻す。app はタイマーで受け取る（ADR-055）
- レイヤーのブレンドモード（通常・乗算・スクリーン・オーバーレイ・加算）はリニアで計算する。乗算・スクリーン・加算はモードごとのパイプラインの混ぜ方（`rhi::BlendState`）で重ね、オーバーレイだけは直前までの合成結果を写したテクスチャをシェーダーで読む。モードは `SetLayerBlendModeCommand` で変える（ADR-056）
- 新規作成（ADR-038）：モデルを開くと、`core::planNewDocument` が作る中身（`NewDocumentPlan`）を決める。テクスチャセットは三角形を持つマテリアルごとに 1 つ、解像度はすべて同じで既定は 2K（`settings.ini` の `document/defaultTextureResolution`。256〜8K。GPU が作れる大きさに下げる。ADR-043）。ベースカラーの既定値はマテリアルの基本色にする（ADR-039）。塗れないモデル（UV が無いなど）ではドキュメントを作らない
- モデルに付いているテクスチャ（ADR-076）：`io::AssimpImporter` が画像のファイルの中身（PNG・JPEG）を `core::Model` に入れ、`Document::create` が、空の「Layer 1」の下に「Imported」レイヤーを作る。`app::ProjectLoader` が 1 枚ずつ、別のスレッドで `io::readModelTexture`（係数を掛け、`core::resampleImage` で解像度に合わせる）を呼び、GPU に送る。glTF はベースカラー・メタリック／ラフネス・法線、OBJ・FBX はベースカラーだけを読む。glTF のメタリック・ラフネスの係数は、テクスチャが無くても既定値（`baseValues`）にする

### 5.2 ストロークの処理（ADR-009、ADR-044、ADR-045、ADR-047、ADR-050、ADR-070、ADR-071）

1. **カーソル・対象判定（CPU）**：マウス位置からレイを飛ばし（`core::viewportRay`）、BVH（`core::MeshBvh`。ADR-041）で当たった面を求める。カーソル表示・スポイト・塗りつぶしの対象判定に使う。GPU からの読み戻しはしない
   - ブラシカーソル（ADR-042）：円の中心がモデルに当たるときだけ、画面上のブラシの円（`core::BrushCursor`）を `rhi::FrameDesc` に載せ、`mesh.frag` がモデルの表面にだけ輪を重ねる。ブラシの大きさは画面上の半径（論理ピクセル。`core::Brush`）
   - ストローク（ADR-044、ADR-045）：左ボタンのドラッグを、`core::StrokeInterpolator` がブラシの半径の 1/4 ごとのスタンプ（`core::BrushStamp`）に補間し、次のフレームの `rhi::FrameDesc::stroke`（`core::StrokeFrame`）に載せる。ストロークの間はカメラを動かさない。app は始める直前に、塗るレイヤーにブラシで選んだチャンネルを確保する（ADR-070）
   - ブラシの設定（ADR-046）：右のドックの `app::BrushPanel` が `core::Brush` を持ち、変わるたびに `ViewportWidget::setBrush` に渡す。次のストロークから使う。塗るチャンネルはいくつでも同時に選べ、ラフネスなどは塗る値を、法線は傾く向きと傾きを持つ（`core::PaintChannels`。ADR-070、ADR-075）。パネルは `app::PanelScrollArea` に入れ、低いウィンドウではスクロールする
2. **深度パス（GPU）**：ストローク開始時に 1 回だけ、カメラから見た深度を描画先と同じ大きさのテクスチャに描く（`render/StrokePainter`。`depth.vert`）
3. **投影スタンプ（GPU）**：スタンプを 32 個ずつまとめ（ADR-050）、テクスチャセットごとに、そのマテリアルの区分を UV 空間にラスタライズし、フラグメントシェーダー（`paint.frag`）で各テクセルを画面に投影する。
   画面上のブラシの円に入っていて（硬さで縁をぼかす）、カメラの側を向いていて、深度と距離の比で比べて隠れていなければ、ストロークのマスク（R8）に濃さを書く。
   まとめたスタンプを囲む画面上の四角（`core::stampBounds`）の外は、頂点シェーダー（`paint.vert`）の `gl_ClipDistance` で切り落とす。スタンプは frames-in-flight ごとの UBO で渡す。
   マスクは成分の大きいほうを残すので、不透明度はストローク単位（何度なぞっても超えない）。塗っている間はマスク × 不透明度で色を重ねて表示し、塗り終わったら同じ式でレイヤーに書き込む（ADR-044）。塗るのは、ドキュメントの塗る対象のテクスチャセット（`Document::activeTextureSet`。Layers パネルで選ぶ）の塗る対象のレイヤーだけ（ADR-065）。マスクは選んだチャンネルで共通で、塗り終わったらチャンネルごとに、形式ごとのパイプラインと書き込み用のテクスチャ（形式ごとに 1 枚を使い回す）で書き込む。塗っている間は、塗っているチャンネルの合成だけを作り直し、どれにもマスクを重ねて表示する（ADR-071）
4. **継ぎ目対策（GPU）**：UV アイランドの外側を、一番近い内側の色で 16 テクセルまで埋める（dilation。ADR-047）。一番近いテクセルの表（`render/SeamPadding`）をドキュメントを作ったときに 1 回だけ描き、合成（`composite.frag`）が読む位置をずらす。レイヤーには書き込まない
5. **表示**：レイヤーを合成したテクスチャを、PBR シェーダーでサンプリングして描く。「表示 > チャンネル」で 1 チャンネルだけを選ぶと、陰を付けずにそのチャンネルの値をそのまま画面の値にする（ラフネス 0.5 は 128 の灰色、法線は高さも重ねた最終的な法線マップの色。F-27、ADR-071、ADR-075）

コンピュートシェーダーは使わず、ラスタライズとフラグメントシェーダーだけで実装する（オンボード GPU 対策）。

計測（ADR-049）：`--measure-strokes` を付けて起動すると、ストロークごとに遅延とフレームの時間をログに出す。
viewport が `FrameDesc::timingId` に番号を付けて描き、`rhi::Surface::takeFrameTimings` で GPU の結果を受け取り（待たない）、core の `StrokeTiming` が集計する。

### 5.3 テクスチャの書き出し（ADR-048）

「ファイル > 書き出し」は、テクスチャセットごとに合成のテクスチャ（sRGB、継ぎ目対策込み）を RGBA 8bit の PNG で書く。`app/TextureExporter` が 1 枚ずつ進める。

1. `PaintTextures::pollComposite` が `rhi::Device::beginReadback` で読み戻しを始め、終わったかをタイマーで調べる（GPU を待たない）
2. 読めた画像（`core::ImageRgba8`）を、別のスレッドで `io::writePng` に渡す。一時ファイルに書いてから置き換える

名前は保存ダイアログで 1 つ選び、マテリアルが複数なら「名前_マテリアル名.png」にする（`app/ExportNames`）。最後に書き出したフォルダは `settings.ini` の `paths/lastExportFolder`。書き出しの間は進み具合のダイアログで操作を止める（取り消せる）。

### 5.4 プロジェクトファイル（ADR-014、ADR-057、ADR-058）

拡張子 `.3dppa` の zip（すべて無圧縮で格納）。`project.json`（形式バージョン・モデルの相対パスと絶対パス・テクスチャセットとレイヤーの設定）、`layers/<ID>/<チャンネル>.png`（確保済みのチャンネルの画素をテクスチャの形式のまま。RG の形式は値と不透明度をグレーとアルファで入れ、RG16 は 16bit の PNG にする。ADR-069）、`thumbnail.png` を入れる。
zip は kubazip、JSON は nlohmann-json で、どちらも `io/` の中だけで使う。画素は書き出し（5.3）と同じく待たずに読み戻し、一時ファイルに書いてから置き換える。

「ファイル > 保存 / 名前を付けて保存」（#96）は `app/ProjectSaver` が進める。

1. `io::makeProjectJson` で `project.json` を作り（UI のスレッド）、別のスレッドで `io::ProjectWriter` が一時ファイル（`<名前>.3dppa.tmp`）を開いて書く
2. 確保済みのチャンネルごとに、`PaintTextures::pollLayer` で読み戻す（塗り終わったストロークを写し終えるまで待つ）。読めた画像（`core::TextureImage`）を別のスレッドで PNG にして zip に足す。一度に持つ画像は 1 枚だけ
3. `ProjectWriter::commit` で閉じて置き換える。途中で失敗・取り消しをしたら一時ファイルを消し、元のファイルは残す

保存の間は進み具合のダイアログで操作を止める（取り消せる）。最後に保存したフォルダは `settings.ini` の `paths/lastProjectFolder`。
PNG にする時間は stb_image_write で、塗ったレイヤー 1 枚が 4K で約 0.9 秒、2K で約 0.25 秒（Release 相当の最適化、#96 で測定）。4K のレイヤーが多いと保存に数十秒かかるので、自動保存（#99）の前に見直す（ADR-057 の対策）。

「ファイル > 開く」で `.3dppa` を選ぶと、プロジェクトを開く（#97、ADR-058）。前の作業は、開けると分かるまで捨てない。

1. `io::ProjectReader::open` で `project.json` を読み（`io::parseProjectJson`。ADR-057 の読み込みの決まり）、確保済みのチャンネルの PNG がすべてあり、見出しの大きさが合うかまで確かめる
2. モデルを探す（`io::locateModel`：相対パス → 絶対パス）。無ければ場所を尋ねる。読み込んだモデルが塗れない・マテリアルが合わない・解像度が GPU の上限を超えるなら開かない。頂点数か UV の範囲が保存したときと違えば、開くかを尋ねる
3. モデルを表示して前のドキュメントを捨て、`core::Document::restore` で保存した構造のドキュメントを作る
4. `app::ProjectLoader` が、画像を 1 枚ずつ別のスレッドで画素に戻し（`ProjectReader::readImage`。stb_image）、UI のスレッドで `PaintTextures::uploadLayer` で GPU に送る（完了を待つ）。終わったら合成とサムネイルを作り直す

4 で失敗・取り消しをしたら、モデルだけを開いたときと同じ新しいドキュメントにする。PNG を読む stb_image の実装は `io/StbImage.c` に 1 つだけ置き、PNG だけ・大きさ 8192 までに絞る（テストも同じものを使う）。

未保存の変更（#98、ADR-059）は、保存したときから Undo の履歴の位置が動いたか（`CommandHistory::isClean`。塗っている最中も含む）で判定し、タイトルバーに印（`*`）を付ける。
「開く」はファイルを選ぶ前に、終了はウィンドウを閉じるときに「保存 / 保存しない / キャンセル」を尋ねる。「保存」なら保存を始め、保存できたときだけ開く・閉じるを続ける（`MainWindow::confirmUnsavedChanges`）。保存・読み込み・書き出しの途中は閉じない。

自動保存（#99、ADR-060）は、exe の隣の `autosave/` に起動ごとのセッションで `session-<ID>.3dppa`（プロジェクトと同じ形式）・`.json`（元のプロジェクトのパス）・`.lock`（`QLockFile`）を置く（`app::AutosaveStore`）。間隔（`settings.ini` の `autosave/intervalMinutes`。既定 5 分、0 で無効）が来て、未保存で前の自動保存から履歴が動いていれば（`CommandHistory::revision`）、`ProjectSaver` で進み具合のダイアログを出さずに書く（操作は止めない。レイヤーの画素はそれぞれ読んだ時点のもの）。手で保存する・書き出す・モデルを替える前は途中の自動保存をやめる。普通に終了したら消す。
起動した直後に、ロックを持つプロセスがいない `.3dppa` があれば異常終了した作業として「復元 / 消す / 後で決める」を尋ね、復元はプロジェクトを開く処理で行う（未保存にし、保存先は元のプロジェクト）。

## 6. ログ（ADR-016）

- すべてのモジュールは `core/Log.h` の窓口（`core::log::info("vulkan", "...{}", x)` など）からログを出す。実装は spdlog だが、`core/Log.cpp` の外には見せない
- 出力先は app が `core::LogSession` で決める：デバッガ出力、exe の隣の `logs/3DPPA.log`（5MB×3 世代）、コールバック
- Qt のログ（`qDebug`〜`qFatal`）は `app/QtLogBridge` が `qInstallMessageHandler` で同じ窓口に流す
- Release は Info 以上、Debug は Debug 以上。Warning 以上はすぐにファイルへ書き出す
- Vulkan の debug utils のメッセージ（Validation Layer・ローダー）は分類 `vulkan` で出す。重大度は ERROR→Error、WARNING→Warning、INFO / VERBOSE→Trace（ローダーの INFO は 1 回の起動で 100 行を超えるため、既定では出さない）
  - Validation Layer が入っていない環境では、Warning を出して Validation なしで起動を続ける

## 7. 入力データ

```cpp
struct StrokeSample {
    glm::vec2 pos;          // ビューポート座標
    float pressure = 1.0f;  // マウスは 1.0 固定。筆圧対応時に QTabletEvent から設定
    glm::vec2 tilt{0.0f};
    double timestamp = 0.0;
};
```

### モデル（ADR-026）

`io::IImporter::importModel` がファイルを `core::Model` にして返す（失敗は `ImportErrorCode`）。
glTF・OBJ・FBX を assimp の同じ後処理（ADR-032）に通し、同じ変換で `core::Model` にする。
ノードの変換は io で階層をたどって頂点に反映し（鏡映なら頂点の順を逆にする）、単位は m にそろえる（ADR-033）。
三角形は使うマテリアルの順にまとめ、マテリアルごとに 1 つの区分（`Submesh`）にする。どの三角形も使わないマテリアルは残さない（ADR-026）。
マテリアルの並びは assimp の順（glTF・OBJ はファイルに書いた順、FBX は面が最初に使った順）。
glTF の primitive・OBJ の `usemtl`・FBX の面ごとのマテリアルのどれでも同じ形になる。
ただし OBJ で最初の `usemtl` より前にある面は、assimp がその後の最初の `usemtl` のマテリアルにまとめる（assimp の動き。テストで固定している）。
最後に `core::computeTangents` で、タンジェントを MikkTSpace で計算する（ファイルのタンジェントは使わない。ADR-034）。
app は表示した後に `core::checkUvs` で UV を調べ、UV が無い・面積が 0・重なっている三角形があれば警告する（F-21、ADR-035）。
重なりは、同じマテリアル（テクスチャセット）の三角形どうしだけで数える（ADR-036）。

```cpp
struct Mesh {                       // モデル全体を 1 つにまとめる（ノードの変換は反映済み。単位は m）
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;  // 無ければ読み込むときに作る（80 度を超える角は残す）
    std::vector<glm::vec2> uvs;      // チャンネル 0。左上が原点。無ければ空
    std::vector<glm::vec4> tangents; // MikkTSpace。w は ±1、bitangent = w × cross(n, t) がテクスチャの上。UV が無ければ空
    std::vector<std::uint32_t> indices;  // 三角形のリスト（表は反時計回り）
    std::vector<Submesh> submeshes;  // マテリアルごとのインデックスの範囲
};
struct Model { Mesh mesh; std::vector<Material> materials; };
```

描画（`render::MeshRenderer`）は位置・法線・UV・タンジェントを別々の頂点バッファで送り、区分ごとに描く（タンジェントは法線チャンネルと高さから作る法線で使う。ADR-074、ADR-075）。読み込む前の表示とテストには、組み込みの立方体 `core::makeCubeModel()` を使う（ADR-028）。PBR のテストには球 `core::makeSphereModel()` を使う（ADR-072）。

「ファイル > 開く」（ADR-029）：`MainWindow` が `QFileDialog` でファイルを選び（拡張子が `.3dppa` ならプロジェクトを開く。5.4、ADR-058）、`io::AssimpImporter` で読み込んで、main.cpp が渡す関数（`ModelUploader`）で `MeshRenderer::setModel` に渡す（GPU の完了を待って入れ替える。失敗したら前のモデルを残す）。読み込みは UI のスレッドで同期的に行い、読み込み後にフレーミングする。最後に開いたフォルダは `settings.ini` の `paths/lastOpenFolder`。読み込んだら、そのモデルで新しいドキュメントを作る（5.1、ADR-038）。
最近使ったファイル（#100、ADR-061）は `settings.ini` の `[recentFiles]` に配列で持ち（新しい順に 10 件。`app::RecentFiles`）、モデル・プロジェクトを開けたときとプロジェクトを保存できたときに足す。「File > Open Recent」はファイルメニューを開くたびに、無いファイルを外して作り直す。
ウィンドウにモデル・プロジェクトのファイルを 1 つだけドロップすると、ドロップを終えてから開く（ドラッグ元を待たせない）。最近使ったファイルとドロップは、未保存の変更を確かめてから（ADR-059）拡張子で開き方を決める（`MainWindow::requestOpen`）。
コマンドライン引数のファイル（#101、ADR-062。exe のアイコンへのドロップも同じ）は、`app::parseStartupOptions` が起動したときのフォルダからの絶対パスにし、画面を出した直後に自動保存の復元を尋ねた後で、最初の 1 つを `requestOpen` で開く（復元を選んだら開かない）。

## 8. 依存ライブラリ

| ライブラリ | 用途 | ライセンス | 取得元 |
|---|---|---|---|
| Qt 6.12.1 (Core / Gui / Widgets) | UI | LGPL v3（動的リンク） | Qt 公式インストーラ |
| Vulkan SDK 1.4.357.0 | ヘッダ、glslc、Validation Layer | Apache 2.0 など | LunarG のインストーラ |
| volk | Vulkan 関数の読み込み | MIT | vcpkg |
| VulkanMemoryAllocator | GPU メモリ管理 | MIT | vcpkg |
| glm | 数学 | MIT | vcpkg |
| assimp 6.x | glTF / OBJ / FBX 読込 | BSD-3（依存含め BSD / MIT / ISC） | vcpkg |
| stb (image / image_write) | 画像入出力（PNG の読み込み、8bit の PNG の書き出し） | MIT / Public Domain | vcpkg |
| libpng | 16bit の PNG の書き出し（`io/LibPngWrite.c` の中だけ。ADR-068） | libpng-2.0 | vcpkg |
| kubazip | プロジェクトファイルの zip（`io/` の中だけ。ADR-057）。assimp の依存でもある | MIT | vcpkg |
| nlohmann-json | プロジェクトファイルの JSON（`io/` の中だけ。ADR-057） | MIT | vcpkg |
| spdlog | ログ（`core/Log.cpp` の中だけ。ADR-016） | MIT | vcpkg |
| mikktspace | タンジェントの計算（`core/Tangents.cpp` の中だけ。ADR-034） | zlib 形式 | vcpkg |
| GoogleTest | 単体テスト | BSD-3 | vcpkg |

vcpkg の依存は triplet `x64-windows-static-md` で**静的リンク**する（CRT は動的）。
配布物に追加 DLL が増えず、ポータブル配布が簡単になる。Qt だけは LGPL のため動的リンクを維持する。

ライブラリを追加するときは、この表と ADR を更新する。
