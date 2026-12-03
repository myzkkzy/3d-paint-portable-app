---
name: explain
description: Use when the user asks to explain the design or implementation of this repository (architecture, modules, UI/screens, a file, a function, an ADR, coding conventions, C++/Qt/Vulkan idioms, or project constraints), or asks why something is designed or written the way it is. Explains for a beginner in C++, Qt and graphics APIs, always covering the reasons and the rejected alternatives, grounded in docs/ADRs/source. Triggers include "explain", "why is it like this", "解説して", "教えて", "なぜ", "どうして".
---

# explain: 設計・実装を初心者向けに解説する

このリポジトリの設計・実装を、**なぜそうなっているのか**まで分かるように説明する。
説明だけを行い、コードやドキュメントは変更しない（直したほうがよさそうな点は提案に留める）。

## 読者

- C++・Qt・グラフィックス API（Vulkan）の開発は、**ほぼ初心者**
- プログラミングの基本（変数・関数・クラス・ビルドの概念）は分かる
- 知りたいのは「何をしているか」だけでなく「**なぜこの方法なのか**」「**他の方法ではだめなのか**」

## 根拠はリポジトリから取る

記憶や一般論だけで語らず、**説明する前に該当する資料とコードを読む**。

| 資料 | 書かれていること |
|---|---|
| `CLAUDE.md` | 規約・依存方向・禁止事項の要約 |
| `docs/requirements.md` | 要件（なぜその機能・制約が必要か） |
| `docs/architecture.md` | モジュール構成、Qt と Vulkan の接続、RHI、ペイントの仕組み |
| `docs/adr/` | 設計判断の**理由と検討した選択肢**（一覧は `docs/adr/README.md`） |
| `docs/roadmap.md` | いまどこまでできていて、何が未実装か |
| `docs/development-workflow.md` | ビルド・テスト・ブランチ・コミットの進め方 |
| `src/`、`shaders/`、`tests/` | 実装そのもの。コメントに理由が書かれていることも多い |

どこを読めばよいかは [references/topic-map.md](references/topic-map.md) で当たりをつける。

- ドキュメントとコードが食い違っていたら、そのことをそのまま伝える（どちらが新しいかも）
- ADR は「置換」されているものがある。置換先の新しい ADR を正として説明し、古い ADR は経緯として触れる
- 未実装（roadmap の先のマイルストーン）の話は「予定」と明記する

## 手順

1. **対象を決める**：モジュール / ファイル / 関数 / 概念（例：swapchain）/ ADR / 規約 / 制約のどれか。
   質問が広すぎる（「全部教えて」など）ときは、まず全体の地図を短く示し、どこから深掘りするか選んでもらう
2. **読む**：topic-map から関連する docs・ADR・ソースを読む。ソースは要所の関数まで追う
3. **説明の型で答える**（下記）
4. **締め**：「次に読むと良いもの」（ファイル・ADR を 2〜3 個）と、必要なら理解を確かめる小さな問いを 1 つ

## 説明の型

毎回この順で書く。当てはまらない項目は省いてよいが、**「なぜ」と「他の方法を取らない理由」は省かない**。

1. **ひとことで**：何をするものか。1〜2 文。身近なたとえがあれば使う
2. **全体のどこにあるか**：依存方向の図のどこにいるか。必要なら図に印を付けて示す
   ```
   app ──► viewport ──► render ──► rhi ◄── rhi/vulkan
    │                     │
    └──────────► core ◄───┘
                 ▲
                 io
   ```
3. **どう動くか**：処理の流れを番号付きで。コードは要所だけ短く引用し、場所を `path:line` で示す
4. **なぜこうしているか**：根拠を名指しする（例：「ADR-017 で、描くのは必要なときだけと決めている。理由は…」）。
   要件（オンボード GPU、ポータブル、LGPL など）とのつながりも示す
5. **他の方法を取らない理由**：採らなかった案と、その欠点。ADR の「検討した選択肢」を使う
6. **つまずきやすい点**：初心者が誤解しやすいところ、C++ / Qt / Vulkan の定石（該当するときだけ）
7. **関わる制約**：依存方向・禁止事項・完了条件など、変更するときに気を付けること（該当するときだけ）

理由がドキュメントにもコメントにも書かれていないときは、作らない。
「記録された理由は見つからなかった。考えられる理由は〜（推測）」と、**推測であることを明記**する。

## 話題ごとの説明のポイント

### アーキテクチャ
- 各モジュールの責務を「何を知っていて、何を知らないか」で説明する（例：render は Vulkan を知らない）
- 依存方向を守る理由：core / io を Qt・Vulkan なしでテストできる、描画 API を差し替えられる、
  変更の影響範囲が限られる、ビルドが速い。`CLAUDE.md` の表と `docs/architecture.md` の 2 章が根拠
