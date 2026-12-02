# ADR-018: 製品名を「3D Paint Portable App（3DPPA）」とし、コードの接頭辞は ppa3d にする

- 状態：承認
- 日付：2026-12-02

## 背景

成果物の名前は仮に `Paint3D` としていた（exe・配布フォルダ・zip・ログファイル・`kAppName`）。
コードの接頭辞も、そこから取った `p3d`（名前空間 `p3d::`、CMake のターゲット `p3d_*`、変数・マクロ `P3D_*`）だった。

- `Paint3D` は Microsoft のアプリ「Paint 3D」と紛らわしい
- リポジトリ名は `3d-paint-portable-app` で、成果物の名前と揃っていない

そこで、成果物の名前をリポジトリ名に合わせ、接頭辞もそれに揃える（#57）。

## 決定

### 名前の使い分け

| 用途 | 名前 | 例 |
|---|---|---|
| 表示名（人が読む） | `3D Paint Portable App` | ウィンドウのタイトル、About、ログの起動行、Vulkan の `pApplicationName`（`core::kAppName`） |
| ファイル名 | `3DPPA`（頭字語） | `3DPPA.exe`、配布フォルダ `dist/3DPPA/`、`3DPPA-vX.Y.Z-windows-x64.zip`、CI の成果物 `3DPPA-windows-x64-portable`、`logs/3DPPA.log`、CMake の `project(3DPPA)` |
| vcpkg のマニフェスト名 | `3dppa` | `vcpkg.json` の `name`（小文字・数字・ハイフンだけが使える） |

- 表示名は長くても読めることを優先し、ファイル名は短く打ちやすいことを優先する

### コードの接頭辞は `ppa3d`

| 対象 | 書き方 | 例 |
|---|---|---|
| C++ の名前空間 | `ppa3d::` | `ppa3d::core`、`ppa3d::rhi::vk` |
| CMake のターゲット・関数・内部変数 | `ppa3d_` | `ppa3d_core`、`ppa3d_add_shaders`、`_ppa3d_copyrights` |
| CMake のエイリアスターゲット | `ppa3d::` | `ppa3d::core` |
| CMake のオプション・キャッシュ変数、プリプロセッサのマクロ、GLSL のインクルードガード、CI の環境変数 | `PPA3D_` | `PPA3D_BUILD_TESTS`、`PPA3D_SHADER_DIR`、`PPA3D_COLOR_GLSL`、`PPA3D_VCVARS_VER` |
| CMake のモジュール（ファイル名） | `Ppa3d` | `cmake/Ppa3dShaders.cmake` |

**ファイル名と同じ `3dppa` にしないのは、C++ の制約による。**

- C++ の識別子は数字で始められない（英字かアンダースコアで始まる必要がある）。
  `namespace 3dppa` も `#define 3DPPA_...` もコンパイルエラーになる
- 先頭にアンダースコアを付けて逃がす方法（`_3dppa`）は使えない。
  グローバル名前空間で `_` から始まる名前は処理系の予約で、最上位の名前空間 `_3dppa` はこれに当たる
- そこで頭字語の数字部分 `3d` を後ろに回し、`ppa`（Paint Portable App）＋`3d` の `ppa3d` にした。
  頭字語の文字はそのまま使うので、ファイル名の `3DPPA` と対応が分かる
- CMake の変数やターゲット名は数字で始めても動くが、C++ と揃えるために同じ `ppa3d` を使う

### 既存の ADR との関係

- ADR-015（`P3D_VERSION_SUFFIX`）、ADR-016（`p3d_core`、`logs/paint3d.log`）などの既存 ADR は書き換えない。
  これらに出てくる旧名は、この ADR の対応で読み替える（`P3D_` → `PPA3D_`、`p3d` → `ppa3d`、`Paint3D` / `paint3d` → `3DPPA`）
- ADR-014 のプロジェクトファイルの拡張子（仮：`.p3d`）は、プロジェクトファイルを実装するときに決める

## 検討した選択肢

- 名前
  - **表示名は長く、ファイル名は 3DPPA（採用）**：読める名前と短いファイル名を両立する
  - すべて `3DPaintPortableApp`：意味は伝わるが、exe 名・zip 名が長い
  - すべて `3DPPA`：短いが、初めて見る人に意味が伝わりにくい
- 接頭辞
  - **`ppa3d`（採用）**：C++ の識別子として使え、頭字語との対応も分かる
  - `p3d` のまま：差分は小さいが、新しい名前との対応が分からない
  - `tdppa`（3 を three の t に）など：規則を覚える必要があり、読みにくい
  - `_3dppa`：処理系の予約名に触れるおそれがあり、使えない

## 結果

- 良い点
  - 成果物・リポジトリ・コードの名前が揃い、Microsoft の Paint 3D と区別できる
  - 接頭辞が C++ の識別子の規則に沿い、名前空間・マクロ・CMake で同じ綴りを使える
- 悪い点
  - ほぼすべてのファイルに触る、大きな差分になる
  - ファイル名（`3DPPA`）と接頭辞（`ppa3d`）で並びが逆になるので、初めて見る人は戸惑う。この ADR と CLAUDE.md で理由を示す
  - まだリリースしていないので、利用者への影響は無い（設定ファイル `settings.ini` は名前が変わらない）
