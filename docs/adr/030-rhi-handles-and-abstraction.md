# ADR-030: RHI はハンドルで指す Device と CommandList に切り出し、描く中身は render に移す

- 状態：承認
- 日付：2026-12-03

## 背景

M1〜M2 では、RHI を先に作り込まない方針（architecture.md 4.1）で、描画を `rhi/vulkan` に Vulkan で直接書いてきた（ADR-019）。
M2 でメッシュ・カメラの UBO と descriptor・push constant・深度・モデルの差し替えまでそろい、繰り返し出てくる形が見えた。
#36 で次の点を決める必要がある。

1. render が使う窓口の形（どの単位で抽象にするか）
2. リソースの指し方。render に Vulkan の型やポインタを渡さない（依存方向の規則）
3. descriptor（BindGroup）の確保の仕方
4. 失敗と、古いハンドルの扱い
5. 切り出しの進め方（今の描画を変えずに移すには）

## 決定

- **窓口は `rhi::Device`（リソースを作る・壊す）と `rhi::CommandList`（描画の命令を記録する）の 2 つの抽象クラス**
  - `Device`：バッファ（作る・CPU で書く・送る）、テクスチャ（作る・送る）、シェーダー（SPIR-V・.spv）、
    BindGroupLayout・BindGroup、描画パイプライン、`waitIdle`、深度の形式
  - `CommandList`：viewport・scissor、パイプライン・BindGroup・頂点バッファ・インデックスバッファの結び付け、
    push constant、`draw`・`drawIndexed`
  - 粒度は Vulkan / WebGPU に近づける。値の型（`Format`・`BufferUsage`・`GraphicsPipelineDesc` など）は `rhi/Types.h` に置き、
    今使うものだけを定義する
  - 描画先の開始・終了（dynamic rendering）・同期・表示は、今までどおり Surface・オフスクリーンが受け持つ
- **リソースはハンドル（番号＋世代）で指す**（`rhi/Handle.h`）
  - 種類ごとに型を分ける（`BufferHandle`・`PipelineHandle` など）。既定値（世代 0）は「無い」
  - バックエンドは種類ごとに `rhi::ResourcePool`（空いた番号を使い回すたびに世代を進める表）で持つ。
    古いハンドルでは見つからないので、壊した後に別のリソースを触ることがない
- **Vulkan の実装**
  - `rhi::vk::Device` が `rhi::Device` を実装し、プールを持つ。中身は既存の RAII の型（`Buffer`・`Texture`・
    `ShaderModule`・`GraphicsPipeline`）をそのまま使う。プールは Device の破棄で、allocator・device より先に、
    使う側から順に（パイプライン → BindGroup → layout → シェーダー → メモリ）破棄する
  - 送るための `Uploader` は Device が最初に送るときに作って持つ
  - `rhi::vk::CommandList` は記録中の `VkCommandBuffer` を包み、ハンドルを Device で引いて `vkCmd*` を呼ぶ。
    最後に結び付けたパイプラインの layout を覚え、BindGroup・push constant に使う
  - **BindGroup はそれぞれ小さな descriptor pool を持つ**。作る・壊すのはモデルの読み込みなどのときだけで、数も少ない。
    多くなったら pool をまとめる
- **失敗と古いハンドル**
  - 作れなければ無効なハンドル・`false` を返し、理由はログに出す（読み込み中にも作るので例外にしない）。
    初期化で必須のものが作れないときに例外にするかは、使う側（render）が決める
  - 古い・無効なハンドルを渡された命令は、記録せずにエラーのログを出す
  - 破棄は GPU がそのリソースを使い終わってから呼ぶ（必要なら `waitIdle`）。差し替えは今までどおり読み込み時だけ待つ（ADR-029）
- **frames-in-flight の数（`kFramesInFlight`）は `rhi/Types.h` に置く**（render がフレームごとの UBO を持つため）
- **2 つの PR に分けて移す**
  1. rhi の抽象と Vulkan の実装を足す。今の描画は変えず、抽象だけで立方体を描くテストが `MeshRenderer` と同じ基準画像に
     一致することで確かめる
  2. `src/render`（rhi・core だけに依存）を作り、`FrameRecorder` を rhi に移して `FrameContext` で `CommandList` を渡す形にし、
     `MeshRenderer`・`TriangleRenderer` を rhi だけで書き直して render に移す。基準画像は変えない。
     これで ADR-019 の「M2 までは `rhi/vulkan` に置き、Vulkan で直接書く」と「`FrameRecorder` は Vulkan の型を使う仮の形」を置き換える

## 検討した選択肢

| リソースの指し方 | 評価 |
|---|---|
| **世代付きのハンドル（採用）** | Vulkan の型もポインタも render に出ない。古いハンドルを見分けられる。architecture.md 4.1 の方針どおり |
| 抽象クラスのオブジェクト（`rhi::Buffer` を継承する `vk::Buffer`）を unique_ptr で渡す | 所有は分かりやすいが、CommandList に渡すたびに下位の型へのキャストが要る。壊した後のポインタを見分けられない |
| Vulkan のハンドルをそのまま整数で渡す | 型の区別も古いものの検出もできない |

| descriptor の確保 | 評価 |
|---|---|
| **BindGroup ごとに小さな pool（採用）** | 作る・壊すが単純で、個別に壊せる。今の数（フレームごとの UBO が数個）では無駄にならない |
| Device が大きな pool を 1 つ持つ | 個別に壊すには `FREE_DESCRIPTOR_SET_BIT` と断片化の扱いが要る。数が増えてから考える |

| 進め方 | 評価 |
|---|---|
| **抽象を足す PR と、描画を移す PR に分ける（採用）** | 1 つ目で抽象が正しく動くことを基準画像で確かめてから、2 つ目で描画を移せる。差分が読みやすい |
| 1 つの PR で抽象を作り、描画も移す | 差分が大きく、絵が変わったときに抽象と移し方のどちらの問題か分けにくい |

## 結果

- 良い点
  - render は Vulkan のヘッダを見ずに描ける。別のバックエンド（D3D11 / OpenGL）を足すときは `rhi::Device`・`rhi::CommandList` を実装すればよい
  - 壊したリソースを誤って使っても、別のリソースを触らずにログで分かる
- 悪い点
  - 命令ごとにハンドルを表から引く手間がかかる（今の描画の数では問題にならない）
  - 1 つ目の PR の間は、`MeshRenderer` などの直接の実装と抽象が並んで存在する
