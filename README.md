# screenshots

PR に載せるスクリーンショットだけを置くブランチ（main の `docs/adr/020-pr-screenshots-branch.md`）。

- main とは履歴を共有しない（orphan）。main へマージせず、削除もしない
- 置き方は `issue-<番号>/<名前>.png`。画像は Git LFS で管理する
- 追加は main の `tools/screenshots/publish-screenshots.ps1` で行う
- PR 本文からはコミットの SHA を含む URL で参照するので、ファイルを消したり履歴を書き換えたりしない
