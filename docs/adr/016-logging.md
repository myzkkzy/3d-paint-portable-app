# ADR-016: ログは spdlog を使い、core の窓口に Qt のログもまとめる

- 状態：承認
- 日付：2026-12-01

## 背景

M1 で Vulkan の Validation Layer のメッセージを出す先が必要になった。
Qt を使わないモジュール（core / io / render / rhi）は `qDebug` を使えないため、Qt とは別にログの仕組みが要る。
一方で Qt 自身も警告（`qWarning` など）を出すので、出力先が 2 系統に分かれると調べにくい。
また、1.0 では exe の隣の `logs/` にログを残す（requirements.md N-11）。

## 決定

- ログライブラリは **spdlog** を使う（vcpkg、`default-features: false`）
  - 書式は `std::format`（`SPDLOG_USE_STD_FORMAT`）。fmt は入れない
  - Windows では `SPDLOG_WCHAR_FILENAMES` を有効にする（オーバーレイ triplet）。日本語を含むフォルダに展開しても `logs/` に書けるようにするため
- **窓口は `core/Log.h`** に置き、すべてのモジュールはここからログを出す
  - `core::log::info("vulkan", "...{}", x)` のような関数。マクロは使わない
  - 出力しないレベルのときは文字列を組み立てない
  - spdlog は `core/Log.cpp` だけが使い、`p3d_core` に PRIVATE でリンクする。他のモジュールは spdlog のヘッダを見ない
  - これにより core の依存は「標準ライブラリ・glm」に「spdlog（Log.cpp の中だけ）」が加わる
- **出力先は app が決める**（`core::LogSession`、RAII）
  - デバッガの出力ウィンドウ（OutputDebugString。デバッガがあるときだけ）
  - exe の隣の `logs/paint3d.log`。5MB で切り替えて 3 世代残す。書けない場所ではファイル出力だけ諦めて起動を続ける
  - テストや将来の UI 表示用のコールバック
  - レベルは Release が Info 以上、Debug が Debug 以上。Warning 以上はすぐにファイルへ書き出す
- **Qt のログは `qInstallMessageHandler` で同じ窓口に流す**（`app/QtLogBridge`）。分類は Qt のカテゴリ（既定は `qt`）
- ログは翻訳しない（英語。ADR-011）

## 検討した選択肢

| 選択肢 | 評価 |
|---|---|
| **spdlog** | 最も普及。`std::format` で使えて追加の依存がない。デバッガ出力・ローテーション付きファイル・非同期を内蔵 |
| quill | ホットパスの遅延は最小だが、常にバックエンドのスレッドが要り、異常終了時の書き漏らし対策が必要。このアプリのログ量では利点が小さい |
| plog | ヘッダオンリーで軽いが、`std::format` に非対応（ストリーム形式）で機能が少ない |
| glog | gflags に依存して重い。ポータブル用途には過剰 |
| Qt のログ（`QLoggingCategory`）だけを使う | core / render / rhi は Qt に依存できない（依存方向の規則） |
| 自作 | ファイルのローテーションやスレッド安全を自分で書くことになり、目的（描画のスクラッチ実装）から外れる |

| 窓口の置き方 | 評価 |
|---|---|
| **core に薄い窓口（spdlog は PRIVATE）** | 依存を Log.cpp に閉じ込められ、ライブラリの差し替えも窓口の中だけで済む |
| 全モジュールで spdlog を直接使う | 窓口は不要だが、全モジュールが spdlog に依存し、差し替えが難しくなる |

## 結果

- 良い点：Qt・Vulkan・アプリのログが同じ形式で 1 つのファイルとデバッガ出力にまとまる。N-11 のログ出力の土台になる
- 悪い点：窓口の中で 1 つのミューテックスを使うため、多数のスレッドから大量にログを出すと詰まる
- 対策：描画ループの中では Debug 以下のログを使い、Release では出さない。必要になったら spdlog の非同期ロガーに切り替える（窓口の中だけの変更）
