3D Paint Portable App (3DPPA)
=============================

[日本語]  (English follows)

3D モデルの表面に直接描いて、テクスチャ（PNG）として書き出すアプリです。

■ 動作要件
  - Windows 10 / 11（x64）
  - Vulkan 1.3 に対応した GPU と、新しいグラフィックスドライバ

■ 起動
  zip を、書き込みのできるフォルダにすべて展開し、3DPPA.exe を実行します。
  インストールは要りません。設定（settings.ini）とログ（logs）は、exe と同じ
  フォルダに保存します。やめるときは、フォルダごと削除してください。
  起動しないときは、グラフィックスドライバを更新してください。原因は
  logs\3DPPA.log に書かれます。

■ 使い方
  1. File > Open...            UV のあるモデル（glTF / OBJ / FBX）を開く
  2. 左ドラッグ                モデルに塗る（色や大きさは右の Brush パネル）
  3. File > Export Textures... PNG に書き出す
  （レイヤーの一覧・表示・不透明度・ブレンドモードは右の Layers パネル）

  中ドラッグ、Alt + 左ドラッグ     視点を回す
  右ドラッグ、Shift + 中ドラッグ   視点を平行に動かす
  ホイール                         拡大・縮小
  F                                全体を表示
  [ と ]                           ブラシを小さく・大きく
  Ctrl + Z、Ctrl + Y               元に戻す・やり直す
  Ctrl + Shift + N                 新しいレイヤー（消すのは Layer > Delete Layer）

■ 今の版の制限
  - 作業の途中を保存する機能はまだありません。
  - 終了するときや別のモデルを開くときに、確認は出ません。
    先に PNG に書き出してください。
  - モデルに付いているテクスチャは読み込みません。
  - 塗れるのはベースカラーだけです。
  - レイヤーの名前の変更と並べ替えはまだできません。マテリアルが複数ある
    モデルでは、レイヤーを操作できるのは 1 つ目のマテリアルだけです。

■ 利用条件
  無料で使えます。作った画像の使い道に制限はありません。
  使っているライブラリのライセンスは licenses フォルダにあります。


[English]

Paint directly on the surface of a 3D model and export the result as PNG
textures.

Requirements
  - Windows 10 / 11 (x64)
  - A GPU that supports Vulkan 1.3, with an up-to-date graphics driver

Getting started
  Extract the whole zip to a folder you can write to, then run 3DPPA.exe.
  No installation is needed. Settings (settings.ini) and logs (logs) are kept
  next to the exe. To remove the application, delete the folder.
  If it does not start, update the graphics driver. The cause is written to
  logs\3DPPA.log.

How to use
  1. File > Open...            Open a model with UVs (glTF / OBJ / FBX)
  2. Left drag                 Paint (set color and size in the Brush panel)
  3. File > Export Textures... Export PNG files

  Middle drag, Alt + left drag     Orbit
  Right drag, Shift + middle drag  Pan
  Wheel                            Zoom
  F                                Frame all
  [ and ]                          Smaller / larger brush
  Ctrl + Z, Ctrl + Y               Undo / redo
  Ctrl + Shift + N                 New layer (Layer > Delete Layer deletes it)

Limitations of this version
  - Work in progress cannot be saved.
  - There is no confirmation when you exit or open another model.
    Export your textures first.
  - Textures that come with the model are not loaded.
  - Only the base color can be painted.
  - There is no layer panel yet. In a model with several materials, layers
    are added and deleted only in the first material.

Terms of use
  Free to use. There are no restrictions on the images you create.
  Licenses of the libraries used are in the licenses folder.


https://github.com/myzkkzy/3d-paint-portable-app
