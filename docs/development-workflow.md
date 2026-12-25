# 開発ワークフロー

個人開発＋Claude Code を前提にした進め方。

## 1. 全体の流れ

```
Issue を書く → Claude Code に計画させる → 人がレビュー → 実装・テスト
   → 完了条件の確認 → PR（セルフレビュー＋Claude レビュー）→ main にマージ
```

## 2. Issue の書き方

```markdown
## 目的
（何を実現するか、1〜2文）

## 受け入れ条件
- [ ] 〜できる
- [ ] Validation Layer の警告ゼロ

## 触る範囲
src/rhi/vulkan/, shaders/

## 参考
docs/architecture.md の該当節、関連 ADR
```

- ラベル：種類（`feat` / `fix` / `refactor` / `docs` / `infra`）を1つ、モジュール名（`app`、`viewport`、`render`、`rhi`、`core`、`io`、`shaders`）、必要に応じて `breaking` / `blocked` / `priority: high`
- Milestone（ロードマップの M0〜M9）を必ず割り当てる
  - ロードマップの項目から作る Issue は、その項目の Milestone に入れる
  - ロードマップの外の Issue（CI・docs の整備、不具合の修正など）は、作業する時点で進めている Milestone に入れる
  - 付け忘れは `gh issue list --state all --search "no:milestone"` で見つかる（PR も同じく `gh pr list --state all --search "no:milestone"`）
- 1 Issue＝1 ブランチ＝1 PR

## 3. ブランチとコミット

- `main` は常にビルドが通る状態を保つ。直接コミットしない
- ブランチ名：`feat/<issue番号>-<短い説明>`、`fix/...`、`refactor/...`、`docs/...`
- コミットメッセージは Conventional Commits：`feat(rhi): swapchain の再作成に対応`
  - 種類：`feat` / `fix` / `refactor` / `perf` / `test` / `docs` / `build` / `ci` / `chore`
  - スコープはモジュール名
- PR は squash マージ。**PR タイトルがそのまま main のコミットメッセージになる**ので、PR タイトルも Conventional Commits で書く
- PR には Issue と同じラベルと Milestone を付け、本文に `Closes #<番号>` を書く（リリースノートの分類と Issue の自動クローズに使う）

### PR のスクリーンショット（ADR-020）

描画・UI を変える PR には、スクリーンショットを載せる。画像は orphan ブランチ `screenshots` の `issue-<番号>/` にコミットし、
PR 本文からはコミットの SHA を含む URL で参照する。main・作業ブランチには画像を入れない（CI の LFS 転送量を増やさないため）。

```powershell
# 1. 撮る：アプリを起動し、そのウィンドウだけを PNG にする（Qt の DLL は $env:QT_ROOT_DIR から読む）
pwsh tools/screenshots/capture-window.ps1 -Exe build/windows-msvc-debug/3DPPA.exe -Out $env:TEMP/shots/triangle.png -Arguments '--gpu 0'
# 2. 公開する：screenshots ブランチに commit・push し、PR 本文に貼る Markdown を出力する
pwsh tools/screenshots/publish-screenshots.ps1 -Issue 27 -Files "$env:TEMP/shots/triangle.png,$env:TEMP/shots/dialog.png"
```

- 出力された `![名前](https://github.com/<owner>/<repo>/raw/<SHA>/issue-<番号>/<名前>.png)` を、PR 本文の「スクリーンショット」に貼る
- ファイル名は英数字・`.`・`_`・`-` だけにする（URL にそのまま使う）。1 枚 1 MB を超えると警告が出る
- ダイアログはそのままの大きさで撮る（`-Width 0 -Height 0`）。リサイズなどの操作を挟む撮影は、その場でスクリプトを書く
- 写すのはアプリのウィンドウだけ。公開リポジトリなので、個人情報・ほかのアプリ・デスクトップを写さない。`capture-window.ps1` は画面から写さず、アプリにウィンドウの中身を描かせる（`PrintWindow`）ので、ほかのウィンドウが手前にあっても写らない
- `publish-screenshots.ps1` は一時フォルダの git worktree で作業するので、今の作業ツリーとブランチは変わらない。同じ画像なら新しいコミットは作らない
- `screenshots` ブランチの画像は消さない・履歴を書き換えない（過去の PR が SHA で参照している）

