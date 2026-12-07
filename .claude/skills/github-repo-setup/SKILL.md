---
name: github-repo-setup
description: Use when setting up this repository on GitHub or adding missing infrastructure: Git LFS, labels, issue/PR templates, release-note config, CI and release workflows, merge settings, branch protection.
---

# github-repo-setup: リポジトリの初期整備

前提は CLAUDE.md（MSVC 2022 / C++20 / CMake プリセット / vcpkg / Qt 6.12.1 / Vulkan SDK / GoogleTest、Windows x64 のポータブル zip）。
既存のファイル（`.clang-format`、`.clang-tidy`、`.gitignore`、`CMakePresets.json`、`CMakeLists.txt`、`ci/ci.yml`）は**上書きしない**。必要な変更は差分として提示する。
リポジトリ設定を変更する操作なので、各セクションの実行前に内容を提示してユーザーの確認を取る。整備済みの項目はスキップする。

## 0. 現状確認
```bash
gh auth status
gh repo view --json nameWithOwner,visibility,defaultBranchRef
git status --short
git log --oneline -5
ls -a .github .claude 2>/dev/null
gh label list
```
- main にまだ土台（CMake・docs・CLAUDE.md 等）がコミットされていない場合は、ブランチ保護を有効にする前に、ユーザーの承認を得て最初のまとまったコミットを main に入れてよい（以後は github-flow）。
- `.claude/skills/` はコミット対象。

## 1. Git LFS（バイナリを最初にコミットする前に）
```bash
git lfs install
git lfs track "*.png" "*.jpg" "*.jpeg" "*.tga" "*.exr" "*.hdr" "*.psd" "*.ico" \
              "*.glb" "*.gltf.bin" "*.bin" "*.obj" "*.fbx" "*.blend"
git add .gitattributes
```
- `assets/test/` のテスト用モデルも対象。CI の checkout には `lfs: true` が必要になる（手順 5）。
- `*.spv` はビルド生成物なのでコミットしない（.gitignore に無ければ追加を提案）。
- すでにバイナリが履歴にある場合の `git lfs migrate import` は履歴を書き換える。影響を説明し、明示的な承認がある場合のみ実行する。
- LFS には容量・転送量の上限があり、CI の checkout も転送量を消費することを伝える。

## 2. ラベル（docs/development-workflow.md の体系）
```bash
# 種類
gh label create "feat"     --color a2eeef --force
gh label create "fix"      --color d73a4a --force
gh label create "refactor" --color cfd3d7 --force
gh label create "docs"     --color 0075ca --force
gh label create "infra"    --color ededed --force   # build / ci / chore
# モジュール
for m in app viewport render rhi core io shaders; do gh label create "$m" --color c5def5 --force; done
# 状態・優先度
gh label create "breaking"       --color 5319e7 --force
gh label create "blocked"        --color 000000 --force
gh label create "priority: high" --color b60205 --force
```
GitHub 既定のラベル（bug, enhancement 等）を削除するかはユーザーに確認する。

## 3. テンプレート
### `.github/ISSUE_TEMPLATE/task.md`（docs の Issue 形式）
```markdown
---
name: タスク
about: 機能追加・修正・リファクタリング
---
## 目的
（何を実現するか、1〜2文）

## 受け入れ条件
- [ ]
- [ ] Validation Layer の警告ゼロ（描画に関わる場合）

## 触る範囲

## 参考
（docs/architecture.md の該当節、関連 ADR）
```
### `.github/ISSUE_TEMPLATE/bug_report.md`
```markdown
---
name: バグ報告
about: 不具合の報告
labels: "fix"
---
## 再現手順
1.
## 期待する動作
## 実際の動作
## 環境
- OS:
- GPU / ドライバのバージョン:
- アプリのバージョン:
- 入力デバイス（マウス / ペンタブの機種）:
## ログ・スクリーンショット
（Validation Layer のメッセージがあれば貼る）
```
### `.github/pull_request_template.md`（CLAUDE.md の完了条件）
```markdown
## 概要

Closes #

## 変更内容

## 完了条件
- [ ] Debug ビルドが警告なしで通る
- [ ] `ctest` がすべて通る（`gpu` ラベル含む）
- [ ] clang-format 適用済み、clang-tidy の新規警告なし
- [ ] 描画に関わる変更は、Validation Layer のエラー・警告ゼロ
- [ ] 依存方向を守っている
- [ ] 必要に応じて docs / ADR を更新した
- [ ] バイナリは LFS 管理下にある

## スクリーンショット
<!-- 描画・UI の変更は必須 -->
```

## 4. リリースノート設定（CHANGELOG 代わり）
`.github/release.yml`（Workflow ではなく `gh release create --generate-notes` の分類設定）。
PR の種類ラベル（breaking / feat / fix / refactor / docs、その他は「ビルド・CI・その他」）で分類する。整備済みなら内容だけ確認する。

