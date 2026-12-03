#pragma once

// assimp でモデルを読み込む（#32、ADR-006、ADR-026）
//   aiScene は AssimpImporter.cpp の中だけで扱い、core::Model に変換して返す（assimp のヘッダは外に出さない）。
//   今は glTF 2.0（.gltf / .glb）だけを受け付ける。OBJ・FBX は M3 で足す。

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
