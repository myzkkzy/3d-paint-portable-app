#include "io/ProjectJson.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Log.h"
#include "core/NewDocument.h"

#include <nlohmann/json.hpp>

#include <glm/vec4.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ppa3d::io {

namespace {

using nlohmann::json;
using nlohmann::ordered_json; // キーを書いた順に出す（読みやすさと差分のため）

constexpr std::string_view kLogCategory = "io";
/// project.json の format の値（ほかの zip と見分ける。ADR-057）
constexpr std::string_view kProjectFormat = "3dppa-project";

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
                        {"heightStrength", texture_set.heightStrength},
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

// 読み込み（#97）

namespace {

namespace log = core::log;

/// project.json の中身が正しくない（InvalidContent にする）
class ContentError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/// object の key の値。無い・null なら fallback。型が違えば json の例外を投げる
template<typename T>
T valueOr(const json& object, std::string_view key, T fallback)
{
    const auto found = object.find(key);
    if (found == object.end() || found->is_null()) {
        return fallback;
    }
    return found->template get<T>();
}

/// object の key の、0 以上 uint32 以下の整数。無ければ fallback
std::optional<std::uint32_t> indexOr(const json& object,
                                     std::string_view key,
                                     std::optional<std::uint32_t> fallback)
{
    const auto found = object.find(key);
    if (found == object.end() || found->is_null()) {
        return fallback;
    }
    if (!found->is_number_integer()) {
        throw ContentError(std::format("\"{}\" is not an integer", key));
    }
    // 負の数や大きすぎる数を、そのまま uint32 にすると別の値になる
    constexpr std::int64_t kMax = std::numeric_limits<std::uint32_t>::max();
    const bool too_large = found->is_number_unsigned()
                               ? found->get<std::uint64_t>() > static_cast<std::uint64_t>(kMax)
                               : found->get<std::int64_t>() > kMax;
    if (too_large || (!found->is_number_unsigned() && found->get<std::int64_t>() < 0)) {
        throw ContentError(std::format("\"{}\" is out of range", key));
    }
    return static_cast<std::uint32_t>(found->get<std::int64_t>());
}

/// object の key の、必須の整数
std::uint32_t requiredIndex(const json& object, std::string_view key)
{
    const std::optional<std::uint32_t> value = indexOr(object, key, std::nullopt);
    if (!value) {
        throw ContentError(std::format("\"{}\" is missing", key));
    }
    return *value;
}

/// object の key の、必須のオブジェクト
const json& requiredObject(const json& object, std::string_view key)
{
    const auto found = object.find(key);
    if (found == object.end() || !found->is_object()) {
        throw ContentError(std::format("\"{}\" is missing or not an object", key));
    }
    return *found;
}

/// 数の配列（長さは count 以上。足りなければ例外）
std::vector<float> numbers(const json& array, std::size_t count, std::string_view what)
{
    if (!array.is_array() || array.size() < count) {
        throw ContentError(std::format("\"{}\" needs {} numbers", what, count));
    }
    std::vector<float> values;
    values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        values.push_back(array.at(i).get<float>());
    }
    return values;
}

std::filesystem::path utf8Path(const std::string& text)
{
    return {std::u8string(text.begin(), text.end())};
}

std::optional<core::Channel> parseChannel(std::string_view name) noexcept
{
    for (const core::Channel channel : core::kChannels) {
        if (core::channelName(channel) == name) {
            return channel;
        }
    }
    return std::nullopt;
}

std::optional<core::TextureResolution> resolutionOfSize(std::uint32_t size) noexcept
{
    for (const core::TextureResolution resolution : core::kTextureResolutions) {
        if (core::textureSize(resolution) == size) {
            return resolution;
        }
    }
    return std::nullopt;
}

core::ChannelValues parseBaseValues(const json& set)
{
    core::ChannelValues values = core::defaultChannelValues();
    const auto found = set.find("baseValues");
    if (found == set.end() || found->is_null()) {
        return values;
    }
    const json& base = *found;
    const auto value = [&values](core::Channel channel) -> glm::vec4& {
        return values.at(core::channelIndex(channel));
    };
    const std::string base_color(core::channelName(core::Channel::BaseColor));
    if (base.contains(base_color)) {
        const std::vector<float> rgba = numbers(base.at(base_color), 4, base_color);
        value(core::Channel::BaseColor) = glm::vec4(rgba.at(0), rgba.at(1), rgba.at(2), rgba.at(3));
    }
    for (const core::Channel channel :
         {core::Channel::Roughness, core::Channel::Metallic, core::Channel::Height}) {
        const std::string name(core::channelName(channel));
        if (base.contains(name)) {
            value(channel).x = base.at(name).get<float>();
        }
    }
    const std::string normal(core::channelName(core::Channel::Normal));
    if (base.contains(normal)) {
        const std::vector<float> rgb = numbers(base.at(normal), 3, normal);
        value(core::Channel::Normal) = glm::vec4(rgb.at(0), rgb.at(1), rgb.at(2), 1.0F);
    }
    return values;
}

core::Layer parseLayer(const json& object)
{
    if (!object.is_object()) {
        throw ContentError("a layer is not an object");
    }
    core::Layer layer(core::LayerId{requiredIndex(object, "id")},
                      valueOr<std::string>(object, "name", {}));
    layer.setOpacity(valueOr(object, "opacity", 1.0F));
    const auto mode_name = valueOr<std::string>(object, "blendMode", "normal");
    if (const std::optional<core::BlendMode> mode = parseBlendMode(mode_name)) {
        layer.setBlendMode(*mode);
    } else {
        log::warning(kLogCategory, "Unknown blend mode \"{}\"; using normal", mode_name);
    }
    layer.setVisible(valueOr(object, "visible", true));
    layer.setLocked(valueOr(object, "locked", false));
    const auto channels = object.find("channels");
    if (channels != object.end() && !channels->is_null()) {
        if (!channels->is_object()) {
            throw ContentError("\"channels\" is not an object");
        }
        for (const auto& [name, settings] : channels->items()) {
            const std::optional<core::Channel> channel = parseChannel(name);
            if (!channel) {
                log::warning(kLogCategory, "Skipped an unknown channel \"{}\"", name);
                continue;
            }
            layer.allocate(*channel);
            layer.setEnabled(*channel,
                             settings.is_object() ? valueOr(settings, "enabled", true) : true);
        }
    }
    return layer;
}

core::TextureSet parseTextureSet(const json& object, std::size_t position)
{
    if (!object.is_object()) {
        throw ContentError("a texture set is not an object");
    }
    core::TextureSet
        set{.materialIndex = *indexOr(object, "materialIndex", static_cast<std::uint32_t>(position)),
            .name = valueOr<std::string>(object, "name", {}),
            .baseValues = parseBaseValues(object),
            .layers = {},
            .activeLayer = {},
            // 無ければ（#108 より前のファイル）既定の強さ。範囲は Document::restore で収める
            .heightStrength = valueOr(object, "heightStrength", core::kDefaultHeightStrength)};
    const auto layers = object.find("layers");
    if (layers != object.end() && !layers->is_null()) {
        if (!layers->is_array()) {
            throw ContentError("\"layers\" is not an array");
        }
        for (const json& layer : *layers) {
            set.layers.push_back(parseLayer(layer));
        }
    }
    // 無ければ一番上のレイヤー
    const std::uint32_t top = set.layers.empty()
                                  ? 0
                                  : static_cast<std::uint32_t>(set.layers.back().id());
    set.activeLayer = core::LayerId{*indexOr(object, "activeLayer", top)};
    return set;
}

SavedModelReference parseModel(const json& root)
{
    SavedModelReference model;
    const auto found = root.find("model");
    if (found == root.end() || found->is_null()) {
        return model; // 無ければ、開くときに場所を聞く
    }
    if (!found->is_object()) {
        throw ContentError("\"model\" is not an object");
    }
    const json& object = *found;
    model.relativePath = utf8Path(valueOr<std::string>(object, "relativePath", {}));
    model.absolutePath = utf8Path(valueOr<std::string>(object, "absolutePath", {}));
    model.vertexCount = *indexOr(object, "vertexCount", 0);
    if (const auto bounds = object.find("uvBounds"); bounds != object.end() && !bounds->is_null()) {
        const std::vector<float> values = numbers(*bounds, 4, "uvBounds");
        model.uvBounds = core::UvBounds{.min = {values.at(0), values.at(1)},
                                        .max = {values.at(2), values.at(3)}};
    }
    return model;
}

/// 古い形式バージョンの project.json を、今の形に直す（ADR-014）。今は版 1 しかない
void upgrade(json& /*root*/, int /*version*/) {}

ProjectParseResult failure(ProjectReadErrorCode code, std::string detail)
{
    return {.error = {.code = code, .detail = std::move(detail)}, .contents = std::nullopt};
}

ProjectParseResult parseRoot(json& root)
{
    if (!root.is_object() || !root.contains("format") || !root.at("format").is_string()
        || root.at("format").get<std::string>() != kProjectFormat) {
        return failure(ProjectReadErrorCode::NotAProject, "\"format\" is not 3dppa-project");
    }
    const auto version = root.find("formatVersion");
    if (version == root.end() || !version->is_number_integer() || version->get<std::int64_t>() < 1) {
        return failure(ProjectReadErrorCode::InvalidContent,
                       "\"formatVersion\" is missing or invalid");
    }
    if (version->get<std::int64_t>() > kProjectFormatVersion) {
        return failure(ProjectReadErrorCode::TooNew,
                       std::format("format version {} is newer than {}",
                                   version->get<std::int64_t>(),
                                   kProjectFormatVersion));
    }
    const auto format_version = static_cast<int>(version->get<std::int64_t>());
    upgrade(root, format_version);

    const json& document = requiredObject(root, "document");
    const std::uint32_t size = requiredIndex(document, "resolution");
    const std::optional<core::TextureResolution> resolution = resolutionOfSize(size);
    if (!resolution) {
        throw ContentError(std::format("resolution {} is not supported", size));
    }
    const auto sets_json = document.find("textureSets");
    if (sets_json == document.end() || !sets_json->is_array()) {
        throw ContentError("\"textureSets\" is missing or not an array");
    }
    std::vector<core::TextureSet> sets;
    std::uint32_t largest_id = 0;
    for (std::size_t i = 0; i < sets_json->size(); ++i) {
        sets.push_back(parseTextureSet(sets_json->at(i), i));
        for (const core::Layer& layer : sets.back().layers) {
            largest_id = std::max(largest_id, static_cast<std::uint32_t>(layer.id()));
        }
    }
    // 無ければ、使っている ID の次から出す
    const std::uint32_t next_id = *indexOr(document, "nextLayerId", largest_id + 1);
    std::optional<core::Document> restored = core::Document::restore(*resolution,
                                                                     std::move(sets),
                                                                     next_id);
    if (!restored) {
        throw ContentError("the layers are invalid (no texture sets, duplicate IDs or materials, "
                           "or an invalid next layer ID or active layer)");
    }
    // 塗る対象のテクスチャセット（#94。無い古いファイル・範囲外なら 1 つ目）
    restored->setActiveTextureSet(*indexOr(document, "activeTextureSet", 0));
    return {.error = {},
            .contents = ProjectContents{.formatVersion = format_version,
                                        .model = parseModel(root),
                                        .document = std::move(*restored)}};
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
                                          {"activeTextureSet", document.activeTextureSet()},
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

std::optional<core::BlendMode> parseBlendMode(std::string_view name) noexcept
{
    for (std::size_t i = 0; i < core::kBlendModeCount; ++i) {
        const auto mode = static_cast<core::BlendMode>(i);
        if (blendModeName(mode) == name) {
            return mode;
        }
    }
    return std::nullopt;
}

namespace {

/// 読めない内容は、説明を付けた失敗にする。説明の文字列の確保（メモリ不足）では例外が出る
ProjectParseResult parseProjectJsonWithDetail(std::string_view text)
{
    try {
        json root;
        try {
            root = json::parse(text);
        } catch (const json::parse_error& e) {
            return failure(ProjectReadErrorCode::BrokenJson, e.what());
        }
        return parseRoot(root);
    } catch (const ContentError& e) {
        return failure(ProjectReadErrorCode::InvalidContent, e.what());
    } catch (const json::exception& e) {
        // 型が違う（数のはずの所に文字列がある）など
        return failure(ProjectReadErrorCode::InvalidContent, e.what());
    }
}

} // namespace

ProjectParseResult parseProjectJson(std::string_view text) noexcept
{
    try {
        return parseProjectJsonWithDetail(text);
    } catch (...) {
        // メモリ不足など。説明の文字列も確保しない
        return {.error = {.code = ProjectReadErrorCode::InvalidContent, .detail = {}},
                .contents = std::nullopt};
    }
}

std::optional<std::filesystem::path> locateModel(const std::filesystem::path& project_path,
                                                 const SavedModelReference& model)
{
    std::error_code error;
    if (!model.relativePath.empty()) {
        std::filesystem::path relative = (project_path.parent_path() / model.relativePath)
                                             .lexically_normal();
        if (std::filesystem::is_regular_file(relative, error)) {
            return relative;
        }
    }
    if (!model.absolutePath.empty() && std::filesystem::is_regular_file(model.absolutePath, error)) {
        return model.absolutePath.lexically_normal();
    }
    return std::nullopt;
}

} // namespace ppa3d::io