## 5. CI（既存の ci/ci.yml を有効化）
GitHub Actions は `.github/workflows/` の中のファイルしか実行しない。`ci/ci.yml` はこのままでは動かない。
```bash
mkdir -p .github/workflows
git mv ci/ci.yml .github/workflows/ci.yml 2>/dev/null || mv ci/ci.yml .github/workflows/ci.yml
```
- 移動後、両ジョブの `actions/checkout@v7` に `with: { lfs: true }` を追加する（LFS 導入時）。
- 中身（Qt 6.12.1・vcpkg のコミット・`windows-msvc-ci` プリセットで `gpu` 除外）は既存のまま使う。
- Qt・MSVC・vcpkg・vcpkg キャッシュの準備は共通アクション `.github/actions/setup-build-env` にまとまっている。vcpkg のコミットは `vcpkg.json` の `builtin-baseline` から読むので、ワークフロー側には書かない。
- M1 以降は、コメントアウトされている Vulkan SDK のインストールを有効にする。
- `ci/` フォルダが空になったら削除してよいか確認する。

## 6. リリース: `.github/workflows/release.yml`
整備済み（#15）。中身はファイルを正とし、ここには要点だけを書く。
- トリガー：タグ `v*` の push で Release を作る。`release.yml`・`.github/scripts/`・`.github/actions/`・`packaging/` を変更した PR と手動実行（workflow_dispatch）では、Release を作らずに zip の作成・検証と別のランナーでの起動（`smoke-test-package.ps1`。ADR-051）まで行い、zip を成果物として残す（予行演習）
- `.github/scripts/check-version.ps1`：`CMakeLists.txt` の `project(VERSION)`・`PPA3D_VERSION_SUFFIX` と `vcpkg.json` の `version`、タグ（`vX.Y.Z` / `vX.Y.Z-rc.N`）の一致を確認する（ADR-015）。ci.yml でも毎回実行する
- `.github/scripts/verify-package.ps1`：`cmake --install` の出力に exe・Qt の DLL・`qwindows.dll`・VC++ ランタイム・`licenses/` があり、`vulkan-1.dll`・`settings.ini`・Debug 版 Qt DLL が無いことを確認する。ci.yml の package ジョブでも実行する
- zip は `3DPPA-vX.Y.Z-windows-x64.zip`（中に `3DPPA/` フォルダ1つ）。`-rc.N` のタグは prerelease として公開する
- M1 以降は、Vulkan SDK（glslc）のインストールを ci.yml と同様に追加する
- Verify で落ちた場合は、Workflow ではなく CMake の install ルール（windeployqt / VC++ ランタイム / licenses のコピー）側を直す。ローカルの `cmake --install` と CI の結果を一致させるため。
- `licenses/README.txt` の TODO（ライセンス全文・依存ライブラリのライセンス）が残っていれば、初回リリース前に対応するよう伝える。

## 7. マージ設定
```bash
gh repo edit --enable-squash-merge --enable-merge-commit=false --enable-rebase-merge=false --delete-branch-on-merge
gh api -X PATCH repos/{owner}/{repo} -f squash_merge_commit_title=PR_TITLE -f squash_merge_commit_message=PR_BODY
```

## 8. ブランチ保護（最後に行う）
- 前提: 手順 1〜6 が main に入り、CI が一度動いていること（必須チェック名を確定させるため）。
- 必須チェック名は ci.yml のジョブ名 `windows`（`gh pr checks <PR番号>` で確認）。
- 無料プランの非公開リポジトリでは使えない。エラー（403）ならその旨を伝えてこの手順をスキップし、運用ルールとして「main に直接 push しない」を守る。
```bash
gh api -X PUT repos/{owner}/{repo}/branches/main/protection --input - <<'EOF'
{
  "required_status_checks": { "strict": true, "contexts": ["windows"] },
  "enforce_admins": true,
  "required_pull_request_reviews": { "required_approving_review_count": 0 },
  "restrictions": null,
  "allow_force_pushes": false,
  "allow_deletions": false
}
EOF
```
- `required_approving_review_count: 0` は「承認は不要だが PR は必須」（一人開発向け）。
- `enforce_admins: true` で管理者も回避できない。緊急時に回避したい場合は false を選べることを伝える。

## 9. 将来の拡張（macOS / Linux 対応時）
roadmap の「その後」に該当。着手時は ADR を追加し、CI / Release に OS ごとのジョブとプリセットを足す。
macOS は MoltenVK 同梱とコード署名・公証、Linux は AppImage が論点になる。

## 10. 完了報告
実施した項目・スキップした項目と理由・ユーザーが手動で行うことを一覧で報告する。
