# CLAUDE.md

このファイルは Claude Code がこのリポジトリで作業するときのルール。
詳しい設計は `docs/` を参照すること。

## プロジェクト概要

インストール不要（ポータブル）な 3D テクスチャペイントアプリ。3D メッシュの表面に直接描画し、UV テクスチャとして保存する。
名前は「3D Paint Portable App」、ファイル名（exe・配布物・ログ）は `3DPPA`（ADR-018）。

- Qt は **ウィンドウ・UI・入力の管理だけ**に使う
- 描画は **自作 RHI＋Vulkan 1.3** でスクラッチ実装する（QRhi / QVulkanInstance / Qt Quick / Qt 3D は使わない）
- 最初の対象は Windows x64。最低要件は Vulkan 1.3 対応 GPU（オンボード GPU を基準）

参照：`docs/requirements.md`、`docs/architecture.md`、`docs/adr/`、`docs/roadmap.md`、`docs/development-workflow.md`

## 開発環境

| 項目 | バージョン |
|---|---|
| コンパイラ | MSVC 2022 x64（v143）。v143 以外では configure がエラーになる（VS 2026 では `VsDevCmd.bat -vcvars_ver=14.44`） |
| C++ | C++20 |
| CMake / Ninja | CMake 3.25 以降 / Ninja |
| Qt | 6.12.1（msvc2022_64） |
| Vulkan SDK | 1.4.357.0 |
| vcpkg | manifest モード（`vcpkg.json`、triplet `x64-windows-static-md`。`cmake/vcpkg-triplets/` のオーバーレイで v143 に固定） |
| clang-format / clang-tidy | 22（CI は 22.1.8。ADR-067） |
| cmakefmt | 2.4.0（CMake のファイルの整形。ADR-067） |

clang-format・clang-tidy・cmakefmt は、`CLAUDE.local.md` の「開発ツール」に書いたパスで実行する（PATH に先に出る Qt Creator 付属のものは版が違う）。

**端末固有の値（インストール先のパスなど）はこのファイルに書かない。**
それらは Git 管理外の `CLAUDE.local.md` に書かれている（Claude Code が CLAUDE.md の後に自動で読み込む）。
雛形は `CLAUDE.local.md.example`。`CLAUDE.local.md` が無い場合は、作業前にユーザーに作成を依頼すること。
IDE 用のユーザープリセットも同じく Git 管理外の `CMakeUserPresets.json` に書く（雛形は `CMakeUserPresets.example.json`。手順は `docs/development-workflow.md`）。

システムに設定済みの環境変数（`CMakePresets.json` が `$env{...}` で参照するもの）は、必要なときに実行時に値を確認する。ドキュメントには書かない。

## ビルド・テスト

ビルドの前に、同じシェルで次の2つを行う（`<...>` は `CLAUDE.local.md` の値に置き換える）。

1. MSVC の環境を読み込む（Developer Command Prompt のスクリプト）
2. Qt のパスを、そのシェルの中だけで一時的に指定する

```bat
call "<VsDevCmd.bat のパス>" -arch=x64 -host_arch=x64
set "QT_ROOT_DIR=<Qt 6.12.1 msvc2022_64 のパス>"

cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug

rem ポータブル版の作成（dist/ に Qt の DLL ごと配置）
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix dist/3DPPA
```

## ディレクトリと依存方向

```
src/app       Qt UI           → すべてに依存可
src/viewport  ネイティブ窓     → render, rhi, Qt（Vulkan ヘッダ禁止）
src/render    レンダラー       → rhi, core（Qt・Vulkan ヘッダ禁止）
src/rhi       RHI 抽象         → core（Qt・Vulkan ヘッダ禁止）
src/rhi/vulkan Vulkan 実装     → rhi, volk, VMA（Qt 禁止）
src/core      ドメイン         → 標準ライブラリ, glm のみ（例外：ログの窓口 Log.cpp だけが spdlog、タンジェントの計算 Tangents.cpp だけが mikktspace を使う。ADR-016、ADR-034）
src/io        読み書き         → core, assimp, stb, libpng, kubazip, nlohmann-json（Qt・Vulkan 禁止）
shaders/      GLSL（glslc で SPIR-V に変換）
tests/        GoogleTest
third_party/  vcpkg にない依存（原則使わない。追加時は ADR を書く）
```