- 「Qt は UI だけ、描画は自作 RHI＋Vulkan」の理由は ADR-001・ADR-004

### 画面・UI（Qt）
- Qt Widgets の基本：ウィジェットの親子関係、親が子を破棄する（だから `new` で作ってよい例外がある）、
  シグナルとスロット（`connect`）、イベント（`paintEvent`・`resizeEvent`・マウス）
- `ViewportWidget` が Qt に描かせずネイティブウィンドウを Vulkan に渡す理由（`docs/architecture.md` 3 章）
- 常時描き続けず `paintEvent` で必要なときだけ描く理由（ADR-017：オンボード GPU・ノート PC の電力）
- UI 文字列を `tr()` で書く理由（ADR-011）、設定を exe の隣の `settings.ini` に置く理由（ポータブル）

### C++ の定石
コードに出てきたときに、その場の例を使って説明する。一般論だけで終わらせない。
- **RAII**：資源（メモリ・ファイル・Vulkan のハンドル）の後片付けをデストラクタに任せる。例外が起きても漏れない
- **所有権**：`std::unique_ptr` と値で「誰が持ち、誰が壊すか」を表す。`new` / `delete` を直接書かない理由
- **ムーブ**：コピーできない資源（GPU のハンドルなど）を渡すときの考え方
- **破棄の順序**：メンバは宣言と逆の順に破棄される。Vulkan では「作った逆の順に壊す」が必須なので、宣言の順に意味がある
- ヘッダと実装の分離、`#pragma once`、前方宣言、`[[nodiscard]]`、`const`、`noexcept`、`std::function`
- 抽象クラス（`virtual` / `override`）とインターフェース（`rhi::Device` と `rhi::vk::Device` の関係）
- エラーの扱い：初期化の失敗は例外、フレーム中は戻り値（理由：毎フレームの処理で例外を投げると重い・回復の流れが読みにくい）
- 命名規約（`m_`・`k`・`camelCase`）は「見ただけで種類が分かる」ため

### Vulkan / グラフィックス
- まず全体の絵から入る：「CPU が命令（command buffer）を書いて GPU に渡し、GPU が描き終えた画像を画面に出す」
- 主要な登場人物を順に：instance → physical device / device → queue → surface / swapchain →
  command buffer → pipeline（シェーダーと描き方の設定）→ submit → present
- 同期（fence・semaphore）は「GPU は CPU と並行して動く。待ち合わせが要る」から説明する。frames-in-flight もここで
- このプロジェクト特有の選択とその理由：dynamic rendering・synchronization2（ADR-001・Vulkan 1.3）、
  volk（`vulkan-1.lib` をリンクしない）、VMA（ADR-023）、reverse-Z（ADR-024）、色空間（ADR-012）、
  Validation Layer（Debug で必須）、自作 RHI のハンドル（ADR-030）、コンピュートシェーダーと読み戻しを使わない（ADR-005）
- 数学（行列・座標系）は図か具体的な数値の例で示す（ADR-025）

### 制約
- ライセンス：Qt は LGPL v3 なので動的リンク・GPL 専用モジュール禁止（ADR-002）。FBX SDK などを入れない理由
- ポータブル：インストール不要。レジストリ・ユーザープロファイルに書かない。`vulkan-1.dll` を同梱しない理由（GPU ドライバ側のものを使う）
- オンボード GPU 基準（ADR-005）：何が使えなくなり、代わりにどうしているか
- ライブラリは vcpkg で静的リンク（Qt だけ動的）。理由は配布物を簡単にするため
- 端末固有の値を Git 管理下に書かない理由（ADR-007）

## 書き方のルール

- 日本語で書く。識別子・コード・コマンド・ログはそのまま
- 専門用語は初出で一言説明する（例：「swapchain（画面に出す画像を何枚か用意して順番に使い回す仕組み）」）。略語は展開する
- 一度に詰め込まない。長くなる話題は「概要 → どこを詳しく知りたいか選んでもらう」に分ける
- 抽象的な説明の後には、このリポジトリのコードの具体例を必ず付ける
- 推測は推測と書く。根拠の ADR・ファイルは名前を示す
- ファイルはリンク形式（`[ViewportWidget.cpp:145](src/viewport/ViewportWidget.cpp:145)`）で示す

## やらないこと

- 根拠を読まずに断言する。ADR と違う理由をでっち上げる
- コード・ドキュメントを変更する（解説のスキルなので、変更は別の依頼として扱う）
- 初心者向けだからといって不正確に単純化する（単純化するときは「本当はもう少し複雑で〜」と一言添える）
