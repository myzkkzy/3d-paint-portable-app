# ADR-023: GPU へのデータの転送は、直接書けるメモリを優先し、読み込み時に完了を待つ

- 状態：承認（`BufferDesc` のメモリの指定（`allowHostWrite`）は ADR-025 の `BufferMemory` に変更）
- 日付：2026-12-02

## 背景

M2（#29）で、メッシュの頂点・インデックスとテクスチャを GPU に送る仕組みを作る。次の点を決める必要がある。

1. バッファ・テクスチャのメモリをどう選ぶか。最低要件はオンボード GPU（N-01）で、メモリはすべて CPU からも GPU からも使える
   （DEVICE_LOCAL かつ HOST_VISIBLE）。外部 GPU でも Resizable BAR が有効なら、GPU のメモリを CPU から直接書ける
2. ステージング（CPU から書けるバッファに置いてから GPU 側へ写す）をいつ使うか
3. 転送の完了をどう待つか。CLAUDE.md は「GPU からの同期の読み戻しを避ける」としている
4. 型をどこに置くか（ADR-019 のとおり、RHI は M2 の後半（#36）で切り出す）

## 決定

- **`rhi/vulkan` に `Buffer`・`Texture`・`Uploader` を置く**
  - `Buffer`：VkBuffer と VMA の確保（RAII、ムーブだけ）。使い道に転送先（TRANSFER_DST）を自動で足す
  - `Texture`：2D の VkImage・VMA の確保・VkImageView（RAII、ムーブだけ）。mip は 1 段。対応する形式は 8bit・16bit・32bit float の
    1〜4 チャンネル（`texelSize` が 0 でないもの）
  - `Uploader`：command pool・command buffer・fence を 1 組持ち、CPU のデータを Buffer・Texture に送る
  - 作成・転送の失敗は戻り値で返す（`std::optional` / `bool`。理由はログ）。モデルの読み込み中に起きるので、例外にしない
  - `rhi/` への切り出し（ハンドルでの受け渡しなど）は #36 で行う
- **Buffer は CPU から直接書けるメモリを優先する**
  - VMA に選ばせる（`VMA_MEMORY_USAGE_AUTO` ＋ `HOST_ACCESS_SEQUENTIAL_WRITE` ＋ `HOST_ACCESS_ALLOW_TRANSFER_INSTEAD` ＋ `MAPPED`）。
    DEVICE_LOCAL かつ HOST_VISIBLE なメモリがあればそれを選び、無ければ GPU だけが読むメモリにする
  - 確保したメモリが HOST_VISIBLE なら、`Uploader` は `vmaCopyMemoryToAllocation` で書き込むだけにする（ステージングを省く）。
    そうでなければステージングバッファに書いてから `vkCmdCopyBuffer` で写す
  - `BufferDesc::allowHostWrite = false` で、いつもステージングを通すこともできる（ステージングの経路のテストに使う）
  - 測った結果：Intel UHD Graphics 730 と RTX 3060（Resizable BAR が有効）は、どちらも直接書けるメモリが選ばれた
- **Texture はいつもステージングを通す**
  - 並び（tiling）が OPTIMAL の画像は CPU から直接書けない。LINEAR の画像は使える形式・用途が限られるので使わない
  - layout は UNDEFINED → TRANSFER_DST → SHADER_READ_ONLY_OPTIMAL の順に移す（前の中身は捨てる）
  - CPU から画像へ直接写す `VK_EXT_host_image_copy` は Vulkan 1.4 の機能なので使わない（要件は 1.3）
- **転送は送るたびに fence で完了を待ち、ステージングバッファをすぐ解放する**
  - 使うのはモデル・テクスチャを読み込むときだけ。毎フレームの描画の中では使わない
  - CLAUDE.md が避けるのは、GPU の結果を CPU が待って読む「同期の読み戻し」で、毎フレームの処理を止めるもの。
    読み込みのときに転送の完了を待つのはこれに当たらない
  - 転送の最後に、写した内容がこの後に送るすべての処理から見えるようにするバリアを入れる
  - 描画と同じ queue を使う（queue は 1 つ。architecture.md 4.3）。描画と同じスレッドから呼ぶ
- **今回はやらないこと**
  - 毎フレームの更新（カメラの UBO は #31、ペイントは M4 で決める）
  - 非同期の転送・複数の転送をまとめて送ること。読み込みが遅いと分かったら考える

## 検討した選択肢

| Buffer のメモリ | 評価 |
|---|---|
| **直接書けるメモリを優先し、無ければステージング（採用）** | オンボード GPU ではコピーが 1 回減る。外部 GPU でも同じコードで動く。VMA が推奨する形 |
| いつもステージング | 単純だが、オンボード GPU で無駄なコピーとメモリが増える |
| いつも HOST_VISIBLE | Resizable BAR の無い外部 GPU では、描画のたびに PCIe 越しに読むことになり遅い |

| 転送の完了の待ち方 | 評価 |
|---|---|
| **送るたびに fence で待つ（採用）** | 単純。ステージングバッファをすぐ解放できる。読み込み時だけなので描画は止まらない |
| 待たずにフレームの fence で後から解放する | 読み込みが速くなるが、ステージングの寿命の管理が要る。今は必要ない |
| 転送専用の queue を使う | オンボード GPU には無いことが多い。queue 間の受け渡しが要る |

## 結果

- 良い点
  - メッシュとテクスチャを GPU に送れる（#32・#35 で使う）。オンボード GPU ではステージングのコピーを省ける
  - 読み戻して 1 バイトずつ比べるテストで、両方の経路と、行の幅が 4 の倍数でないテクスチャを確かめられる
- 悪い点
  - 転送のたびに GPU を待つので、大きなモデルを読み込むと待ちが積み重なる（必要になったらまとめて送る）
  - 直接書けるメモリに置いたバッファを書き換えるときは、GPU が使い終わっている必要がある（今は読み込み時にしか書かない）
