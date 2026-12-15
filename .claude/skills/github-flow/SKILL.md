---
name: github-flow
description: Use when starting work on a GitHub issue, planning and implementing it, opening a pull request, or merging and cleaning up a branch in this repository (GitHub Flow, squash merge).
---

# github-flow: issue → 計画 → 実装 → PR → マージ

流れの正は `docs/development-workflow.md`、完了条件の正は `CLAUDE.md`。
`main` は常にビルドが通る状態を保ち、直接 push しない。1 Issue = 1 ブランチ = 1 PR。

## 1. 作業開始
1. issue を確認: `gh issue view <番号>`（目的・受け入れ条件・触る範囲・参考）。issue が無ければ github-planning スキルで先に作る。
2. issue の「参考」に挙がった `docs/` と ADR を読む。
3. ブランチ作成:
```bash
git switch main && git pull
git switch -c <type>/<issue番号>-<短い英語の説明>
# type: feat / fix / refactor / docs
# 例: feat/12-swapchain-resize
```
4. `gh issue edit <番号> --add-assignee @me`

## 2. 計画（実装前）
- 実装方針を提示してユーザーの確認を取る。大きな変更・設計判断を含む変更は必須。
- 依存方向（CLAUDE.md「ディレクトリと依存方向」）を破る必要がありそうなら、実装前に相談する。
- 設計判断を含む場合は `docs/adr/` に ADR を追加する（既存 ADR は書き換えず、置換する）。

## 3. 実装中
- 小さな単位で実装 → ビルド → テストを繰り返す。ビルドは CLAUDE.md の手順（VsDevCmd と `QT_ROOT_DIR` は `CLAUDE.local.md` の値）で行う。
- コミットは git-commit スキルに従う。
- 長引く場合: `git fetch origin && git rebase origin/main`（push 済みなら `git push --force-with-lease`）。
- core / io のロジックを変えたら GoogleTest を追加・更新する。GPU が必要なテストには `gpu` ラベルを付ける。

## 4. 完了条件の確認（PR 前に自分で実行して結果を報告）
CLAUDE.md の完了条件をすべて確認する:
- [ ] `cmake --build --preset windows-msvc-debug` が警告なしで通る（CI は `windows-msvc-ci` で警告をエラーにする）
- [ ] `ctest --preset windows-msvc-debug` がすべて通る（ローカルでは `gpu` ラベルも含む）
- [ ] clang-format・cmakefmt 適用済み（`--dry-run --Werror`・`--check` で差分なし）、clang-tidy の警告なし（Debug ビルド後に `pwsh .github/scripts/run-clang-tidy.ps1 -ClangTidy <clang-tidy>`。CI でも警告で失敗する）。ツールは `CLAUDE.local.md` のパスで実行する（docs/development-workflow.md 5 章）
- [ ] 描画に関わる変更は、Debug 実行で Validation Layer のエラー・警告ゼロ（ログを確認。画面確認が必要ならユーザーに依頼）
- [ ] 依存方向を守っている
- [ ] 設計判断があれば ADR、仕様変更があれば docs を更新した
- [ ] バイナリ（画像・`assets/test/` のモデル等）は LFS 管理下にある（`git lfs status`）

未達の項目があれば PR に進まず、その項目を報告する。

## 5. PR 作成
1. `git push -u origin HEAD`
2. タイトルと本文をユーザーに提示してから作成する。本文は `.github/pull_request_template.md` の構成で書く。
```bash
gh pr create --title "feat(rhi): swapchain の再作成に対応" \
  --label "feat" --label "rhi" --milestone "M1 Vulkan 初期化" \
  --body-file <本文ファイル>
```
- **PR タイトルは Conventional Commits 形式**（squash merge で main のコミットメッセージになる）。
- **issue と同じ種類ラベル・モジュールラベル・milestone を付ける**（リリースノートの分類に使われる）。破壊的変更なら `breaking`。
- 本文に必ず `Closes #<番号>`、完了条件の確認結果、描画・UI の変更ならスクリーンショット。
- スクリーンショットは自分で撮って載せる（ADR-020、`docs/development-workflow.md` 3 章）。ユーザーに添付を頼まない。
  1. `pwsh tools/screenshots/capture-window.ps1 -Exe build/windows-msvc-debug/3DPPA.exe -Out <scratchpad>/<名前>.png [-Arguments '--gpu 0'] [-Width 0 -Height 0]`
     （`$env:QT_ROOT_DIR` を設定しておく。リサイズなどの操作を挟むときは、その場でスクリプトを書く）
  2. 撮った画像を目で確かめる（アプリのウィンドウだけが写っているか。ほかのアプリや個人情報が写っていないか）
  3. `pwsh tools/screenshots/publish-screenshots.ps1 -Issue <番号> -Files "<a.png>,<b.png>" -CoAuthor '<Co-Authored-By に使う名前とメール>'`
  4. 出力された Markdown を本文の「スクリーンショット」に貼る。PR 作成後に撮った場合は `gh pr edit <番号> --body-file` で差し替える

## 6. レビューと CI
- `gh pr checks --watch` で CI を待つ。失敗したら `gh run view --log-failed` で原因を調べて修正する。
- Claude レビュー: `gh pr diff` で差分全体を見直し、依存方向・所有権（unique_ptr / RAII）・Vulkan オブジェクトの破棄順序・同期・命名規約の観点で指摘を報告する。
- 人の最終確認を待つ。

## 7. マージと後片付け
マージはユーザーの確認を得てから実行する。
```bash
gh pr merge --squash --delete-branch
git switch main && git pull
git branch -d <ブランチ名> 2>/dev/null || true
git fetch --prune
```
- issue が自動クローズされたか確認: `gh issue view <番号> --json state`
- 作業中に繰り返し指摘したこと・新しい規約があれば、CLAUDE.md への追記を提案する。
- milestone の残り issue が 0 になったら、github-planning スキルでの完了処理を提案する。

## 禁止事項
- `main` への直接 push / force push
- 複数 issue を 1 つの PR に混ぜる
- 完了条件を満たさないままのマージ
