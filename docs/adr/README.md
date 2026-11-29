# ADR（Architecture Decision Records）

設計上の重要な判断を1件1ファイルで記録する。

- ファイル名：`NNN-short-title.md`（連番）
- 状態：`提案` / `承認` / `置換（→ ADR-XXX）` / `廃止`
- 一度承認した ADR は書き換えず、方針を変えるときは新しい ADR を追加して古い方を「置換」にする

| No. | タイトル | 状態 |
|---|---|---|
| [001](001-custom-rhi-vulkan.md) | 自作 RHI＋Vulkan 1.3 バックエンドを採用し、QRhi は使わない | 承認 |
| [002](002-qt-lgpl-dynamic.md) | Qt 6.12.1 を LGPL v3・動的リンクで使用する | 承認 |
| [003](003-model-importers.md) | モデル読込に cgltf / tinyobjloader / ufbx を使う | 置換（→ 006） |
| [004](004-windows-first-vulkan-only.md) | Windows を最初に対応し、Vulkan のみを正式サポートとする | 承認 |
| [005](005-integrated-gpu-baseline.md) | オンボード GPU を動作基準とし、最低要件を Vulkan 1.3 とする | 承認 |
| [006](006-assimp.md) | モデル読込を assimp に統一し、ライブラリは vcpkg で完結させる | 承認 |
| [007](007-local-environment-config.md) | 端末固有の値は Git 管理外の CLAUDE.local.md に置く | 承認 |

## テンプレート

```markdown
# ADR-NNN: タイトル

- 状態：提案
- 日付：YYYY-MM-DD

## 背景
## 決定
## 検討した選択肢
## 結果（良い点 / 悪い点）
```
