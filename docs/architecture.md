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
├─ render/     Renderer、PaintPass、マテリアル、カメラ。rhi/ だけに依存
├─ rhi/        自作 RHI インターフェース
│  └─ vulkan/  Vulkan バックエンド（vulkan.h / volk / VMA に依存するのはここだけ）
├─ core/       Scene、Mesh、Material、Brush、StrokeSample、Undo、BVH
└─ io/         IImporter（glTF / OBJ / FBX）、画像の書き出し
shaders/       GLSL ソース（ビルド時に glslc で SPIR-V へ変換）
tests/         core / io の単体テスト、オフスクリーン描画テスト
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
| core | 標準ライブラリ、glm | Qt、Vulkan、その他すべて |
| io | core、assimp、stb_image(_write) | Qt、Vulkan |
| rhi | core（数学型のみ） | Qt、Vulkan のヘッダ |
| rhi/vulkan | rhi、volk、VMA、Vulkan ヘッダ | Qt |
| render | rhi、core | Vulkan のヘッダ、Qt |
| viewport | render、rhi、Qt Widgets | Vulkan のヘッダ（HWND は `void*` で渡す） |
| app | すべて | — |

## 3. Qt と Vulkan の接続

- `ViewportWidget : QWidget` に `WA_NativeWindow`、`WA_PaintOnScreen`、`WA_NoSystemBackground` を設定し、`paintEngine()` は `nullptr` を返す
- `winId()` で得た HWND と `HINSTANCE` を `rhi::SurfaceDesc` として rhi に渡し、バックエンド側で `vkCreateWin32SurfaceKHR` を呼ぶ
- `resizeEvent` で swapchain 再作成を要求する。`VK_ERROR_OUT_OF_DATE_KHR` / `VK_SUBOPTIMAL_KHR` でも再作成する
- フレーム駆動は `QTimer`（0ms）または `requestUpdate` 相当の仕組みで行い、最小化中は止める
- 入力（マウス・タブレット）は viewport で `StrokeSample` に変換して render / core に渡す

## 4. 自作 RHI

### 4.1 方針

- 最初から抽象化を作り込まない。**まず Vulkan で直接書き、繰り返し出てくる処理を rhi/ に切り出す**
- 抽象化の粒度は Vulkan / WebGPU に近づける（将来 D3D11 / OpenGL バックエンドを足せる形）
- リソースはハンドル（世代付きインデックス）で扱い、生ポインタを render に漏らさない

### 4.2 想定する主要な型

| 型 | 役割 |
|---|---|
| `Device` | 物理デバイス選択、論理デバイス、キュー、リソース生成の窓口 |
| `Swapchain` | 表示先。リサイズ時の再作成 |
| `Buffer` / `Texture` / `Sampler` | GPU リソース（VMA で確保） |
| `ShaderModule` / `Pipeline` | SPIR-V と描画パイプライン |
| `BindGroup` | descriptor set 相当 |
| `CommandList` | 記録と送信。dynamic rendering でパスを開始・終了 |
| `Fence` / フレーム管理 | frames-in-flight（2 フレーム）の同期 |

### 4.3 Vulkan バックエンドの方針

| 項目 | 方針 |
|---|---|
| API バージョン | `VK_API_VERSION_1_3`（SDK は 1.4 だが 1.3 の機能だけを使う） |
| 必須機能 | dynamic rendering、synchronization2 |
| 関数の読み込み | volk（`VK_NO_PROTOTYPES`、`vulkan-1.lib` はリンクしない） |
| メモリ | VMA。オンボード GPU では DEVICE_LOCAL かつ HOST_VISIBLE なメモリを優先 |
| シェーダー | GLSL → glslc → SPIR-V（ビルド時） |
| デバッグ | Debug ビルドで Validation Layer と debug utils（オブジェクト名・ラベル）を有効化 |
| 補助ライブラリ | vk-bootstrap などは使わず、初期化はすべて自作 |

## 5. ペイントの仕組み

1. **ヒット判定（CPU）**：マウス位置からレイを飛ばし、BVH で当たった三角形と重心座標を求め、UV 座標を得る。GPU からの読み戻しはしない
2. **スタンプ（GPU）**：メッシュを UV 空間にラスタライズするパスで、ブラシ中心からの距離（3D 空間）に応じて色をペイントテクスチャへ合成する
3. **継ぎ目対策（GPU）**：UV アイランド外側へ数ピクセル膨張（dilation）させる
4. **表示**：通常の描画パスでペイントテクスチャをサンプリングする

コンピュートシェーダーは使わず、ラスタライズとフラグメントシェーダーだけで実装する（オンボード GPU 対策）。

## 6. 入力データ

```cpp
struct StrokeSample {
    glm::vec2 pos;          // ビューポート座標
    float pressure = 1.0f;  // マウスは 1.0 固定。筆圧対応時に QTabletEvent から設定
    glm::vec2 tilt{0.0f};
    double timestamp = 0.0;
};
```

## 7. 依存ライブラリ

| ライブラリ | 用途 | ライセンス | 取得元 |
|---|---|---|---|
| Qt 6.12.1 (Core / Gui / Widgets) | UI | LGPL v3（動的リンク） | Qt 公式インストーラ |
| Vulkan SDK 1.4.357.0 | ヘッダ、glslc、Validation Layer | Apache 2.0 など | LunarG のインストーラ |
| volk | Vulkan 関数の読み込み | MIT | vcpkg |
| VulkanMemoryAllocator | GPU メモリ管理 | MIT | vcpkg |
| glm | 数学 | MIT | vcpkg |
| assimp 6.x | glTF / OBJ / FBX 読込 | BSD-3（依存含め BSD / MIT / ISC） | vcpkg |
| stb (image / image_write) | 画像入出力 | MIT / Public Domain | vcpkg |

vcpkg の依存は triplet `x64-windows-static-md` で**静的リンク**する（CRT は動的）。
配布物に追加 DLL が増えず、ポータブル配布が簡単になる。Qt だけは LGPL のため動的リンクを維持する。
| GoogleTest | 単体テスト | BSD-3 | vcpkg |
