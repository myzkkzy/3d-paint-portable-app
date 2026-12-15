---
name: git-commit
description: Use when committing changes in this repository: format, review the diff, split into logical commits, and write Conventional Commits messages scoped by module and linked to GitHub issues.
---

# git-commit: コミット規約に沿ったコミット

規約の正は `CLAUDE.md` と `docs/development-workflow.md`。このスキルはその手順化であり、食い違う場合は docs を優先する。

## 前提ルール
- `main` には直接コミットしない。`main` にいる場合は作業ブランチを作ってから（github-flow スキル参照）。
- 1コミット = 1つの論理的な変更。無関係な変更が混ざっていたら分割する。

## 手順
1. 状態確認
   ```bash
   git branch --show-current
   git status
   git diff
   git diff --staged
   ```
2. ブランチ名から issue 番号を取得（例 `feat/12-swapchain-resize` → `#12`）。
3. 変更したファイルを整形する。ツールは `CLAUDE.local.md` の「開発ツール」のパスで実行する（CI と同じ版。ADR-067）。
   ```powershell
   & <clang-format> -i <変更した .h / .cpp>                          # C++
   & <cmakefmt> -i --required-version 2.4.0 <変更した CMake のファイル>  # CMakeLists.txt・*.cmake
   ```
4. 変更を論理単位に分け、`git add <files>`（必要なら `git add -p`）でステージ。次は絶対にコミットしない:
   - `CLAUDE.local.md`、`settings.ini`、`*.rdc`、`build/` `out/` `dist/` `vcpkg_installed/`
   - 端末固有のパスや環境変数の値（Git 管理下のどのファイルにも書かない）
   - LFS 管理外のバイナリ（画像・テスト用モデル等）。見つけたら警告する
5. 以下の形式でメッセージを作成してコミット。

## メッセージ形式
```
<type>(<scope>): <要約>

<本文: なぜ変更したか（任意）>

Refs #<issue番号>
```

### type（docs/development-workflow.md の定義）
`feat` / `fix` / `refactor` / `perf` / `test` / `docs` / `build` / `ci` / `chore`
- clang-format だけの整形は `style` ではなく `chore` を使う。

### scope = モジュール名
`app` `viewport` `render` `rhi` `vulkan`（src/rhi/vulkan）`core` `io` `shaders` `tests`
モジュールにまたがらない変更は `build` `ci` `docs` `adr` なども可。不要なら省略。

### ルール
- type / scope は英語、要約は日本語で 50 字程度、文末に句点を付けない。
- 破壊的変更（プロジェクトファイル形式・settings.ini の非互換など）は `feat(io)!: ...` とし、本文に `BREAKING CHANGE: 説明` を書く。
- フッターは `Refs #12`。issue のクローズは PR 本文の `Closes #12` で行う。

### 例
```
feat(rhi): swapchain の再作成に対応

ウィンドウのリサイズ・最小化からの復帰で VK_ERROR_OUT_OF_DATE_KHR を
受けたときに破綻していたため。

Refs #12
```

## コミット後
- `git log --oneline -5` で結果を表示し、ユーザーに報告する。
- push はユーザーの指示があるか、github-flow の PR 作成手順の中で行う。
