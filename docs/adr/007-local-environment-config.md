# ADR-007: 端末固有の値は Git 管理外の CLAUDE.local.md に置く

- 状態：承認
- 日付：2026-11-28

## 背景

Qt や Vulkan SDK のインストール先など、開発者の端末に固有の値をドキュメントに載せたくない。
一方で、Claude Code がビルド時にそれらのパスを知っている必要がある。

## 決定

- Git 管理下のファイル（docs、README、CLAUDE.md）には、**ソフトウェアのバージョンだけ**を書く
- 端末固有の値は、プロジェクト直下の **`CLAUDE.local.md`** に書く
  - `.gitignore` で Git 管理から外す
  - Claude Code はプロジェクトの `CLAUDE.md` に続けて `CLAUDE.local.md` を自動で読み込む
- 雛形 `CLAUDE.local.md.example` を Git 管理し、新しい端末ではこれをコピーして記入する
- CMake はパスを直接持たず、環境変数経由で参照する（`CMakePresets.json`）
  - Qt のパスはシステムに設定せず、ビルド前に `CLAUDE.local.md` の値でそのシェルだけに一時的に設定する
  - その他の環境変数はシステムに設定済みのものを使い、値は Claude Code が実行時に確認する
- MSVC の環境は、`CLAUDE.local.md` に記載した Developer Command Prompt / Developer PowerShell のスクリプトで読み込む

## 結果

- 良い点：リポジトリを公開しても個人の環境情報が漏れない。端末ごとの違いを1ファイルにまとめられる
- 悪い点：新しい端末では `CLAUDE.local.md` を手で作る必要がある
- 補足：git worktree を使う場合、`CLAUDE.local.md` は作成した worktree にしか存在しない
