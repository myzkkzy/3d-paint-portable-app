# 3D Paint Portable App

インストール不要で持ち運べる 3D テクスチャペイントアプリ。
3D モデル（glTF / OBJ / FBX）の表面に直接描画し、UV テクスチャとして書き出します。

> 開発中です。v0.6 では、レイヤーを使って塗り、取り消し・やり直しができ、プロジェクトを保存して作業を再開できます。

## 動作要件

- Windows 10 / 11（x64）
- Vulkan 1.3 に対応した GPU と、新しいグラフィックスドライバ。オンボード GPU でも動くように作っています
  - 想定：Intel 第6世代以降の UHD / Iris Xe、AMD Ryzen APU など
  - 動作を確認した環境：Windows 11 と、Intel UHD Graphics 730・NVIDIA GeForce RTX 3060。Windows 10 とほかの GPU は、まだ確認していません

## 起動方法

1. [Releases](https://github.com/myzkkzy/3d-paint-portable-app/releases) から `3DPPA-vX.Y.Z-windows-x64.zip` をダウンロードする
2. zip を、書き込みのできるフォルダ（デスクトップ、USB メモリなど）に**すべて展開**する。`Program Files` の下は避ける
3. `3DPPA` フォルダの `3DPPA.exe` を実行する。モデルやプロジェクトのファイルを `3DPPA.exe` のアイコンにドロップすると、そのファイルを開いて起動する（コマンドラインでは `3DPPA.exe <ファイル>`。ファイルの関連付けはしません）

- インストールは要りません。設定（`settings.ini`）とログ（`logs/`）は exe と同じフォルダに保存します。やめるときはフォルダごと削除してください
  （ファイルを選ぶダイアログの履歴だけは、Windows がレジストリに残します）
- exe に署名をしていないので、Windows の警告（SmartScreen）が出ることがあります
- 起動しないときは、グラフィックスドライバを更新してください。原因は `logs/3DPPA.log` に書かれます

## 使い方

1. **File > Open...** で、UV のあるモデルを開く（モデルやプロジェクトのファイルをウィンドウにドロップしても開ける。最近開いたファイルは **File > Open Recent** から開ける）
2. 右側の **Brush** パネルで色・大きさ・不透明度・硬さを決め、モデルの上をドラッグして塗る
3. **File > Export Textures...** で PNG に書き出す
4. **File > Save** で、作業の途中をプロジェクトファイル（`.3dppa`）に保存する。続きは **File > Open...** でプロジェクトファイルを開く。保存していない変更があると、タイトルバーに `*` が付き、終了・開くときに保存するか尋ねる

| 操作 | 割り当て |
|---|---|
| 塗る | 左ドラッグ |
| 視点を回す | 中ドラッグ、または Alt ＋ 左ドラッグ |
| 視点を平行に動かす | 右ドラッグ、または Shift ＋ 中ドラッグ |
| 拡大・縮小 | ホイール |
| 全体を表示 | F |
| ブラシを小さく・大きく | `[`・`]` |
| モデル・プロジェクトを開く | Ctrl ＋ O |
| テクスチャを書き出す | Ctrl ＋ E |
| プロジェクトを保存する・名前を付けて保存する | Ctrl ＋ S・Ctrl ＋ Shift ＋ S |
| 元に戻す・やり直す | Ctrl ＋ Z・Ctrl ＋ Y |
| 新しいレイヤー | Ctrl ＋ Shift ＋ N |
| レイヤーの名前を変える | F2（Layers パネルでダブルクリックでもよい） |
| レイヤーを上・下へ動かす | Ctrl ＋ ]・Ctrl ＋ [ |

## できること

- glTF 2.0（`.gltf` / `.glb`）・OBJ・FBX の読み込み
- 見えている面だけに塗る投影ペイント（裏側や、手前の面に隠れた所は塗らない）
- 塗った操作の取り消し・やり直し（Edit > Undo / Redo）
- レイヤーの追加・削除（Layer > New Layer / Delete Layer）。上のレイヤーが下のレイヤーを覆うように重ねて表示する
- 右の Layers パネルで、レイヤーの一覧（サムネイル付き）・塗るレイヤーの選択・表示の切り替え・不透明度の変更
- マテリアルが複数あるモデルでは、Layers パネルの Texture Set で塗るマテリアル（テクスチャセット）を選ぶ。選んだマテリアルの面にだけ塗り、レイヤーもマテリアルごとに持つ
- レイヤーのブレンドモード（Normal・Multiply・Screen・Overlay・Add）
- レイヤーの名前の変更・並べ替え（パネルで行をドラッグ、または Layer > Move Layer Up / Down）・ロック（ロックしたレイヤーには塗れない）
- レイヤーの複製（Layer > Duplicate Layer）と、下のレイヤーとの結合（Layer > Merge Down。ベースカラーを、上のレイヤーの不透明度とブレンドモードで重ねる）
- UV の継ぎ目で色が途切れないようにする処理
- UV が無い・重なっているモデルの警告
- ベースカラーの PNG（8bit）での書き出し。マテリアルが複数あれば、1 つずつ別のファイルにする
- 最近使ったファイル（File > Open Recent。`settings.ini` に 10 件）と、ウィンドウへのドロップで開く
- ステータスバーに GPU メモリの使用量を表示。足りなくなりそうなら赤く表示し、古い取り消しの履歴を捨ててメモリを空ける。足りずに操作できなければ知らせる
- プロジェクトファイル（`.3dppa`）への保存（File > Save / Save As）と、開いての再開（File > Open）。レイヤーとその設定を保存し、モデルはプロジェクトファイルからの相対パスで参照する（モデル自体は入れない）。モデルが見つからなければ、場所を指定し直せる

テクスチャの大きさは 2048 × 2048 です。変えるには、アプリを閉じて `settings.ini` に次の 2 行を足します（`256`・`512`・`1K`・`2K`・`4K`・`8K`）。次に開いたモデルから使います。

```ini
[document]
defaultTextureResolution=4K
```

作業は 5 分ごとに、exe の隣の `autosave` フォルダに自動保存します（操作は止まりません）。正しく終了しなかったときは、次の起動で復元するか尋ねます。間隔は `settings.ini` で変えられます（分。`0` で自動保存しません）。

```ini
[autosave]
intervalMinutes=10
```

## 今の版の制限

- 元に戻せるのは塗った操作とレイヤーの操作（追加・削除・表示・不透明度・ブレンドモード・名前・並べ替え・ロック・複製・結合）だけです。モデルやプロジェクトを開き直すと履歴は消えます（履歴はプロジェクトファイルに保存しません）。GPU メモリが足りなくなりそうなときは、古いものから捨てます
- モデルに付いているテクスチャは読み込みません。マテリアルの基本色から塗り始めます
- 塗れるのはベースカラーだけです（ラフネス・メタリック・法線などはこれから）
- 画面の表示は英語だけです

これからの予定は [ロードマップ](docs/roadmap.md) にあります。不具合は [Issues](https://github.com/myzkkzy/3d-paint-portable-app/issues) へお知らせください。

## ビルド

必要なもの：Visual Studio 2022（C++ ワークロード）、CMake 3.25 以降、Ninja、vcpkg、Qt 6.12.1（msvc2022_64）、Vulkan SDK 1.4.357.0

Claude Code を使う場合は、`CLAUDE.local.md.example` を `CLAUDE.local.md` にコピーし、自分の環境の値を記入してください（Git 管理外）。

「Developer Command Prompt for VS 2022」で、Qt のパスを一時的に指定してからビルドします：

```bat
set "QT_ROOT_DIR=<Qt のインストール先>\6.12.1\msvc2022_64"

cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

VS Code などの IDE からビルドする場合は、`CMakeUserPresets.example.json` を `CMakeUserPresets.json` にコピーし、Qt のパスを書き換えてください（Git 管理外）。手順は [開発ワークフロー](docs/development-workflow.md) の「IDE（VS Code）からビルドする」にあります。

ポータブル版の作成：

```bat
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix dist/3DPPA
```

## ドキュメント

- [要件定義](docs/requirements.md)
- [アーキテクチャ](docs/architecture.md)
- [設計判断の記録（ADR）](docs/adr/README.md)
- [ロードマップ](docs/roadmap.md)
- [開発ワークフロー](docs/development-workflow.md)

## ライセンス

配布している zip は無料で使えます。作った画像の使い道に制限はありません。
ソースコードの利用条件（ライセンス）はまだ決めていません。著作権は作者にあります。

本アプリは Qt 6（LGPL v3）を動的リンクで使用しています。依存ライブラリのライセンスは配布物の `licenses/` を参照してください。
