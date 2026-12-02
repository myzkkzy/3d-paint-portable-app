---
name: github-planning
description: Use when creating or organizing GitHub issues and milestones for this repository based on docs/roadmap.md, or completing a milestone and publishing a release with gh CLI.
---

# github-planning: Issue / Milestone / Release 管理

`gh` CLI を使う。最初に `gh auth status` と `gh repo view` で対象リポジトリを確認する。
ラベル・テンプレート・Workflow が未整備なら、先に github-repo-setup スキルを使うよう提案する。
issue 作成・タグ push・リリース公開は外部に影響するので、内容を提示してユーザーの確認を得てから実行する。

## A. Milestone（docs/roadmap.md に対応）
- 1 milestone = roadmap の 1 マイルストーン。タイトルは roadmap の見出しのまま（例 `M0 土台`、`M1 Vulkan 初期化`）。
- 説明には roadmap の「完了条件」を書く。期日は任意。
- M1a / M1b / M1c のような小区分は milestone にせず、issue の単位として扱う。
```bash
gh api repos/{owner}/{repo}/milestones -f title="M0 土台" -f description="zip を任意のフォルダに展開して起動できる"
gh api repos/{owner}/{repo}/milestones --jq '.[] | "\(.number) \(.title) open:\(.open_issues) closed:\(.closed_issues)"'
```

### milestone とバージョンの対応（SemVer）
- 正は docs/adr/015-versioning.md と docs/development-workflow.md 9 章。
- milestone の完了ごとに MINOR を上げてリリースする: M0 → `v0.1.0`、M1 → `v0.2.0`、… M4（MVP）→ `v0.5.0`、… M8 → `v0.9.0`。
- M9（1.0 仕上げ）は `v1.0.0-rc.1`、`rc.2`… を出し、基準のオンボード GPU の PC で確認できたら `v1.0.0`。MVP を 1.0.0 にしない。
- rc の接尾辞は CMake の `PPA3D_VERSION_SUFFIX` で持つ（`CMakeLists.txt` と `vcpkg.json` には `X.Y.Z` だけを書く）。
- milestone 途中の修正リリースは PATCH（`v0.1.1`）。
- 1.0.0 以降は、プロジェクトファイル形式などの非互換で MAJOR を上げる。
- Issue はその milestone に入るときに作る（先の milestone は roadmap.md の項目のまま置いておく）。
- バージョンの正は `CMakeLists.txt` の `project(... VERSION)` と `vcpkg.json` の `version`。両方をタグと一致させる。

## B. Issue 作成
- 粒度: Claude Code に1回で任せられる大きさ（目安: 差分数百行以内）。大きければ分割する。
- 本文は docs/development-workflow.md の形式:
```markdown
## 目的
（何を実現するか、1〜2文）

## 受け入れ条件
- [ ] 〜できる
- [ ] Validation Layer の警告ゼロ   ← 描画に関わる場合

## 触る範囲
src/rhi/vulkan/, shaders/

## 参考
docs/architecture.md の該当節、関連 ADR
```
- ラベル: 種類（`feat` / `fix` / `refactor` / `docs` / `infra`）1つ + モジュール（`app` `viewport` `render` `rhi` `core` `io` `shaders`）+ 必要なら `priority: high` / `blocked`。
- milestone は必ず割り当てる。
```bash
gh issue create --title "swapchain の再作成に対応する" \
  --label "feat" --label "rhi" --milestone "M1 Vulkan 初期化" \
  --body-file <本文ファイル>
```
- roadmap のチェック項目から issue を起こすときは、1 項目 = 1 issue を基本とし、issue 番号を roadmap に書き戻すか確認する。
- 整理: `gh issue list --milestone "M0 土台"`、未割当は `gh issue list --search "no:milestone"`、ラベルなしは `gh issue list --search "no:label"`

## C. Milestone 完了とリリース
1. 残 issue 確認: `gh issue list --milestone "<名前>" --state open`。残りを次の milestone へ移すかユーザーに確認。
2. roadmap の「完了条件」を満たしているかユーザーと確認する。
3. main の CI が成功していることを確認: `gh run list --branch main --limit 3`
4. マージ済み PR に種類ラベルが付いているか確認（リリースノートの分類に使われる）:
   `gh pr list --state merged --search "milestone:\"<名前>\" no:label"`
5. バージョン更新: `CMakeLists.txt` と `vcpkg.json` のバージョンが違えば、github-flow で PR（`chore(build): バージョンを 0.2.0 に更新`、ラベル `infra`）を作ってマージする。
6. タグを打って push:
```bash
git switch main && git pull
git tag -a v0.1.0 -m "v0.1.0 (M0 土台)"
git push origin v0.1.0
```
7. `.github/workflows/release.yml` がタグ push で zip をビルドし Release を作る。`gh run watch` で完了を待ち、
   `gh release view v0.1.0` で `3DPPA-v0.1.0-windows-x64.zip` が添付されているか確認。
   タイトルを合わせる: `gh release edit v0.1.0 --title "v0.1.0 — M0 土台"`
   - 失敗時は `gh run view --log-failed`。タグの付け直し（削除して再 push）はユーザーの承認を得てから。
   - 必要ならリリースノート冒頭に、ハイライトと動作要件（Windows 10/11 x64、Vulkan 1.3 対応 GPU）を追記する提案をする。
8. 配布物の確認（docs/development-workflow.md「リリース」）: 別 PC（できればオンボード GPU 機）で zip を展開・起動できるか、ユーザーに確認を依頼する。
9. milestone をクローズし、roadmap.md のチェックを更新する PR を提案する。
```bash
gh api -X PATCH repos/{owner}/{repo}/milestones/<number> -f state=closed
```