## 4. Claude Code との作業ループ

1. **計画**：Issue を渡し、Plan モードで実装方針を出させる。設計判断を含む場合は ADR の追加を求める
2. **レビュー**：方針を人が確認し、必要なら修正を指示する
3. **実装**：小さな単位で実装・ビルド・テストを繰り返させる
4. **完了条件の確認**（下記）を Claude Code 自身に実行させ、結果を報告させる
5. **PR**：差分を Claude にレビューさせてから、人が最終確認してマージする
6. **CLAUDE.md を更新**：繰り返し指摘したこと、新しい規約は CLAUDE.md に追記する

## 5. 完了条件（Definition of Done）

- [ ] `cmake --build --preset windows-msvc-debug` が警告なしで通る
- [ ] `ctest --preset windows-msvc-debug` がすべて通る
- [ ] clang-format 適用済み、clang-tidy の新規警告なし
- [ ] 描画に関わる変更は、Debug 実行で **Validation Layer のエラー・警告ゼロ**
- [ ] モジュールの依存方向（docs/architecture.md）を守っている
- [ ] 設計判断があれば ADR、仕様変更があれば docs を更新している
- [ ] 画像・モデルなどのバイナリは Git LFS 管理下にある

### CI でのビルド

CI は `windows-msvc-ci` プリセット（Debug＋`PPA3D_WARNINGS_AS_ERRORS=ON`）でビルドし、MSVC の警告を `/WX` でエラーにする。
ローカルの `windows-msvc-debug` では警告のままなので、PR の前に警告ゼロを確認する。CI と同じ条件で確かめたいときは次を使う。

```powershell
cmake --preset windows-msvc-ci
cmake --build --preset windows-msvc-ci
ctest --preset windows-msvc-ci   # gpu ラベルのテストを除く
```

vcpkg・Qt のヘッダは SYSTEM インクルード（`/external:I`、`/external:W0`）なので、外部ヘッダの警告では失敗しない。

### IDE（VS Code）からビルドする

IDE から configure すると、`QT_ROOT_DIR` が無いため Qt が見つからない。また CMake Tools は既定で最新の MSVC を読み込むので、v143 の確認で configure が失敗する。
そこで、端末ごとのユーザープリセット `CMakeUserPresets.json`（Git 管理外）を使う。

1. `CMakeUserPresets.example.json` を `CMakeUserPresets.json` にコピーし、`QT_ROOT_DIR` を自分の Qt のパスに書き換える
   - プリセット `local-debug` は `windows-msvc-debug` を継承し、ビルド先も同じ `build/windows-msvc-debug` を使う（コマンドラインのビルドと共有する）
   - `toolset` の `version=14.44` により、CMake Tools が `VsDevCmd.bat -vcvars_ver=14.44` 相当の環境を読み込む
2. `.vscode/settings.json`（Git 管理外）に次を書く。`<...>` は自分の Qt のパス

   ```jsonc
   {
       "cmake.useCMakePresets": "always",
       // IntelliSense の include パスは CMake Tools（configure の結果）から受け取る
       "C_Cpp.default.configurationProvider": "ms-vscode.cmake-tools",
       // configure 前などで受け取れないときは、configure の出力を使う
       "C_Cpp.default.compileCommands": "${workspaceFolder}/build/windows-msvc-debug/compile_commands.json",
       // デバッグ実行時に Qt の DLL を見つけられるようにする
       "cmake.debugConfig": {
           "environment": [
               { "name": "PATH", "value": "<Qt のインストール先>/6.12.1/msvc2022_64/bin;${env:PATH}" }
           ]
       }
   }
   ```

3. VS Code で「CMake: Select Configure Preset」から **Local Debug (IDE)** を選び、「CMake: Configure」を実行する。出力に `MSVC toolset: v143 (19.44...)` と出れば成功
4. 以降は「CMake: Build」（F7）でビルド、「CMake: Run Tests」でテストを実行する

configure するまで include のエラーは消えない（Qt・vcpkg のヘッダの場所は configure で決まり、vcpkg のヘッダは configure 中にインストールされる）。
ファイルの追加や CMakeLists.txt・`vcpkg.json` の変更の後も、configure し直すと IntelliSense に反映される。

