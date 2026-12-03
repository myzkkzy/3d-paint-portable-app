# ADR-019: 描く中身は FrameRecorder として Surface から分け、M2 までは rhi/vulkan に置く

- 状態：置換（→ [ADR-030](030-rhi-handles-and-abstraction.md)）
- 日付：2026-12-02

## 背景

M1（#27）でパイプラインを作り、三角形を描く。ADR-017 では `rhi::vk::Surface` が表示先と描画（command buffer の記録）の
両方を持ち、記録の部分は render を作るとき（M2）に切り出すことにしていた。三角形を描くには次の点を決める必要がある。

1. 三角形の描画を誰が記録するか。Surface に直接書くと、表示先の型が描く中身まで知ることになる
2. どこに置くか。render は Vulkan のヘッダを見られない（依存方向の規則）。
   一方、パイプラインや command list の RHI の抽象はまだ無く、先に作り込まない方針（CLAUDE.md、architecture.md 4.1）
3. パイプラインをいつ作るか。dynamic rendering のパイプラインは描画先の色の形式を作成時に必要とし、
   形式は swapchain を作るまで分からない
4. シェーダー（`.spv`）が無いとき、どう失敗させるか

## 決定

- **描く中身を `rhi::vk::FrameRecorder`（インターフェース）として Surface から分ける**
  - `prepare(VkFormat)`：描画先を作るたびに呼ぶ。形式に合わせてパイプラインを用意する（形式が同じなら何もしない）。
    フレーム中に呼ばれるので、失敗は戻り値で返す
  - `record(VkCommandBuffer, VkExtent2D)`：dynamic rendering の内側で呼ぶ。viewport と scissor もここで設定する
  - Surface はクリア・レイアウトの移行・`vkCmdBeginRendering` / `vkCmdEndRendering`・同期・表示を受け持ち、
    その間で `record` を呼ぶ。recorder を渡さなければクリアだけ（#24 と同じ）
  - Surface は recorder を所有しない。app が Vulkan の device と一緒に持ち、Surface より後に破棄する
- **M2 までは `rhi/vulkan` に置き、Vulkan で直接書く**
  - `ShaderModule`（`.spv` を読む RAII）、`GraphicsPipeline`（dynamic rendering 用のパイプラインの RAII）、
    `TriangleRenderer`（`FrameRecorder` の実装。三角形を 1 つ描く M1 の確認用）
  - `src/render` は M2 で RHI の抽象（Pipeline / CommandList など）を切り出すときに作り、
    `TriangleRenderer` は `render::Renderer` に置き換える
- **パイプラインは `prepare` で作る**（swapchain の形式が決まってから）
  - viewport と scissor は動的にし、リサイズではパイプラインを作り直さない
  - 形式が変わったときだけ、GPU の処理の完了を待ってから作り直す（まれなので待ってよい）
- **シェーダーは起動時に読む**
  - app は Vulkan の device を作った直後に、実行ファイルの隣の `shaders/` から読む
  - 無い・壊れている・作れないときは `InitError`（`ShaderLoadFailed`）で起動をやめ、
    「アプリのファイルが欠けているかもしれない。展開し直す」旨を表示する（ドライバの問題ではないため、他の初期化エラーと案内を変える）

## 検討した選択肢

| 描く中身の置き場所 | 評価 |
|---|---|
| **`FrameRecorder` で Surface から分ける（採用）** | Surface は表示先に専念できる。オフスクリーンの描画先（#28）でも同じ recorder を使える。インターフェースは 2 つの関数だけで、作り込みすぎない |
| Surface に三角形の描画を直接書く | 最小の変更だが、ADR-017 で問題にした Surface の責務がさらに増える。#28 で同じ描画を使い回せない |
| 今 `src/render` と RHI の抽象（Pipeline / CommandList）を作る | 使う側が三角形 1 つしかない段階で抽象の形を決めることになる。M2 でメッシュ・カメラ・descriptor が入ってから決める |

| パイプラインを作る時期 | 評価 |
|---|---|
| **swapchain を作った後（`prepare`）（採用）** | 実際の形式で作れる。形式が変わったときも同じ経路で作り直せる |
| 起動時に決め打ちの形式（`B8G8R8A8_SRGB`）で作る | 形式が違う GPU・モニターで描けなくなる |

## 結果

- 良い点
  - Surface は描く中身を知らない。#28 のオフスクリーン描画は、描画先だけ用意して同じ `TriangleRenderer` を使える
  - シェーダーが欠けていると起動時に分かり、利用者に正しい対処を示せる
- 悪い点
  - `FrameRecorder` は Vulkan の型（`VkCommandBuffer`・`VkFormat`）を使うので、render からは使えない。
    M2 で RHI の抽象に置き換えるまでの仮の形
  - 描く中身を app が組み立てて Surface に渡す必要がある（viewport は今までどおり `renderFrame` を呼ぶだけ）
