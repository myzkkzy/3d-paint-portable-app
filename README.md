# 3D Paint Portable App

インストール不要で持ち運べる 3D テクスチャペイントアプリ。
3D モデル（glTF / OBJ / FBX）の表面に直接描画し、UV テクスチャとして書き出します。

> 開発中（M0：土台づくり）

## 特長（予定）

- インストール不要。zip を展開するだけで起動、設定は同じフォルダに保存
- 自作レンダラー（Vulkan 1.3）
- オンボード GPU でも動作することを目標に設計

## 動作要件

- Windows 10 / 11 x64
- Vulkan 1.3 対応 GPU（Intel 第6世代以降の UHD / Iris Xe、AMD Ryzen APU など。最新ドライバ）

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
cmake --install build/windows-msvc-release --prefix dist/Paint3D
```

## ドキュメント

- [要件定義](docs/requirements.md)
- [アーキテクチャ](docs/architecture.md)
- [設計判断の記録（ADR）](docs/adr/README.md)
- [ロードマップ](docs/roadmap.md)
- [開発ワークフロー](docs/development-workflow.md)

## ライセンス

本アプリは Qt 6（LGPL v3）を動的リンクで使用しています。依存ライブラリのライセンスは配布物の `licenses/` を参照してください。
