#include "io/ProjectJson.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/NewDocument.h"

#include <nlohmann/json.hpp>

#include <glm/vec4.hpp>

#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <system_error>

namespace ppa3d::io {

namespace {

using nlohmann::ordered_json; // キーを書いた順に出す（読みやすさと差分のため）

/// 字下げの文字数（ADR-057）
constexpr int kIndent = 2;

/// パスを UTF-8・区切り "/" の文字列にする
std::string genericUtf8(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

ordered_json vec4Json(const glm::vec4& value)
{
    return ordered_json::array({value.x, value.y, value.z, value.w});
}

ordered_json baseValuesJson(const core::ChannelValues& values)
{
    const auto value = [&values](core::Channel channel) {
        return values.at(core::channelIndex(channel));
    };
    const glm::vec4 normal = value(core::Channel::Normal);
    ordered_json json = ordered_json::object();
    json[std::string(core::channelName(core::Channel::BaseColor))] = vec4Json(
        value(core::Channel::BaseColor));
    json[std::string(core::channelName(core::Channel::Roughness))] = value(core::Channel::Roughness)
                                                                         .x;
    json[std::string(core::channelName(core::Channel::Metallic))] = value(core::Channel::Metallic).x;
    json[std::string(core::channelName(core::Channel::Height))] = value(core::Channel::Height).x;
    json[std::string(core::channelName(core::Channel::Normal))] = ordered_json::array(
        {normal.x, normal.y, normal.z});
    return json;
}

ordered_json layerJson(const core::Layer& layer)
{
    ordered_json channels = ordered_json::object();
    for (const core::Channel channel : core::kChannels) {
        if (layer.isAllocated(channel)) { // 確保済みのチャンネルだけを書く（画像も必ずある）
            channels[std::string(core::channelName(channel))] = ordered_json{
                {"enabled", layer.isEnabled(channel)}};
        }
    }
    return ordered_json{{"id", static_cast<std::uint32_t>(layer.id())},
                        {"name", layer.name()},
                        {"opacity", layer.opacity()},
                        {"blendMode", std::string(blendModeName(layer.blendMode()))},
                        {"visible", layer.isVisible()},
                        {"locked", layer.isLocked()},
                        {"channels", channels}};
}

ordered_json textureSetJson(const core::TextureSet& texture_set)
{
    ordered_json layers = ordered_json::array();
    for (const core::Layer& layer : texture_set.layers) { // 先頭が一番下
        layers.push_back(layerJson(layer));
    }
    return ordered_json{{"materialIndex", texture_set.materialIndex},
                        {"name", texture_set.name},
                        {"baseValues", baseValuesJson(texture_set.baseValues)},
                        {"activeLayer", static_cast<std::uint32_t>(texture_set.activeLayer)},
                        {"layers", layers}};
}

ordered_json modelJson(const ModelReference& model, const std::filesystem::path& project_path)
{
    ordered_json json = ordered_json::object();
    // 相対パスは、プロジェクトファイルのフォルダから。求められなければ（ドライブが違うなど）書かない
    std::error_code error;
    const std::filesystem::path relative = std::filesystem::relative(model.path,
                                                                     project_path.parent_path(),
                                                                     error);
    if (!error && !relative.empty()) {
        json["relativePath"] = genericUtf8(relative);
    }
    json["absolutePath"] = genericUtf8(model.path);
    json["vertexCount"] = model.vertexCount;
    json["uvBounds"] = ordered_json::array(
        {model.uvBounds.min.x, model.uvBounds.min.y, model.uvBounds.max.x, model.uvBounds.max.y});
    return json;
}

} // namespace

std::string makeProjectJson(const ProjectDescription& description)
{
    const core::Document& document = *description.document;
    ordered_json texture_sets = ordered_json::array();
    for (const core::TextureSet& texture_set : document.textureSets()) {
        texture_sets.push_back(textureSetJson(texture_set));
    }
    const ordered_json json{{"format", "3dppa-project"},
                            {"formatVersion", kProjectFormatVersion},
                            {"app", ordered_json{{"version", std::string(description.appVersion)}}},
                            {"model", modelJson(description.model, description.projectPath)},
                            {"document",
                             ordered_json{{"resolution", core::textureSize(document.resolution())},
                                          {"nextLayerId", document.nextLayerId()},
                                          {"textureSets", texture_sets}}}};
    // モデルのマテリアルの名前などに、UTF-8 として正しくないバイトがあっても書けるようにする
    return json.dump(kIndent, ' ', false, ordered_json::error_handler_t::replace) + "\n";
}

std::string layerImageEntry(core::LayerId layer_id, core::Channel channel)
{
    return std::format("layers/{}/{}.png",
                       static_cast<std::uint32_t>(layer_id),
                       core::channelName(channel));
}

std::string_view blendModeName(core::BlendMode mode) noexcept
{
    switch (mode) {
    case core::BlendMode::Normal:
        return "normal";
    case core::BlendMode::Multiply:
        return "multiply";
    case core::BlendMode::Screen:
        return "screen";
    case core::BlendMode::Overlay:
        return "overlay";
    case core::BlendMode::Add:
        return "add";
    }
    return "normal";
}

} // namespace ppa3d::io