**依存方向を破る変更はしないこと。** 必要に見える場合は実装前に相談する。

## コーディング規約

- フォーマットは `.clang-format`（4 スペース、100 桁）。編集後は clang-format を適用する（CI と同じ **clang-format 22**。版が違うと整形が変わる）
- CMake のファイル（`CMakeLists.txt`・`*.cmake`）は `.cmakefmt.yaml` に従い、編集後は cmakefmt を適用する
- 命名（`.clang-tidy` に準拠）
  - 型：`CamelCase`
  - 関数：`camelCase`
  - 変数：`lower_case`
  - constexpr の定数：`k` 接頭辞＋CamelCase（例：`kAppName`）
  - private メンバ：`m_` 接頭辞＋camelBack（例：`m_swapchain`）
- 名前空間：`ppa3d::core`、`ppa3d::io`、`ppa3d::rhi`、`ppa3d::rhi::vk`、`ppa3d::render`、`ppa3d::app`
- 接頭辞は `ppa3d`（CMake のターゲット・関数は `ppa3d_`、マクロ・CMake のオプションは `PPA3D_`）。
  C++ の識別子は数字で始められないので、ファイル名の `3DPPA` とは並びが逆になる（ADR-018）
- ヘッダは `#pragma once`
- 所有権は `std::unique_ptr` / 値で表す。`new` / `delete` を直接書かない
  - 例外：親を渡して Qt の親子関係に所有させる QObject（`new QLabel(text, this)` など）は `new` で作ってよい
- Vulkan のハンドルは RAII で包み、破棄順序を明示する
- エラー：初期化失敗など回復不能なものは例外、フレーム中の処理は戻り値で扱う
- ログは `core/Log.h` の `core::log::info("分類", "書式 {}", 値)` などで出す（ADR-016）。`qDebug` や spdlog を直接使わない。ログは英語で書く
- ソースは UTF-8（`/utf-8` でビルド）。コメントは日本語でよい
- UI に表示する文字列はすべて `tr()` で書き、元の文字列は英語にする（ADR-011）。core / io / render からはエラーコードで返し、app で文字列にする

## Vulkan の規約

- `VK_API_VERSION_1_3` を要求する。dynamic rendering と synchronization2 を使い、RenderPass オブジェクトは使わない
- 関数は volk 経由（`VK_NO_PROTOTYPES`）。`vulkan-1.lib` はリンクしない
- GPU メモリは VMA で確保する
- Debug ビルドでは Validation Layer と debug utils を必ず有効にし、作成した Vulkan オブジェクトには名前を付ける
- コンピュートシェーダーに頼らない（オンボード GPU 対策）。GPU からの同期読み戻しを避ける
- RHI は先に作り込まない。Vulkan で直接書いてから共通部分を `src/rhi/` に切り出す

## 作業の進め方

1. 作業前に関連する `docs/` と ADR を読む
2. 大きな変更・設計判断を含む変更は、実装前に計画を提示して確認をとる
3. 設計判断をしたら `docs/adr/` に ADR を追加する（既存 ADR は書き換えず、置換する）
4. コミットは Conventional Commits：`feat(rhi): ...`、`fix(render): ...`

## 完了条件（作業終了前に必ず確認して報告する）

- [ ] Debug ビルドが警告なしで通る
- [ ] `ctest` がすべて通る（GPU が必要なテストは `gpu` ラベル）
- [ ] clang-format・cmakefmt 適用済み、clang-tidy の新規警告なし
- [ ] 描画に関わる変更は、Debug 実行で Validation Layer のエラー・警告ゼロ
- [ ] 依存方向を守っている
- [ ] 必要に応じて docs / ADR を更新した

## やってはいけないこと

- Qt を静的リンクする、Qt の GPL 専用モジュールを使う（LGPL v3・動的リンクを維持する）
- Autodesk FBX SDK など、再配布に制約のあるライブラリを追加する
- レジストリやユーザープロファイルに書き込む（設定は exe の隣の `settings.ini`）
- `vulkan-1.dll` を配布物に同梱する
- 端末固有のパスや環境変数の値を、Git 管理下のファイル（docs、CLAUDE.md、CMake ファイルなど）に書く
- vcpkg 以外の方法でライブラリを追加する（Qt と Vulkan SDK を除く）
