# ADR-031: CI の描画テストは、mesa-dist-win の lavapipe と LunarG のローダーで実行する

- 状態：承認
- 日付：2026-12-03

## 背景

描画テスト（`gpu` ラベル。ADR-021）は GPU が要るので、GitHub の Windows ランナー（GPU なし）では除外し、ローカルでだけ実行していた。
描画の退行を PR ごとに見つけるため、Mesa のソフトウェアの Vulkan ドライバ（lavapipe）で CI でも実行する（#68）。次の点を決める必要がある。

1. lavapipe をどこから入手するか。Mesa は Windows 向けのビルド済みのものを公式には配っていない
2. Vulkan のローダー（vulkan-1.dll）をどうするか。CI の Vulkan SDK（`humbletim/install-vulkan-sdk`）はインストーラを 7z で展開するだけで、
   ローダーはランナーにも SDK にも無い
3. Validation Layer をどう読み込ませるか（テストは Validation のメッセージがゼロであることを確かめる）
4. 基準画像（Intel UHD Graphics 730 で作る）と lavapipe の結果の差をどう扱うか
5. 配布物にドライバやローダーを入れないこと（CLAUDE.md）

## 決定

- **lavapipe は第三者のビルド済みの配布物（[pal1000/mesa-dist-win](https://github.com/pal1000/mesa-dist-win)）の `release-msvc.7z` を使う**
  - 中の `x64/vulkan_lvp.dll` と `x64/lvp_icd.x86_64.json` だけを取り出す
  - 版と SHA-256 を `ci.yml` に固定する（今は 26.3.1）。SHA-256 は GitHub のリリースのファイルの digest で確かめた
- **ローダーは LunarG の Vulkan Runtime の `VulkanRT-X64-<版>-Components.zip` から 64bit の `vulkan-1.dll` を取り出す**
  - 版は Vulkan SDK と同じ（1.4.357.0）。SHA-256 は LunarG が公開している値（`https://sdk.lunarg.com/sdk/sha/<版>/windows/<ファイル名>.json`）
- **どちらもランナーの一時フォルダに置き、環境変数で使わせる**（`.github/scripts/setup-lavapipe.ps1`）
  - ローダーのフォルダを `PATH` に足す。`VK_DRIVER_FILES` に lavapipe のマニフェストを指定し、ドライバを lavapipe だけにする（ADR-021 と同じ方法）
  - `VK_ADD_LAYER_PATH` に Vulkan SDK の `Bin` を指定し、Validation Layer を読み込ませる
  - ダウンロードしたファイルは `actions/cache` に置き、使うたびに SHA-256 を確かめる。一致しなければ失敗にする
  - 配布物（`dist/`）には入らない。パッケージの確認（`verify-package.ps1`）は今までどおり `vulkan-1.dll` が無いことを確かめる
- **CI では gpu ラベルのテストを、ほかのテストの後に専用のプリセット（`windows-msvc-ci-gpu`）で実行する**
  - 失敗したときは、基準画像との差分画像（`test-output/`）をアーティファクトに残す
- **基準画像は今までどおり 1 つ（Intel UHD Graphics 730 で作る）。lavapipe 用の基準画像は作らない**
  - 測った値：lavapipe（llvmpipe、LLVM 23.1.6、256 bits）で mesh-cube は差 0、triangle は 1 チャンネル最大 1・違う画素 0。
    ADR-021 の許容誤差（1 チャンネルの差 2 以下・違う画素 0.1% まで）に収まる
  - 将来収まらなくなったら、GPU（ドライバ）ごとの基準画像を検討する
- **lavapipe では `VkSurfaceKHR` に debug utils の名前を付けない**
  - Mesa の `vkSetDebugUtilsObjectNameEXT` は、インスタンスのオブジェクトである surface をデバイスのオブジェクトとして扱い、クラッシュする（26.3.1 で確かめた）
  - `driverID` が `VK_DRIVER_ID_MESA_LLVMPIPE` のときだけ飛ばす。ほかの GPU では今までどおり名前を付ける

## 検討した選択肢

| lavapipe の入手 | 評価 |
|---|---|
| **mesa-dist-win のビルド済みの配布物（採用）** | 準備が数十秒で済む。MIT ライセンスで、更新も続いている。版と SHA-256 を固定するので、知らないうちに中身が変わることはない |
| Mesa を CI で自前ビルドする | 第三者のバイナリを使わないが、meson・LLVM・flex / bison の準備が要り、初回は 1 時間近くかかる。キャッシュの管理も要る |
| SwiftShader | Windows 向けの配布物が無く、自前ビルドが要る。Vulkan 1.3 の機能の対応も lavapipe ほど広くない |

| ローダーの入手 | 評価 |
|---|---|
| **LunarG の Vulkan Runtime の Components.zip（採用）** | 公式の配布物で、SHA-256 も公開されている。zip を展開するだけでよい |
| Vulkan Runtime のインストーラを実行する | ランナーの System32 に書き込む。展開だけで済むものに対して大げさ |
| vcpkg の vulkan-loader をビルドする | テストのためだけに依存を増やす。配布物に入らないようにする手当ても要る |

## 結果

- 良い点
  - 描画の退行（基準画像との違い・Validation のメッセージ）が PR ごとに分かる
  - ウィンドウを使う Surface のテストも含め、gpu ラベルのテストがすべて CI で動く
- 悪い点
  - 第三者のビルドに頼る。版を上げるときは、配布元のリリースと digest を確かめてから `ci.yml` を変える
  - lavapipe は CPU で描くので、実際の GPU だけで起きる問題（ドライバの不具合・性能）は見つからない。基準のオンボード GPU でのローカルの確認は続ける
  - CI の時間が少し延びる（ダウンロードはキャッシュする）
