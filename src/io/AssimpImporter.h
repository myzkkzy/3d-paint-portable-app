#pragma once

// assimp でモデルを読み込む（#32、#69、ADR-006、ADR-026）
//   aiScene は AssimpImporter.cpp の中だけで扱い、core::Model に変換して返す（assimp のヘッダは外に出さない）。
//   glTF 2.0（.gltf / .glb）・OBJ（.obj）・FBX（.fbx）を受け付ける。形式による違いは assimp と
//   後処理で吸収し、core::Model への変換は 3 形式で共通にする。

#include "io/IImporter.h"

#include <filesystem>

namespace ppa3d::io {

class AssimpImporter final : public IImporter
{
public:
    [[nodiscard]] bool canImport(const std::filesystem::path& path) const override;
    [[nodiscard]] ImportResult importModel(const std::filesystem::path& path) override;
};

} // namespace ppa3d::io
