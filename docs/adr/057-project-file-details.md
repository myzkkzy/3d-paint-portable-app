# ADR-057: プロジェクトファイルは拡張子 .3dppa とし、zip は kubazip、JSON は nlohmann-json で扱う

- 状態：承認
- 日付：2026-12-12
- 関連：[ADR-014](014-project-file-format.md)（プロジェクトファイルの形式。この ADR はその詳細を決める）、[ADR-018](018-product-name-and-prefix.md)（名前と接頭辞）、[ADR-012](012-color-space.md)（色の扱い）、[ADR-039](039-document-structure.md)（ドキュメントの構造と、画素は GPU だけにあること）、[ADR-048](048-export-png.md)（PNG の書き出しと非同期の読み戻し）、[ADR-056](056-layer-blend-modes.md)（ブレンドモード）

## 背景

ADR-014 で、プロジェクトファイルを「zip（`project.json`＋レイヤーの画像＋サムネイル）、モデルは相対パスで参照」と決めた。
保存（#96）・開く（#97）・自動保存（#99）を作る前に、#95 で次の点を決める必要がある。

1. zip と JSON を扱うライブラリ（vcpkg から選ぶ）
2. 拡張子（ADR-014 では仮に `.p3d`。ADR-018 で、実装するときに決めるとした）
3. `project.json` のスキーマと、形式バージョンの扱い
4. zip の中の画像の形式と、保存の手順

## 決定

### ライブラリ

- **zip：kubazip**（vcpkg の `kubazip`、MIT。中身は miniz）
  - assimp の依存として、すでに exe に静的リンクされている。直接の依存にしても、配布物のライブラリもライセンスも増えない
  - miniz を別に足すと、kubazip の中の miniz と同じ名前の関数が静的リンクでぶつかる恐れがある
  - zip64 に対応している（4 GiB を超えるプロジェクトも書ける）
  - CMake は `find_package(zip CONFIG REQUIRED)` と `zip::zip`
- **JSON：nlohmann-json**（vcpkg の `nlohmann-json`、MIT、ヘッダだけ）
  - 型の誤りを例外で知らせるので、読み込みの検証を短く書ける。rapidjson（assimp の依存ですでに入っている）は、型を確かめずに読むと assert で止まり、確かめる処理を自分で丁寧に書く必要がある
  - 暗黙の型変換は使わない（`JSON_USE_IMPLICIT_CONVERSIONS=0`。#96 で io のターゲットに付ける）
  - CMake は `find_package(nlohmann_json CONFIG REQUIRED)` と `nlohmann_json::nlohmann_json`
- どちらも `io/` の中だけで使い（PRIVATE でリンク）、ヘッダを `io/` の外に出さない。例外は `io/` の中で受け、エラーコードにして返す（app で文字列にする。ADR-011）

### 拡張子

- **`.3dppa`**。ファイル名に使う名前 `3DPPA`（ADR-018）とそろえる。ほかのソフトの拡張子とぶつかりにくい
- 一時ファイルは `<名前>.3dppa.tmp`（保存先と同じフォルダ）

### zip の中身

```
project.json              形式バージョン・モデルの参照・ドキュメントの構造と設定
layers/<ID>/<チャンネル>.png  確保済みのチャンネルの画素（ID は LayerId、チャンネルは channelName）
thumbnail.png             一覧に出すサムネイル（256 × 256、sRGB の RGBA 8bit。無くても開ける）
```

- エントリーの名前は ASCII だけになる（ID は数字、チャンネルの名前は `baseColor` など）。レイヤーの名前は JSON の中にだけ書く
- **すべて圧縮せずに格納する**（kubazip の圧縮のレベルは zip ごとに 1 つ）。PNG はすでに圧縮されていて、もう一度圧縮しても小さくならず、時間だけかかる。`project.json` は数 KB なので、圧縮しなくても困らない

### `project.json`

文字コードは UTF-8、字下げは 2 文字（差分を見やすくする）。例：

