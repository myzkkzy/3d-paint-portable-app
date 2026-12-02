# ADR-020: PR のスクリーンショットは orphan ブランチ screenshots に置き、SHA 付きの URL で参照する

- 状態：承認
- 日付：2026-12-02

## 背景

描画・UI を変える PR には、スクリーンショットが必須（`.github/pull_request_template.md`）。
これまでは Claude Code が撮った画像をユーザーに渡し、GitHub の画面で手で添付してもらっていた（#60）。

- gh CLI と GitHub の公開 API には、PR 本文に画像をアップロードする機能が無い。
  ブラウザのドラッグ＆ドロップで使われるアップロードは公開されていない
- 画像（`*.png`）は Git LFS で管理する（`.gitattributes`）。CI は `lfs: true` で checkout するので、
  main に入った画像は CI のたびに LFS の転送量（無料枠 10 GiB / 月）を使う
- リポジトリは公開で、保護しているのは main だけ

## 決定

- **画像は orphan ブランチ `screenshots` にコミットする**
  - main とは履歴を共有しない。main へマージせず、削除もしない
  - 置き方は `issue-<番号>/<名前>.png`。Issue 番号はブランチ名から PR を作る前に分かる
  - ブランチの直下の `.gitattributes` で、main と同じく PNG を LFS に入れる。full clone で取得されるのはポインタだけ
- **PR 本文からは、コミットの SHA を含む URL で参照する**
  - `https://github.com/<owner>/<repo>/raw/<SHA>/issue-<番号>/<名前>.png`。LFS の実体は media.githubusercontent.com にリダイレクトされる
  - ブランチ名ではなく SHA に固定する。後で同じ名前の画像を差し替えても、過去の PR の表示は変わらない
  - 相対パスは PR 本文では表示されないので使えない
- **撮影と公開はスクリプトで行う**（`tools/screenshots/`）
  - `capture-window.ps1`：アプリを起動し、そのウィンドウだけを撮る（影を除いた枠。ほかのウィンドウやデスクトップを写さない）
  - `publish-screenshots.ps1`：一時フォルダの git worktree で `screenshots` に commit・push し、PR 本文に貼る Markdown を出力する。
    今の作業ツリーとブランチは変えない。初回はブランチ（`.gitattributes`・`README.md`）も作る
- 写すのはアプリのウィンドウだけにする。公開リポジトリなので、個人情報・ほかのアプリ・デスクトップを写さない

## 検討した選択肢

| 置き場所 | 評価 |
|---|---|
| **orphan ブランチ `screenshots`（採用）** | main・作業ブランチ・CI の checkout に画像が入らない。GitHub だけで完結する |
| 作業ブランチにコミットする | 手軽だが、squash マージで main に入り、CI の checkout と clone のたびに画像が増えていく |
| 外部ストレージ（S3・R2 など） | 履歴は汚れないが、アカウントと認証情報の管理が増える。このプロジェクトでは使っていない |
| ブラウザで PR の入力欄に貼る | 公開 API が無いので、画面操作に頼ることになり不安定。人の手作業に戻る |

## 結果

- 良い点
  - Claude Code だけで、スクリーンショット付きの PR を作れる
  - main と CI の LFS 転送量に影響しない
- 悪い点
  - `screenshots` ブランチの LFS の容量は減らせない（画像を消しても LFS のストレージは残る）。
    1 枚 1 MB を超えたら警告を出し、ウィンドウを小さくして撮る
  - PR を閲覧するたびに LFS の転送量を少し使う（閲覧は人だけなので小さい）
  - 画像は公開される。マージ前の PR やクローズした PR の画像も残る
