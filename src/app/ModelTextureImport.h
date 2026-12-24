#pragma once

// モデルに付いているテクスチャを、新しいドキュメントのレイヤーに読み込む準備（#110、ADR-076）
//   どのレイヤーのどのチャンネルに、どの画像を読むかの対応を先に作る。
//   read は ProjectLoader が別のスレッドから呼ぶので、ドキュメントには触らない

#include "app/ProjectSaver.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/Mesh.h"
#include "io/ProjectReader.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ppa3d::app {

class ModelTextureImport
{
public:
    /// document は、model から作ったばかりのもの（読み込むチャンネルだけが確保済み）
    ModelTextureImport(const core::Document& document, core::Model model);

    /// 読み込む画像（テクスチャセットの順）
    [[nodiscard]] std::vector<LayerImageRef> targets() const;

    /// layer の channel に読み込む画像を、レイヤーの画素にして image に入れる
    [[nodiscard]] io::ProjectReadError read(core::LayerId layer,
                                            core::Channel channel,
                                            core::TextureImage& image) const;

    /// 読み込めなかったテクスチャ：モデルの読み込みで飛ばしたものと、画素に戻せなかった unreadable
    [[nodiscard]] std::vector<core::SkippedTexture> skippedTextures(
        const std::vector<LayerImageRef>& unreadable) const;

private:
    struct Source
    {
        LayerImageRef target;
        core::MaterialTexture texture;
    };
    /// 無ければ nullptr
    [[nodiscard]] const Source* find(core::LayerId layer, core::Channel channel) const;

    std::vector<core::ModelImage> m_images;
    std::vector<core::SkippedTexture> m_skipped;
    std::vector<Source> m_sources;
    std::uint32_t m_size = 0;
};

} // namespace ppa3d::app