```json
{
  "format": "3dppa-project",
  "formatVersion": 1,
  "app": { "version": "0.6.0" },
  "model": {
    "relativePath": "../models/robot.glb",
    "absolutePath": "C:/work/models/robot.glb",
    "vertexCount": 12345,
    "uvBounds": [0.0, 0.0, 1.0, 1.0]
  },
  "document": {
    "resolution": 2048,
    "nextLayerId": 4,
    "textureSets": [
      {
        "materialIndex": 0,
        "name": "Body",
        "baseValues": {
          "baseColor": [1.0, 1.0, 1.0, 1.0],
          "roughness": 0.5,
          "metallic": 0.0,
          "height": 0.5,
          "normal": [0.5, 0.5, 1.0]
        },
        "activeLayer": 3,
        "layers": [
          {
            "id": 1,
            "name": "Layer 1",
            "opacity": 1.0,
            "blendMode": "normal",
            "visible": true,
            "locked": false,
            "channels": { "baseColor": { "enabled": true } }
          }
        ]
      }
    ]
  }
}
```

| キー | 中身 |
|---|---|
| `format` | 固定の文字列 `3dppa-project`。ほかの zip を開いたときに見分ける |
| `formatVersion` | 形式バージョン（整数。最初は 1） |
| `app.version` | 保存したアプリの版（調べるときの手がかり。読み込みには使わない） |
| `model.relativePath` | プロジェクトファイルのフォルダからの相対パス。区切りは `/` |
| `model.absolutePath` | 保存したときの絶対パス（相対パスで見つからないときに使う）。区切りは `/` |
| `model.vertexCount`・`model.uvBounds` | 保存したときのモデルの頂点数と UV の範囲（最小 u, v、最大 u, v）。開いたモデルと違えば警告する（ADR-014、F-22） |
| `document.resolution` | テクスチャの 1 辺の画素数（256〜8192 の 2 のべき乗）。enum の番号ではなく画素数で持つ |
| `document.nextLayerId` | 次に出すレイヤーの ID（ID を使い回さないため） |
| `textureSets[]` | `Model::materials` の番号の順。`materialIndex`・`name`・`baseValues`・`activeLayer`・`layers` |
| `baseValues` | どのレイヤーも塗っていない所の値（ADR-039）。ベースカラーはリニアの RGBA、ラフネス・メタリック・高さは 0〜1、法線は 0〜1 に詰めた RGB |
| `layers[]` | 先頭が一番下。`id`・`name`・`opacity`・`blendMode`・`visible`・`locked`・`channels` |
| `blendMode` | `normal`・`multiply`・`screen`・`overlay`・`add` の文字列。enum の番号では持たない（並びが変わっても壊れないように） |
| `channels` | 確保済みのチャンネルだけを、`channelName` をキーにして書く。値は `enabled`（有効か）。キーがあるチャンネルには、`layers/<ID>/<チャンネル>.png` が必ずある |

Undo の履歴、ブラシの設定、ビューのカメラは保存しない（ブラシは `settings.ini` に持つ）。

### 画像

- 画素は**テクスチャの形式のまま、失わずに**保存する（ADR-012）。大きさは `document.resolution` と同じ

| チャンネル | テクスチャ | PNG |
|---|---|---|
| ベースカラー | RGBA8 sRGB | RGBA 8bit（値はそのまま。sRGB） |
| ラフネス・メタリック | R8 | グレー 8bit |
| 高さ | R16 | グレー 16bit（#112 で選ぶライブラリで書く。stb_image_write は 16bit に非対応） |
| 法線 | RGBA8 | RGBA 8bit |

- 合成の結果は保存しない（開いたときに合成し直す）

### 読み込みの決まり