ビルドは Ninja の既定（論理コアの数＋2）の並列数で動く。ほかの作業をしながらビルドして重いときは、
環境変数 `CMAKE_BUILD_PARALLEL_LEVEL` に並列数（例：論理コアの半分）を設定するか、`CMakeUserPresets.json` のビルドプリセットに `"jobs"` を書く（ADR-037）。
端末ごとに違う値なので、`CMakePresets.json` には書かない。

`build/` に常に置くのは `windows-msvc-debug` だけでよい。`windows-msvc-ci`・`windows-msvc-release` は確認や配布物の作成のときだけ作り、終わったら消してよい（どれも configure し直せば作り直せる）。

### 整形と静的解析の実行方法

CI でも同じ確認をする（clang-format・cmakefmt はビルドの前、clang-tidy は Debug ビルドの後）。どれも 1 件でもあれば CI は失敗する。

使うツールと版（ADR-067）：

| ツール | 版 | 対象 |
|---|---|---|
| clang-format | 22（CI は 22.1.8） | Git 管理下の `.h`・`.hpp`・`.cpp`（`.clang-format`） |
| clang-tidy | 22（CI は 22.1.8） | Git 管理下の `src/`・`tests/` の `.cpp` と `src/` の `.c`（`.clang-tidy`） |
| cmakefmt | 2.4.0 | Git 管理下の `CMakeLists.txt`・`*.cmake`（`.cmakefmt.yaml`） |

