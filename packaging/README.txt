3D Paint Portable App (3DPPA)
=============================

[日本語]  (English follows)

3D モデルの表面に直接描いて、テクスチャ（PNG）として書き出すアプリです。

■ 動作要件
  - Windows 10 / 11（x64）
  - Vulkan 1.3 に対応した GPU と、新しいグラフィックスドライバ

■ 起動
  zip を、書き込みのできるフォルダにすべて展開し、3DPPA.exe を実行します。
  モデルやプロジェクトのファイルを 3DPPA.exe のアイコンにドロップすると、
  そのファイルを開いて起動します（3DPPA.exe <ファイル> でも同じ）。
  インストールは要りません。設定（settings.ini）・ログ（logs）・自動保存
  （autosave）は、exe と同じフォルダに保存します。やめるときは、フォルダごと
  削除してください。
  起動しないときは、グラフィックスドライバを更新してください。原因は
  logs\3DPPA.log に書かれます。

■ 使い方
  1. File > Open...            UV のあるモデル（glTF / OBJ / FBX）を開く
  2. 左ドラッグ                モデルに塗る（色や大きさは右の Brush パネル）
  3. File > Export Textures... PNG に書き出す
  4. File > Save               作業の途中をプロジェクトファイル（.3dppa）に保存する
                               （続きは File > Open... でプロジェクトファイルを開く。
                               保存していない変更があると、タイトルに * が付き、
                               終了・開くときに保存するか尋ねる）
  （レイヤーの一覧・表示・不透明度・ブレンドモード・ロックは右の Layers パネル。
  名前はダブルクリックで変え、行はドラッグで並べ替える。マテリアルが複数ある
  モデルでは、パネルの Texture Set で塗るマテリアルを選ぶ。選んだマテリアルの
  面にだけ塗れる）
  （モデルやプロジェクトのファイルは、ウィンドウにドロップしても開ける。
  最近開いたファイルは File > Open Recent から開ける）
  （作業は 5 分ごとに autosave フォルダに自動保存し、正しく終了しなかったときは
  次の起動で復元するか尋ねる。間隔は settings.ini の [autosave] に
  intervalMinutes=10 のように書いて変えられる。0 で自動保存しない）

  中ドラッグ、Alt + 左ドラッグ     視点を回す
  右ドラッグ、Shift + 中ドラッグ   視点を平行に動かす
  Shift + 右ドラッグ               ライト（環境光）を回す（View > Reset Light Rotation で戻す）
  ホイール                         拡大・縮小
  F                                全体を表示
  [ と ]                           ブラシを小さく・大きく
  Ctrl + Z、Ctrl + Y               元に戻す・やり直す
  Ctrl + S、Ctrl + Shift + S       保存する・名前を付けて保存する
  Ctrl + Shift + N                 新しいレイヤー（消すのは Layer > Delete Layer）
  F2                               レイヤーの名前を変える
  Ctrl + ]、Ctrl + [               レイヤーを上・下へ動かす
  Ctrl + J                         レイヤーを複製する（下と結合は Layer > Merge Down）

■ 今の版の制限
  - 元に戻す履歴は、プロジェクトファイルに保存しません。
    GPU メモリが足りなくなりそうなときは、古いものから捨てます
    （使用量はステータスバーに出ます）。
  - モデルに付いているテクスチャは読み込みません。
  - 塗れるのはベースカラーだけです。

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
  Dropping a model or project file onto the 3DPPA.exe icon starts the
  application with that file open (the same as 3DPPA.exe <file>).
  No installation is needed. Settings (settings.ini), logs (logs) and
  autosaves (autosave) are kept next to the exe. To remove the application,
  delete the folder.
  If it does not start, update the graphics driver. The cause is written to
  logs\3DPPA.log.

How to use
  1. File > Open...            Open a model with UVs (glTF / OBJ / FBX)
  2. Left drag                 Paint (set color and size in the Brush panel)
  3. File > Export Textures... Export PNG files
  4. File > Save               Save your work to a project file (.3dppa)
                               (open it again with File > Open...; when there
                               are unsaved changes, the title shows * and you
                               are asked to save them before exiting or opening)
  (Layers, their visibility, opacity, blend mode and lock are in the Layers
  panel on the right. Double-click a name to rename it; drag a row to move it.
  In a model with several materials, choose the material to paint with Texture
  Set in the panel. Only the faces of that material are painted.)
  (You can also open a model or project by dropping the file onto the window.
  Recently opened files are listed in File > Open Recent.)
  (Your work is saved automatically to the autosave folder every 5 minutes. If
  the application did not close properly, you are asked to recover it at the
  next start. To change the interval, add intervalMinutes=10 under [autosave]
  in settings.ini; 0 turns autosave off.)

  Middle drag, Alt + left drag     Orbit
  Right drag, Shift + middle drag  Pan
  Wheel                            Zoom
  F                                Frame all
  [ and ]                          Smaller / larger brush
  Ctrl + Z, Ctrl + Y               Undo / redo
  Ctrl + S, Ctrl + Shift + S       Save / save as
  Ctrl + Shift + N                 New layer (Layer > Delete Layer deletes it)
  F2                               Rename the layer
  Ctrl + ], Ctrl + [               Move the layer up / down
  Ctrl + J                         Duplicate the layer (Layer > Merge Down merges)

Limitations of this version
  - The undo history is not saved in project files. When GPU memory is
    almost full, the oldest undo steps are discarded (the usage is shown
    in the status bar).
  - Textures that come with the model are not loaded.
  - Only the base color can be painted.

Terms of use
  Free to use. There are no restrictions on the images you create.
  Licenses of the libraries used are in the licenses folder.


https://github.com/myzkkzy/3d-paint-portable-app