- `format` が違う・`project.json` が無い・JSON として読めない → 開かない（エラー）
- `formatVersion` がこのアプリより新しい → 開かない（「新しい版のアプリで保存されたファイル」というエラー）
- 古い `formatVersion` → 読み込むときに今の形に変換する（ADR-014）。1.0 より前も、形を変えるときは `formatVersion` を上げる
- 知らないキーは無視する。無いキーは既定の値にする（`format`・`formatVersion`・`document.resolution`・レイヤーの `id` は必須）
- 知らない `blendMode` は `normal` にし、知らないチャンネルは読み飛ばす。どちらも警告のログを出す
- `channels` にあるのに画像が無い・大きさが違う → 開かない（エラー）
- レイヤーの ID が重なっている・`nextLayerId` が ID 以下 → 開かない（エラー）

### 保存の手順

- 保存先と同じフォルダの一時ファイル（`<名前>.3dppa.tmp`）に書き、閉じてから `std::filesystem::rename` で置き換える（ADR-014）。失敗したら一時ファイルを消し、元のファイルは残す
- ファイルは `std::filesystem::path` で開き、`FILE*` を `zip_cstream_open` に渡す。kubazip の `zip_open` はパスを `char*` で受けるので、Windows で日本語を含むパスを開けない恐れがある（#96 で日本語のパスのテストを書いて確かめる）
- 画素は GPU のテクスチャにしかない（ADR-039）。書き出し（ADR-048）と同じく、**待たずに読み戻し**、PNG にするのは別のスレッドで行う。保存の間は、塗る・設定を変える操作を止める（読み戻す途中で画素や構造が変わらないように）

## 検討した選択肢

| 選択肢 | 評価 |
|---|---|
| **zip：kubazip** | すでに静的リンクされていて、増えるものがない。API が単純 |
| zip：miniz を直接 | kubazip の中の miniz と関数の名前がぶつかる恐れがある |
| zip：minizip（minizip-ng） | 機能は多いが、zlib などの依存が増える。assimp が使う minizip（1.x）とも名前がぶつかる恐れがある |
| zip：libzip | 依存（zlib など）が増える。ライセンスの表記も増える |
| **JSON：nlohmann-json** | 書きやすく、型の誤りを例外で知らせる。ヘッダだけ。ビルドは少し遅くなる |
| JSON：rapidjson | すでに入っていて増えない。書き方が冗長で、型を確かめないと assert で止まる。正式な版は 2016 年が最後 |
| JSON：Qt の QJsonDocument | io は Qt に依存できない（architecture.md 2 章の依存方向） |
| **拡張子：`.3dppa`** | ファイル名の `3DPPA` とそろい、ぶつかりにくい。少し長い |
| 拡張子：`.p3d` | 短いが、ほかのソフトでも使われていて、関連付けがぶつかる恐れがある |
| 画像を zip の中で圧縮する | PNG はもう圧縮されていて小さくならず、保存が遅くなるだけ |
| 画像を PNG ではなく生の画素で入れ、zip で圧縮する | 速いが、中身をほかのソフトで見られない（ADR-014 の「標準の形式で調べやすい」が失われる） |

## 結果

- 良い点
  - 配布物に入るライブラリは nlohmann-json（ヘッダだけ）が増えるだけ
  - スキーマは文字列のキーと名前で持つので、enum の並びや新しい設定を足しても古いファイルを読める
  - 画素をテクスチャの形式のまま保存するので、保存して開き直しても値が変わらない
- 悪い点
  - 絶対パスには利用者のフォルダ名（ユーザー名など）が入る。プロジェクトファイルを人に渡すと、それも渡る
  - stb_image_write の PNG の書き出しは遅く、4K のレイヤーが多いと保存に時間がかかる。自動保存（#99）では特に効く
  - 高さのチャンネルは、16bit の PNG を書くライブラリ（#112）が入るまで保存できない（今は高さを塗れないので困らない）
- 対策
  - 保存にかかる時間は #96 で測る。遅ければ、#112 で入れる PNG のライブラリ（圧縮のレベルを選べるもの）に切り替えるか、変わっていないレイヤーの PNG を前のファイルから写すことを検討する
  - 絶対パスを入れない設定は、要望があれば検討する
