# ADR-017: swapchain とフレームの同期は Surface が持ち、描画は必要なときだけ行う

- 状態：承認
- 日付：2026-12-01

## 背景

M1（#24）で swapchain を作り、画面を 1 色でクリアする。決める必要があったのは次の 2 点。

1. swapchain と frames-in-flight（2 フレーム）の同期のオブジェクトをどこに置くか。
   viewport は Vulkan のヘッダを見られない（依存方向の規則）。render はまだ無い。
   RHI は先に作り込まず、Vulkan で直接書いてから切り出す方針（CLAUDE.md）
2. いつ描くか。architecture.md の当初案は `QTimer`（0ms）で回し続ける形だった。
   ペイントアプリの画面は、操作していない間はほとんど変わらない。
   オンボード GPU（ADR-005）やノート PC では、変わらない画面を描き続けると電力と発熱の無駄になる

## 決定

- **抽象の `rhi::Surface` に `renderFrame(FrameDesc)` を足し、`rhi::vk::Surface` が swapchain・画像の view・
  command pool / command buffer・semaphore・fence を持つ**
  - `FrameDesc` は描画先の大きさ（物理ピクセル）とクリア色（リニア）だけ。Vulkan の型は出さない
  - 結果は `FrameResult`（Presented / Skipped / OutOfDate / Failed）で返す。フレーム中の失敗は例外にしない
  - render を作るとき（M2 以降）に、command buffer の記録をどこに置くかを見直す。そのときは ADR を置き換える
- **描くのは Qt の `paintEvent` のときだけ**（表示・露出・リサイズ・`update()`）
  - 常時の再描画ループは使わない。アニメーションやストローク中など、続けて描く必要が出たら `update()` を呼ぶ
- swapchain の設定
  - 形式：sRGB（`B8G8R8A8_SRGB` → `R8G8B8A8_SRGB`、色空間 `SRGB_NONLINEAR`）を優先。無ければ最初の形式で、Warning を出す（ADR-012）
  - 表示：FIFO（垂直同期。仕様上どの GPU でも使える）
  - 枚数：最小枚数 + 1（上限は超えない）
- 同期
  - フレームごとに：command pool（TRANSIENT）と command buffer、画像取得の semaphore、fence（signal 済みで作成）
  - 描画完了の semaphore は **swapchain の画像ごと**に持つ。表示（`vkQueuePresentKHR`）がいつ semaphore を使い終えたかは fence で分からないため。同じ画像をもう一度取得できた時点で、前の表示は終わっている
  - fence は送信の直前に戻す（途中で失敗したとき、次のフレームで待ち続けないように）

## 検討した選択肢

| 置き場所 | 評価 |
|---|---|
| **`rhi::Surface` を拡張** | viewport は呼ぶだけで済み、Vulkan のヘッダに触れない。#23 で作った抽象をそのまま使える |
| `rhi::vk::Swapchain` などを別に作り、app から組み立てる | RHI を先に作り込むことになる。M1 の段階では型を分ける理由がない |
| viewport に Vulkan のコードを書く | 依存方向の規則に反する |

| 描くタイミング | 評価 |
|---|---|
| **必要なときだけ（`paintEvent`）** | 何も変わらない間は GPU を使わない。Qt の仕組みにそのまま乗る |
| `QTimer`（0ms）で常に描く | 実装は単純だが、操作していない間も GPU を使い続ける。FIFO なので CPU は止まるが、オンボード GPU では電力の無駄が大きい |
| `QWindow::requestUpdate` | QWidget の子のネイティブウィンドウでは使いにくい。`update()` と効果は同じ |

## 結果

- 良い点：操作していない間は GPU を使わない。viewport は Vulkan を知らないまま描ける
- 悪い点：`rhi::vk::Surface` が表示先と描画（command buffer の記録）の両方を持ち、責務が大きい
- 対策：M2 で render を作るときに、記録の部分を render / rhi の別の型に切り出す
