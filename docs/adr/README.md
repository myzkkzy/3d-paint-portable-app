# ADR（Architecture Decision Records）

設計上の重要な判断を1件1ファイルで記録する。

- ファイル名：`NNN-short-title.md`（連番）
- 状態：`提案` / `承認` / `置換（→ ADR-XXX）` / `廃止`
- 一度承認した ADR は書き換えず、方針を変えるときは新しい ADR を追加して古い方を「置換」にする

| No. | タイトル | 状態 |
|---|---|---|
| [001](001-custom-rhi-vulkan.md) | 自作 RHI＋Vulkan 1.3 バックエンドを採用し、QRhi は使わない | 承認 |
| [002](002-qt-lgpl-dynamic.md) | Qt 6.12.1 を LGPL v3・動的リンクで使用する | 承認 |
| [003](003-model-importers.md) | モデル読込に cgltf / tinyobjloader / ufbx を使う | 置換（→ 006） |
| [004](004-windows-first-vulkan-only.md) | Windows を最初に対応し、Vulkan のみを正式サポートとする | 承認 |
| [005](005-integrated-gpu-baseline.md) | オンボード GPU を動作基準とし、最低要件を Vulkan 1.3 とする | 承認 |
| [006](006-assimp.md) | モデル読込を assimp に統一し、ライブラリは vcpkg で完結させる | 承認 |
| [007](007-local-environment-config.md) | 端末固有の値は Git 管理外の CLAUDE.local.md に置く | 承認 |
| [008](008-pbr-multichannel-layers.md) | レイヤーは最初から PBR の複数チャンネルを持つ構造にする | 承認 |
| [009](009-screen-space-projection-paint.md) | ペイントはスクリーン空間投影＋深度による遮蔽判定で行う | 承認 |
| [010](010-undo-all-operations-tiles.md) | すべての編集操作をタイル単位の Undo 履歴に入れる | 承認 |
| [011](011-ui-strings-tr.md) | UI 文字列は最初から tr() で書く | 承認 |
| [012](012-color-space.md) | 色空間はリニアで合成し、ベースカラーは RGBA8 sRGB 形式で保持する | 承認（ラフネス・メタリック・高さの形式は → 069） |
| [013](013-normal-channel.md) | 法線は「高さから生成」と「直接編集」の両方に対応する | 承認（タンジェントの計算は → 034） |
| [014](014-project-file-format.md) | プロジェクトファイルは zip（JSON＋画像）とし、モデルは相対パスで参照する | 承認 |
| [015](015-versioning.md) | バージョンの付け方と 1.0.0 の定義 | 承認（リリースの時期は 022 で変更） |
| [016](016-logging.md) | ログは spdlog を使い、core の窓口に Qt のログもまとめる | 承認 |
| [017](017-swapchain-on-demand-rendering.md) | swapchain とフレームの同期は Surface が持ち、描画は必要なときだけ行う | 承認 |
| [018](018-product-name-and-prefix.md) | 製品名を「3D Paint Portable App（3DPPA）」とし、コードの接頭辞は ppa3d にする | 承認 |
| [019](019-frame-recorder.md) | 描く中身は FrameRecorder として Surface から分け、M2 までは rhi/vulkan に置く | 置換（→ 030） |
| [020](020-pr-screenshots-branch.md) | PR のスクリーンショットは orphan ブランチ screenshots に置き、SHA 付きの URL で参照する | 承認 |
| [021](021-offscreen-render-test.md) | 描画テストはオフスクリーンに描いて基準画像と比べ、仕組みはテスト側に置く | 承認 |
| [022](022-release-from-mvp.md) | リリースは MVP（M4）の完了から始める | 承認 |
| [023](023-gpu-upload.md) | GPU へのデータの転送は、直接書けるメモリを優先し、読み込み時に完了を待つ | 承認（メモリの指定は 025 で変更） |
| [024](024-reverse-z-depth.md) | 深度バッファは reverse-Z で使い、形式は浮動小数点を優先する | 承認 |
| [025](025-camera-and-frame-uniforms.md) | 座標系は右手系・y が上にし、カメラの行列はフレームごとの UBO で渡す | 承認 |
| [026](026-mesh-and-gltf-import.md) | モデルは 1 つのメッシュにまとめてマテリアルで区切り、UV は左上原点で持つ | 承認（後処理は → 032） |
| [027](027-orbit-camera-and-input.md) | カメラは注視点を回るオービットにし、中ボタン・右ボタン・ホイールで操作する | 承認 |
| [028](028-viewport-lighting.md) | ビューポートはカメラについて回る平行光源と環境光で陰を付ける | 承認 |
| [029](029-open-model-and-file-dialog.md) | モデルは「ファイル > 開く」で同期的に読み込み、ファイルダイアログの履歴は N-01 の例外とする | 承認 |
| [030](030-rhi-handles-and-abstraction.md) | RHI はハンドルで指す Device と CommandList に切り出し、描く中身は render に移す | 承認 |
| [031](031-lavapipe-in-ci.md) | CI の描画テストは、mesa-dist-win の lavapipe と LunarG のローダーで実行する | 承認 |
| [032](032-assimp-post-processing.md) | assimp の後処理を、3 形式に共通の組み合わせに固定する | 承認（PreTransformVertices は → 033） |
| [033](033-import-coordinates-and-units.md) | 読み込むモデルの座標系・単位・ノードの変換をそろえ、鏡映でも面の向きを保つ | 承認 |
| [034](034-mikktspace-tangents.md) | タンジェントは MikkTSpace の原作のコードで、core で計算する | 承認 |
| [035](035-uv-check.md) | UV の検査は、UV の 1 枚を格子に分けて数え、読み込んだ後に警告する | 承認（重なりを数える単位は → 036） |
| [036](036-uv-overlap-per-material.md) | UV の重なりは、マテリアル（テクスチャセット）ごとに数える | 承認 |
| [037](037-faster-ci.md) | CI の時間を縮める（clang-tidy の結果を覚え、ドキュメントだけの変更ではビルドを省く） | 承認 |
| [038](038-new-document-and-default-resolution.md) | モデルを開くと既定の解像度（2K）でドキュメントを作り、解像度は 256〜8K から選べるようにする | 承認（ベースカラーの塗りつぶし方は → 039） |
| [039](039-document-structure.md) | ドキュメントは構造と設定だけを core に持ち、塗った画素は GPU のテクスチャだけに持つ | 承認 |
| [040](040-command-history.md) | 編集操作はコマンドとして履歴に入れ、ストロークは塗り終わってから反映済みとして入れる | 承認 |
| [041](041-mesh-bvh-raycast.md) | マウス位置の当たり判定は、CPU の三角形 BVH（ビン分割の SAH）で求める | 承認 |
| [042](042-brush-cursor.md) | ブラシカーソルは、画面上のブラシの円を、モデルの表面にだけ重ねて描く | 承認 |
| [043](043-paint-textures-and-composite.md) | ペイントのテクスチャは render が持ち、マテリアルごとの合成のテクスチャを、変わったときだけ描画の前に作り直す | 承認 |
| [044](044-depth-pass-and-projected-stamp.md) | ストロークは、始めに深度を描き、スタンプごとに UV 空間で投影してマスクに書き、塗り終わりにレイヤーへ書き込む | 承認 |
| [045](045-stroke-interpolation.md) | ストロークの入力は、軌跡の道のりでブラシの半径の 1/4 ごとのスタンプに補間する | 承認 |
| [046](046-brush-panel-and-color-picker.md) | ブラシの設定はドックのパネルに置き、色は自作の部品で選ぶ | 承認 |
| [047](047-uv-seam-padding.md) | UV の継ぎ目対策は、一番近いアイランドのテクセルの表を 1 回だけ作り、合成のときに外側を埋める | 承認 |
| [048](048-export-png.md) | テクスチャの書き出しは、合成のテクスチャを待たずに読み戻し、別のスレッドで PNG にする | 承認 |
| [049](049-stroke-latency.md) | ストロークの遅延は入力から GPU の処理の完了までで測り、目標を 2K 33ms・4K 50ms にする | 承認 |
| [050](050-batched-clipped-stamps.md) | スタンプをまとめて塗り、ブラシの周りだけを gl_ClipDistance で残す | 承認 |
| [051](051-release-smoke-test.md) | 配布物は、別のランナーでの起動と基準の GPU で確かめてから公開する | 承認 |
| [052](052-mesh-texture-filtering.md) | メッシュのテクスチャは異方性フィルタを使い、1 段細かいミップマップを読む | 承認 |
| [053](053-tile-undo-on-gpu.md) | ストロークの Undo は、変わりうるタイルの前後を GPU で CPU 側のメモリに写して持つ | 承認 |
| [054](054-layer-commands-and-removed-layer-textures.md) | レイヤーの追加・削除・設定の変更はコマンドにし、消したレイヤーのテクスチャは履歴にある間 GPU に残す | 承認 |
| [055](055-layer-panel-and-gpu-thumbnails.md) | レイヤーパネルは選択を履歴に入れず、サムネイルは GPU で縮めて非同期に読み戻す | 承認 |
| [056](056-layer-blend-modes.md) | ブレンドモードはリニアで計算し、オーバーレイだけ直前までの合成結果を写して読む | 承認 |
| [057](057-project-file-details.md) | プロジェクトファイルは拡張子 .3dppa とし、zip は kubazip、JSON は nlohmann-json で扱う | 承認 |
| [058](058-open-project.md) | プロジェクトを開くときは、確かめてから作業を捨て、PNG は stb_image で 1 枚ずつ読んで GPU に送る | 承認 |
| [059](059-unsaved-changes.md) | 未保存の変更は Undo の履歴の位置で判定し、開くファイルを選ぶ前と終了するときに確認する | 承認 |
| [060](060-autosave-and-recovery.md) | 自動保存は exe の隣の autosave/ にセッションごとに書き、ロックの残り方で異常終了を見分ける | 承認 |
| [061](061-recent-files-and-drop.md) | 最近使ったファイルは settings.ini に配列で持ち、ドロップは 1 つのファイルだけをドロップの後で開く | 承認 |
| [062](062-open-file-from-command-line.md) | コマンドライン引数のファイルは、自動保存の復元を尋ねた後で最初の 1 つだけを開く | 承認 |
| [063](063-layer-rename-lock-reorder.md) | レイヤーの名前の変更・ロック・並べ替えは Undo できるコマンドにし、ロックは「画素を変えない」とする | 承認 |
| [064](064-layer-duplicate-and-merge-down.md) | レイヤーの複製と下との結合は、新しいレイヤーを作るコマンドにし、画素は次のフレームで Undo のタイルと頼まれた順に GPU で作る | 承認 |
| [065](065-active-texture-set.md) | 塗る対象のテクスチャセットをドキュメントに 1 つ持ち、ストロークはそのテクスチャセットにだけ塗る | 承認 |
| [066](066-gpu-memory-budget.md) | GPU メモリの使用量を VMA の budget で表示し、足りなくなりそうなら取り消しの履歴を捨てて空ける | 承認 |
| [067](067-format-and-lint-tools.md) | 整形・静的解析は LLVM 22 と cmakefmt で行い、ツールのパスは CLAUDE.local.md に持つ | 承認 |
| [068](068-png16-libpng.md) | 16bit の PNG は libpng で書き、libpng を呼ぶのは C のファイルの中だけにする | 承認 |
| [069](069-channel-coverage.md) | ラフネス・メタリック・高さのレイヤーは値と不透明度を持つ形式（RG8・RG16）にする | 承認 |
| [070](070-paint-channel-selection.md) | ストロークで塗るチャンネルは、いくつでも同時に選べるようにする | 承認 |
| [071](071-channel-composites-and-view.md) | 合成をチャンネルごとに持ち、1 チャンネルだけを表示できるようにする | 承認 |
| [072](072-pbr-shading.md) | 表示を glTF と同じメタリック／ラフネスの PBR にする | 承認（仮の光とトーンマップは → 073） |
| [073](073-hdri-image-based-lighting.md) | HDRI の環境光で照らし、IBL の前計算はフラグメントシェーダーで行う | 承認 |
| [074](074-height-to-normal.md) | 高さから作る法線は表示のシェーダーでその場で計算し、強さはテクスチャセットごとに保存する | 承認 |
| [075](075-normal-blend-and-paint.md) | 法線は Reoriented Normal Mapping で重ね、向きと傾きを指定して描く。画像の法線マップは単独では読み込まない | 承認 |
| [076](076-model-textures.md) | モデルに付いているテクスチャを、塗るレイヤーの下の 1 枚のレイヤーに読み込む | 承認 |

## テンプレート

```markdown
# ADR-NNN: タイトル

- 状態：提案
- 日付：YYYY-MM-DD

## 背景
## 決定
## 検討した選択肢
## 結果（良い点 / 悪い点）
```
