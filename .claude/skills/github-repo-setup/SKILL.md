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
`.github/release.yml`（Workflow ではなく `--generate-notes` の分類設定）
```yaml
changelog:
  categories:
    - title: "⚠️ 破壊的変更"
      labels: ["breaking"]
    - title: "✨ 新機能"
      labels: ["feat"]
    - title: "🐛 バグ修正"
      labels: ["fix"]
    - title: "📝 ドキュメント"
      labels: ["docs"]
    - title: "🔧 その他"
      labels: ["*"]
```

## 5. CI（既存の ci/ci.yml を有効化）
GitHub Actions は `.github/workflows/` の中のファイルしか実行しない。`ci/ci.yml` はこのままでは動かない。
```bash
mkdir -p .github/workflows
git mv ci/ci.yml .github/workflows/ci.yml 2>/dev/null || mv ci/ci.yml .github/workflows/ci.yml
```
- 移動後、両ジョブの `actions/checkout@v7` に `with: { lfs: true }` を追加する（LFS 導入時）。
- 中身（Qt 6.12.1・vcpkg のコミット・`windows-msvc-ci` プリセットで `gpu` 除外）は既存のまま使う。
- `VCPKG_COMMIT` は `vcpkg.json` の `builtin-baseline` と一致させる（変更時は両方更新）。
- M1 以降は、コメントアウトされている Vulkan SDK のインストールを有効にする。
- `ci/` フォルダが空になったら削除してよいか確認する。

## 6. リリース: `.github/workflows/release.yml`
タグ `v*` の push でポータブル zip を作り、GitHub Release に添付する。CMake の install で Qt の DLL・VC++ ランタイム・`licenses/` が揃う前提で、揃っていなければ失敗させる。
```yaml
name: Release
on:
  push:
    tags: ["v*"]
permissions:
  contents: write
jobs:
  release:
    runs-on: windows-latest
    env:
      VCPKG_COMMIT: ba33ef1a2fb3c6519e819cd767bb8fd1677f1323  # ci.yml・vcpkg.json と合わせる
      # vcpkg のバイナリキャッシュ（#4）。x-gha は vcpkg から削除されたため、files プロバイダーの
      # フォルダを actions/cache で保存・復元する。run-vcpkg は、この変数が設定済みなら上書きしない
      VCPKG_CACHE_DIR: ${{ github.workspace }}\.vcpkg-cache
      VCPKG_BINARY_SOURCES: clear;files,${{ github.workspace }}\.vcpkg-cache,readwrite
      PKG: Paint3D
    steps:
      - uses: actions/checkout@v7
        with:
          lfs: true

      - name: Check tag matches project version
        shell: pwsh
        run: |
          $tag = "${{ github.ref_name }}".TrimStart('v')
          $cmake = (Select-String -Path CMakeLists.txt -Pattern 'VERSION\s+(\d+\.\d+\.\d+)' | Select-Object -First 1).Matches[0].Groups[1].Value
          $vcpkg = (Get-Content vcpkg.json -Raw | ConvertFrom-Json).version
          if ($tag -ne $cmake -or $tag -ne $vcpkg) { throw "tag=$tag CMakeLists=$cmake vcpkg.json=$vcpkg が一致しません" }

      - uses: jurplel/install-qt-action@v4
        with:
          version: '6.12.1'
          arch: 'win64_msvc2022_64'
          cache: true
          # Qt 6.11 以降は Windows のリポジトリ構成がコンパイラ別フォルダに変わり、
          # aqtinstall 3.3.0（最新リリース）では Qt 6.12.1 を見つけられない（#1）。
          # 新構成に対応済みの master のコミットに固定する。3.3.0 より新しいリリースが出たら、
          # aqtsource を削除してリリース版に戻すこと。
          aqtsource: 'git+https://github.com/miurahr/aqtinstall.git@4c759852b1108cc801d8e24979136b895b5155d4'
      - name: Set up MSVC
        uses: ./.github/actions/setup-msvc   # vswhere + VsDevCmd.bat（ilammy/msvc-dev-cmd は Node.js 20 のため使わない）
      - uses: lukka/run-vcpkg@v11
        with:
          vcpkgGitCommitId: ${{ env.VCPKG_COMMIT }}
      - name: Restore vcpkg binary cache
        uses: actions/cache@v6
        with:
          path: ${{ env.VCPKG_CACHE_DIR }}
          # 依存（vcpkg.json・vcpkg のコミット・triplet の設定）が同じ間は同じキャッシュを使う。
          # 依存が変わったら古いキャッシュを復元し、変わったポートだけを再ビルドして新しいキーで保存する
          key: vcpkg-x64-windows-static-md-${{ env.VCPKG_COMMIT }}-${{ hashFiles('vcpkg.json', 'cmake/vcpkg-triplets/**') }}
          restore-keys: |
            vcpkg-x64-windows-static-md-${{ env.VCPKG_COMMIT }}-
            vcpkg-x64-windows-static-md-
      - name: Prepare vcpkg binary cache folder
        shell: pwsh
        run: New-Item -ItemType Directory -Force -Path $env:VCPKG_CACHE_DIR | Out-Null
      # M1 以降: Vulkan SDK（glslc）のインストールを ci.yml と同様に追加する

      - name: Build release
        run: |
          cmake --preset windows-msvc-release
          cmake --build --preset windows-msvc-release
          cmake --install build/windows-msvc-release --prefix dist/${{ env.PKG }}

      - name: Verify package
        shell: pwsh
        run: |
          $root = "dist/$env:PKG"
          $must = @('Paint3D.exe', 'Qt6Core.dll', 'Qt6Widgets.dll', 'vcruntime140.dll')
          foreach ($f in $must) {
            if (-not (Get-ChildItem $root -Recurse -Filter $f)) { throw "$f が配布物にありません" }
          }
          if (-not (Test-Path "$root/licenses")) { throw "licenses/ が配布物にありません" }
          if (Get-ChildItem $root -Recurse -Filter 'vulkan-1.dll') { throw "vulkan-1.dll を同梱してはいけません" }

      - name: Zip
        shell: pwsh
        run: Compress-Archive -Path "dist/$env:PKG" -DestinationPath "dist/$env:PKG-${{ github.ref_name }}-windows-x64.zip"

      - name: Create release
        env:
          GH_TOKEN: ${{ github.token }}
        run: gh release create "${{ github.ref_name }}" "dist/${{ env.PKG }}-${{ github.ref_name }}-windows-x64.zip" --title "${{ github.ref_name }}" --generate-notes
```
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