- 版が違うと整形が変わる（clang-format 21 と 22 でも違う）。CI と同じ版を使う
- ツールのパスは端末ごとに `CLAUDE.local.md` の「開発ツール」に書き（雛形は `CLAUDE.local.md.example`）、そのパスで実行する。PATH に先に出る Qt Creator 付属のものは版が違うので使わない
- 入れ方：LLVM は [LLVM のリリース](https://github.com/llvm/llvm-project/releases)の Windows 用、cmakefmt は `cargo install cmakefmt-rust --version 2.4.0 --locked` か [cmakefmt のリリース](https://github.com/cmakefmt/cmakefmt/releases)の zip。CI は pip で入れる
- VS Code の C/C++ 拡張は、既定では同梱の clang-format を使う。ユーザー設定（Git 管理外）の `C_Cpp.clang_format_path` に、上の clang-format のパスを書く

```powershell
# <clang-format> などは CLAUDE.local.md のパスに置き換える

# clang-format：確かめる・直す
& <clang-format> --dry-run --Werror (git ls-files '*.h' '*.hpp' '*.cpp')
& <clang-format> -i <直すファイル>

# cmakefmt：確かめる・直す
& <cmakefmt> --check --required-version 2.4.0 (git ls-files 'CMakeLists.txt' '*/CMakeLists.txt' '*.cmake')
& <cmakefmt> -i --required-version 2.4.0 <直すファイル>

# clang-tidy：Debug ビルドの後に実行する（compile_commands.json と moc の生成ファイルを使う）
pwsh .github/scripts/run-clang-tidy.ps1 -BuildDir build/windows-msvc-debug -ClangTidy <clang-tidy>
```

- 対象は Git 管理下の `src/`・`tests/` の `.cpp` と `src/` の `.c`、そこからインクルードされる `src/` のヘッダ（`.clang-tidy` の `HeaderFilterRegex`）。C のファイルでは、C++ 専用のチェックを clang-tidy が外す
- 警告の無かったファイルは `<BuildDir>/clang-tidy-cache/` に覚え、次からは入力が同じなら解析を飛ばす（ADR-037）
  - 入力は、ソースとインクルードしたすべてのファイル（`ninja -t deps` の一覧）の中身、コンパイルのコマンド、`.clang-tidy`、clang-tidy と Windows SDK の版、スクリプト自身
  - 2 回目からは、変えたファイルと、変えたヘッダをインクルードするファイルだけを解析する（出力の「キャッシュで省略」が飛ばした数）
  - Ninja と、ビルドの後の `.ninja_deps` が要る（`-Ninja <ninja.exe のパス>` でも指定できる）。インクルードの一覧が取れないときは、キャッシュを使わずに全部を解析する
  - キャッシュを使わずに全部を確かめるときは `-NoCache` を付ける
- ローカルでは、論理コアの半分の並列数と「通常以下」の優先度で動く（CI では全部のコアを使う）。並列数は `-Jobs <数>` で変えられる
  - CI も同じ仕組みを使い、`actions/cache` で保存する。PR は main の最新のキャッシュを読む
- 誤検知でチェックを無効にするときは、`.clang-tidy` に理由をコメントで残す。1か所だけなら `// NOLINT(<チェック名>)` を使う

## 6. デバッグ・検証の道具

| 道具 | 用途 |
|---|---|
| Vulkan Validation Layer | API の誤用・同期ミスの検出（Debug で常時有効） |
| debug utils | Vulkan オブジェクトに名前を付け、ラベルでパスを区切る |
| RenderDoc | フレームキャプチャ、パイプライン状態・テクスチャの確認 |
| `--gpu <index>` 起動オプション | GPU を指定して起動（オンボード GPU での確認用）。番号はログの `GPU 0: ...` の一覧の番号。使えない GPU なら Warning を出して自動で選ぶ |
| 起動オプションのファイル | `3DPPA.exe --gpu 2 <ファイル>` で、そのモデル・プロジェクトを開いて起動する（ADR-062）。確認するファイルを毎回ダイアログで選ばずに済む |
| `--measure-strokes` 起動オプション | ストロークごとに、遅延・フレームの間隔・CPU と GPU の時間をログに出す（ADR-049） |
| `--gpu-memory-limit <MiB>` 起動オプション | GPU 側のメモリをその大きさまでしか使わない。GPU メモリが足りなくなりそうなときの警告・取り消しの履歴を捨てる動き・確保に失敗したときの知らせを確かめる（ADR-066）。オンボード GPU（`--gpu 2` など）で使うと、超えたときに確保に失敗する |
| `VK_LOADER_DRIVERS_SELECT` 環境変数 | Vulkan ローダーが読み込むドライバを絞る（例：`*dzn*` で Dozen だけにし、対応 GPU が無いときのエラー表示を確かめる） |

### ストロークの応答性を測る（ADR-049）

N-08 の目標値と比べるときは、Release ビルドで測る。マウスとキーボードが自動で動くので、計測の間は PC に触らない。

```powershell
# 1. 計測用の球を作る（Git 管理外の build/ の下に置く）
python tools/performance/make_sphere.py 100000 build/performance/sphere-100k.obj
# 2. 測る：GPU の番号はログの一覧の番号。-BrushSteps でブラシの大きさを変える（-8 で半径 4px、10 で 233px）
pwsh tools/performance/measure-strokes.ps1 -Exe build/windows-msvc-release/3DPPA.exe -Model build/performance/sphere-100k.obj -Gpu 0 -Resolution 4K
```

ログの `latency`・`interval`・`cpu`・`gpu` は、左から中央値 / 95 パーセンタイル / 最大（ミリ秒）。
`cpu` は描画の関数にかかった時間で、垂直同期を待つ時間を含む。

### 塗るチャンネルを実際の入力で確かめる（ADR-070、ADR-071）

ブラシの「塗るチャンネル」を、本物のマウス・キー入力で確かめる。
チャンネルの選択は UI Automation で部品の名前から操作する。塗る操作はマウスで、取り消し・やり直し・保存はキーで行う。
途中ごとに保存したプロジェクトのレイヤー画像を比べて、次を確かめる。

- ラフネスだけを選んで塗ってもベースカラーが変わらないこと
- ラフネスが選んだ値になること
- 取り消し・やり直しで戻ること
- 「表示 > チャンネル > ラフネス」で、塗った所が選んだ値の灰色に見え、ステータスバーにチャンネルの名前が出ること
  （画面を撮った `roughness-view.png` も `-OutDir` に残す）
- ログに警告・エラーが無いこと

マウスとキーボードが自動で動くので、実行の間（1 分ほど）は PC に触らない。すべて通れば終了コード 0、どれかが失敗すれば 1。

```powershell
pwsh tools/checks/check-paint-channels.ps1 -Exe build/windows-msvc-debug/3DPPA.exe -OutDir $env:TEMP/paint-channels -Gpu 2
```

### ライトの回転を実際の入力で確かめる（ADR-073）

Shift＋右ドラッグで環境光（ライト）が回り、「View > Reset Light Rotation」で戻ることを、本物のマウス・キー入力で確かめる。
ビューポートを画面から撮って比べ、次を確かめる。

- ドラッグで照らされ方が変わり、背景（カメラ）は変わらないこと
- メニューで最初と同じ画像に戻ること
- 環境光の HDRI を読み、ログに警告・エラーが無いこと

ドラッグの前後のウィンドウの画面（`<Tag>-initial.png`・`<Tag>-rotated.png`）を `-OutDir` に残す。
実行の間（20 秒ほど）は PC に触らない。すべて通れば終了コード 0、どれかが失敗すれば 1。

```powershell
pwsh tools/checks/check-light-rotation.ps1 -Exe build/windows-msvc-debug/3DPPA.exe -OutDir $env:TEMP/light-rotation -Gpu 2 -Tag uhd
```

### 高さから作る法線を実際の入力で確かめる（ADR-074）

高さだけを選んだブラシで塗ると陰影の凹凸が出て、Layers パネルの Height Strength で強さが変わることを、本物のマウス・キー入力で確かめる。
ビューポートを画面から撮って比べ、保存したプロジェクトを読み、次を確かめる。

- 高さを塗ると陰影が変わり、強さ 0 では塗る前と同じ画像に、強さ 10 では強さ 1 より大きく変わること
- 「Edit > Undo」「Edit > Redo」で、強さと画像が戻り、進むこと
- プロジェクトに強さ（`heightStrength`）が保存され、ログに警告・エラーが無いこと

取り消し・やり直しはメニューのアクセラレータで送る。数値の入力欄にフォーカスがあると、Ctrl+Z は入力欄の文字の取り消しに使われるため。
塗った後と強さ 10 のウィンドウの画面（`<Tag>-painted.png`・`<Tag>-strong.png`）と、保存したプロジェクトを `-OutDir` に残す。
実行の間（40 秒ほど）は PC に触らない。すべて通れば終了コード 0、どれかが失敗すれば 1。

```powershell
pwsh tools/checks/check-height-normal.ps1 -Exe build/windows-msvc-debug/3DPPA.exe -OutDir $env:TEMP/height-normal -Gpu 2 -Tag uhd
```

### 法線を直接描くブラシを実際の入力で確かめる（ADR-075）

法線だけを選んだブラシで塗ると陰影が変わり、傾き 0 で平らに戻り、「View > Channel > Normal」に高さも重ねた最終的な法線が出ることを、本物のマウス・キー入力で確かめる。
取り消し・やり直し、プロジェクトへの保存、Layers パネルの一覧の高さ、ログに警告・エラーが無いことも確かめる。

塗った後と法線の表示のウィンドウの画面（`<Tag>-painted.png`・`<Tag>-final.png`）と、保存したプロジェクトを `-OutDir` に残す。
実行の間（40 秒ほど）は PC に触らない。すべて通れば終了コード 0、どれかが失敗すれば 1。

```powershell
pwsh tools/checks/check-normal-paint.ps1 -Exe build/windows-msvc-debug/3DPPA.exe -OutDir $env:TEMP/normal-paint -Gpu 2 -Tag uhd
```

モデルに付いているテクスチャの読み込み（ADR-076）は、`tools/checks/check-model-textures.ps1` で確かめる。
開く・塗る・取り消す・保存して開き直す・読み込みを Esc でやめる・画像が無いときに知らせる、を続けて行う。
実行の間（1 分ほど）は PC に触らない。すべて通れば終了コード 0、どれかが失敗すれば 1。

```powershell
pwsh tools/checks/check-model-textures.ps1 -Exe build/windows-msvc-debug/3DPPA.exe -OutDir $env:TEMP/model-textures -Gpu 2 -Tag uhd
```

## 7. テスト方針

| 対象 | 方法 | 実行場所 |
|---|---|---|
| core（BVH、ブラシ、Undo など） | GoogleTest | ローカル・CI |
| io（インポーター） | GoogleTest＋`assets/test/` の小モデル | ローカル・CI |
| 描画 | オフスクリーンに描画し、基準画像と比較（`tests/render/`。ADR-021） | ローカル（GPU あり）・CI（lavapipe） |
| app（ウィジェット） | GoogleTest（ラベル `app`）。画面を出さない `QT_QPA_PLATFORM=offscreen` で動かす（ADR-046） | ローカル・CI |
| 描画テストの道具（画像の比較・PNG の読み書き） | GoogleTest（ラベル `render`） | ローカル・CI |

ctest は test プリセットの設定で並列に実行する（ローカルの `windows-msvc-debug` は 4、CI のプリセットは 8。ADR-037）。一時フォルダなどのファイルを使うテストは、テストごとに別の名前にする
（スイート名・テスト名を付ける）。ほかのテストと同じフォルダを使ったり、親のフォルダごと消したりすると、並列のときに失敗する。

GPU が要るテストにはラベル `gpu` を付ける。GitHub の Windows ランナーには GPU がないため、CI では次の 2 段で実行する（ADR-031）。

1. `ctest --preset windows-msvc-ci`：`gpu` ラベルを除いたテスト
2. `ctest --preset windows-msvc-ci-gpu`：`gpu` ラベルのテストを、Mesa のソフトウェアの Vulkan ドライバ（lavapipe）で実行する
   - lavapipe（pal1000/mesa-dist-win）と Vulkan のローダー（LunarG の Vulkan Runtime）は、`.github/scripts/setup-lavapipe.ps1` が
     版と SHA-256 を確かめてランナーの一時フォルダに置く（版と SHA-256 は `.github/actions/setup-lavapipe`）。配布物には入らない
   - lavapipe と Vulkan SDK の Validation Layer は、ランナーのレジストリに登録して使う（ランナーのプロセスは昇格済みで、
     Vulkan のローダーが `VK_DRIVER_FILES` などの環境変数を無視するため）。このスクリプトはランナーの外では動かない
   - 基準画像と一致しなかったときは、実際の画像と差分画像がアーティファクト `render-test-output` に残る
   - lavapipe は CPU で描くので、実際の GPU だけで起きる問題は見つからない。描画を変えたときは、ローカルの GPU でも実行する

### 描画テスト（基準画像との比較。ADR-021）

- 基準画像は `assets/test/render/<名前>.png`（LFS）。**基準のオンボード GPU（Intel UHD Graphics 730）で作る**
- 一致しないときは、実際の画像と差分画像（違う画素が赤）がビルドフォルダの `test-output/render/` に出る。
  失敗のメッセージにパスが出るので、差分画像で崩れた場所を確かめる
- 描画を意図して変えたときは、環境変数 `PPA3D_UPDATE_REFERENCE_IMAGES=1` を付けてテストを実行し、基準画像を作り直す
  （比べずに書き出し、テストはスキップになる）。書き出した画像は目で確かめてからコミットする

```powershell
$env:PPA3D_UPDATE_REFERENCE_IMAGES = '1'
ctest --preset windows-msvc-debug -L gpu -R OffscreenTriangleTest
Remove-Item Env:PPA3D_UPDATE_REFERENCE_IMAGES
```

### 特定の GPU でテストする

テストは GPU を自動で選ぶ（外部 GPU が優先）。オンボード GPU など特定の GPU で実行するときは、
環境変数 `VK_DRIVER_FILES` にその GPU のドライバのマニフェスト（`.json`）のパスを指定し、Vulkan のドライバをそれだけにする。

- マニフェストのパスは、`VK_LOADER_DEBUG=driver` を付けて `vulkaninfo --summary` を実行すると
  「Found ICD manifest file」の行に出る（パスは端末ごとに違うので、ここには書かない）
- `VK_DRIVER_FILES` を付けて `vulkaninfo --summary` を実行し、目的の GPU だけが出ることを確かめてから ctest を実行する
- `VK_LOADER_DRIVERS_SELECT` は使わない。除外したドライバについて Vulkan loader が警告を出し、
  Validation のメッセージがゼロであることを確かめるテストが失敗する
- lavapipe で試すときは、CI と同じ版の mesa-dist-win の `release-msvc.7z` から `x64/vulkan_lvp.dll` と
  `x64/lvp_icd.x86_64.json` を同じフォルダに取り出し、そのマニフェストを `VK_DRIVER_FILES` に指定する（ADR-031）

## 8. リリース

**リリースは MVP（M4）の完了から始める**（[ADR-022](adr/022-release-from-mvp.md)）。M4 以降は Milestone の完了ごとにリリースする（バージョンの対応は 9 章）。

M4 より前の Milestone（M0〜M3）の完了では、リリースしない。

- Milestone の残り Issue を片付け（または次の Milestone へ移し）、完了条件を確かめてから、Milestone をクローズし、ロードマップを更新する
- タグの push・GitHub Release・バージョンの更新はしない。配布物を作れることは CI と `release.yml` の手動実行（予行演習）で確かめる

M4 以降のリリースの手順：

1. Milestone の残り Issue を片付ける（または次の Milestone へ移す）
2. `CMakeLists.txt` と `vcpkg.json` のバージョンを更新する PR をマージする
   - タグを付ける前に、予行演習の zip（アーティファクト `3DPPA-release-zip`）を基準のオンボード GPU で動かし、モデルを開く・塗る・PNG に書き出すまでを確かめる。別の PC があれば、そこでも確かめる（ADR-051）
3. `main` にタグ `vX.Y.Z` を付けて push する
4. `.github/workflows/release.yml` が `release` プリセットでビルドし、`cmake --install` で `dist/3DPPA` に配置（Qt の DLL・VC++ ランタイム・`shaders/*.spv`・`README.txt`・`licenses/` を同梱）、zip を GitHub Releases に添付する
   - タグとバージョンの不一致、DLL・シェーダー・`README.txt`・`licenses/` の不足、`vulkan-1.dll` の同梱があれば失敗する
   - 3DPPA が使わない Qt の付属物（ソフトウェア OpenGL、D3D のシェーダーコンパイラ、ネットワーク・SVG のプラグインなど）と UCRT は配らない（`src/app/CMakeLists.txt` の `PPA3D_WINDEPLOYQT_OPTIONS`）。再び入ると `.github/scripts/verify-package.ps1` が失敗する
   - `licenses/`：Qt の LGPL / GPL 全文と Qt 同梱の第三者表記（`licenses/qt/`）はリポジトリに置き、vcpkg の依存の表記（`licenses/third-party/`）は `cmake --install` が各ポートの `copyright` から自動で集める
   - vcpkg.json に依存を追加したら `licenses/README.txt` の一覧も更新する。Qt のバージョンを上げたら `tools/licenses/generate-qt-notices.ps1` で `licenses/qt/THIRD-PARTY-NOTICES.txt` を作り直す
   - 配布物の `README.txt` は `packaging/README.txt`（日本語と英語）。操作・できること・制限を変えたら、リポジトリの `README.md` と一緒に直す
   - リリースノートは PR のラベルから自動生成する（`.github/release.yml`）
   - `vX.Y.Z-rc.N` のタグは prerelease として公開する（`CMakeLists.txt` の `PPA3D_VERSION_SUFFIX` を `rc.N` にしておく）
   - zip は、Release を作る前に別のランナーで展開して起動する（`.github/scripts/smoke-test-package.ps1`。[ADR-051](adr/051-release-smoke-test.md)）。通らなければ公開しない
   - `release.yml`・`.github/scripts/`・`.github/actions/`・`packaging/` を変更する PR と手動実行では、Release を作らずに zip の作成と起動の確認だけを行う（予行演習）
5. Release に zip が付いていることを確かめる
6. Milestone をクローズし、ロードマップのチェックを更新する

## 9. Milestone とバージョン

詳しくは [ADR-015](adr/015-versioning.md)。リリースを始める時期は [ADR-022](adr/022-release-from-mvp.md)。

| Milestone | バージョン |
|---|---|
| M0 土台 | v0.1.0（欠番。リリースしない） |
| M1 Vulkan 初期化 | v0.2.0（欠番。リリースしない） |
| M2 メッシュ表示 | v0.3.0（欠番。リリースしない） |
| M3 読込形式の拡充 | v0.4.0（欠番。リリースしない） |
| M4 ペイント（MVP） | v0.5.0（最初のリリース） |
| M5 編集機能 | v0.6.0 |
| M6 PBR | v0.7.0 |
| M7 ツールとマテリアル | v0.8.0 |
| M8 使い勝手 | v0.9.0 |
| M9 1.0 仕上げ | v1.0.0-rc.N → v1.0.0 |

- M4 までの開発中のバージョンは `0.1.0` で、M4 のリリースの前に `0.5.0` に上げた（ADR-022）
- Milestone 途中の修正リリースは PATCH を上げる（例：v0.5.1）
- MVP（M4）は 1.0.0 にしない。1.0.0 は requirements.md の「1.0」フェーズをすべて満たし、プロジェクトファイル形式を固定したとき
- 1.0.0 以降は、プロジェクトファイル形式などの非互換で MAJOR、機能追加で MINOR、修正で PATCH を上げる
- バージョンの正は `CMakeLists.txt` の `project(... VERSION)` と `vcpkg.json` の `version`（`X.Y.Z` のみ）。両方をタグと一致させる
- rc の接尾辞（`-rc.N`）は CMake の変数 `PPA3D_VERSION_SUFFIX` で持つ

## 10. Git LFS

画像・テスト用モデルなどのバイナリは Git LFS で管理する（対象は `.gitattributes`）。

- 対象：`*.png`、`*.jpg`、`*.jpeg`、`*.tga`、`*.exr`、`*.hdr`、`*.psd`、`*.ico`、`*.glb`、`*.bin`、`*.obj`、`*.fbx`、`*.blend`
  - `.gltf`・`.mtl` はテキストで小さいので通常の Git で管理する
- `assets/test/` のモデル、描画テストの基準画像も対象。CI の checkout には `lfs: true` を付ける（ci.yml・release.yml とも）
- PR のスクリーンショットは main に入れず、`screenshots` ブランチに置く（3 章、ADR-020）。そこでも PNG は LFS で管理する
- シェーダーの `*.spv` はビルド生成物なのでコミットしない（`.gitignore` 済み）。ビルドすると実行ファイルの隣の `shaders/` にできる
- 新しい PC で clone したら、最初に `git lfs install` を1回実行する（Git for Windows には Git LFS が同梱されている）
- コミット前に `git lfs status` で、バイナリが LFS 管理下にあるか確認する

### 容量と転送量の上限

LFS の使用量は**リポジトリの所有者のアカウント**に計上される。GitHub Actions の checkout による取得も転送量に含まれる。

| 項目 | GitHub Free / Pro の無料枠 |
|---|---|
| ストレージ | 10 GiB |
| 転送量 | 10 GiB / 月（請求サイクルの開始時にリセット） |

- 支払い方法を登録していない場合、転送量を超えるとその月は LFS が使えなくなり、ストレージを超えると新しい LFS ファイルを push できなくなる
- 値は変わることがあるので、最新は [GitHub Docs：Git LFS の課金](https://docs.github.com/billing/managing-billing-for-git-large-file-storage/about-billing-for-git-large-file-storage) で確認する（2026-11 時点の値）
- 使用量は GitHub の Settings → Billing で確認できる
- 転送量を抑えるため、大きなファイル（数十 MB 以上のモデル・HDRI）はテストに必要な最小限にする。CI で LFS の転送量が問題になったら、`actions/cache` で `.git/lfs` をキャッシュする

## 11. GitHub の設定

- CI：`.github/workflows/ci.yml`（PR と main への push でフォーマット・ビルド・テスト）
  - ドキュメントだけの変更（`docs/`、`*.md`、`.claude/`、`.github/ISSUE_TEMPLATE/`）では、ビルド・テスト・clang-tidy を飛ばす。
    判定は `.github/scripts/detect-code-changes.ps1`。ドキュメントとみなすファイルをビルドで使うようにしたら、このスクリプトを直す（ADR-037）
  - 同じ PR に push し直すと、前の実行は止まる（main は止めない）
- マージ方法は squash のみ。マージ後にブランチを自動削除する
- `main` はブランチ保護で直接 push を禁止し、CI（`windows` ジョブ）の成功を必須にする
  - ドキュメントだけの変更でも `windows` ジョブは実行して成功させる（中のステップを飛ばす）。ワークフローの `paths` で飛ばすと必須チェックが待ちのままになる

## 12. Claude Code のスキル

この手順は `.claude/skills/` のスキルとして Claude Code から実行できる。手順を変えるときは、この文書とスキルの両方を更新する。

| スキル | 用途 |
|---|---|
| `git-commit` | 規約に沿ったコミット |
| `github-flow` | Issue → 計画 → 実装 → PR → マージ |
| `github-planning` | Issue・Milestone の作成、リリース |
| `github-repo-setup` | LFS・ラベル・テンプレート・Workflow・ブランチ保護の初期設定 |
