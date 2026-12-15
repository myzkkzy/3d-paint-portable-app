// プロジェクトファイル（zip）の書き込み（#96、ADR-057）。書いた zip を kubazip で読み直して確かめる

#include "io/ProjectWriter.h"

#include "core/Channel.h"
#include "core/Image.h"

#include <gtest/gtest.h>

#include <stb_image.h>
#include <zip/zip.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace {

using ppa3d::core::ChannelFormat;
using ppa3d::core::TextureImage;
using ppa3d::io::ProjectErrorCode;
using ppa3d::io::ProjectWriter;

constexpr std::uint32_t kWidth = 6;
constexpr std::uint32_t kHeight = 3;

/// 隣の値との差（画素ごとに値を変える）
constexpr std::uint8_t kStep = 7;

/// 画素ごとに値が違う画像
TextureImage makeImage(ChannelFormat format, std::uint8_t first = 0)
{
    TextureImage image{.format = format, .width = kWidth, .height = kHeight, .pixels = {}};
    image.pixels.resize(std::size_t{kWidth} * kHeight * ppa3d::core::bytesPerTexel(format));
    std::uint8_t value = first;
    for (std::uint8_t& byte : image.pixels) {
        byte = value;
        value += kStep;
    }
    return image;
}

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/// zip のエントリー 1 つ
struct Entry
{
    std::string bytes;
    unsigned long long compressedSize = 0;
};

/// zip のすべてのエントリーを読む。zip として読めなければ空
std::map<std::string, Entry> readZip(const std::filesystem::path& path)
{
    const std::string file = readFile(path); // 日本語のパスも開けるように、ファイルはこちらで読む
    zip_t* zip = zip_stream_open(file.data(), file.size(), 0, 'r');
    if (zip == nullptr) {
        return {};
    }
    std::map<std::string, Entry> entries;
    const auto total = zip_entries_total(zip);
    for (decltype(zip_entries_total(zip)) i = 0; i < total; ++i) {
        if (zip_entry_openbyindex(zip, static_cast<std::size_t>(i)) != 0) {
            continue;
        }
        void* buffer = nullptr;
        std::size_t size = 0;
        if (zip_entry_read(zip, &buffer, &size) >= 0) {
            Entry& entry = entries[zip_entry_name(zip)];
            entry.bytes.assign(static_cast<const char*>(buffer), size);
            entry.compressedSize = zip_entry_comp_size(zip);
        }
        std::free(buffer); // NOLINT(cppcoreguidelines-no-malloc)
        zip_entry_close(zip);
    }
    zip_stream_close(zip);
    return entries;
}

/// PNG を components 個の値の画素で読む
std::vector<std::uint8_t> decodePng(const std::string& png, int components, int& width, int& height)
{
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(png.data()), // NOLINT
                                            static_cast<int>(png.size()),
                                            &width,
                                            &height,
                                            &channels,
                                            components);
    if (pixels == nullptr) {
        return {};
    }
    const std::span<const stbi_uc> bytes(pixels,
                                         static_cast<std::size_t>(width) * height * components);
    const std::vector<std::uint8_t> result(bytes.begin(), bytes.end());
    stbi_image_free(pixels);
    return result;
}

/// 16bit の PNG を、テクスチャと同じリトルエンディアンのバイト列に戻す。読めなければ空
std::vector<std::uint8_t> decodePng16(const std::string& png, int components)
{
    int width = 0;
    int height = 0;
    int channels = 0;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): stb はバイト列を受け取る
    const auto* bytes = reinterpret_cast<const stbi_uc*>(png.data());
    stbi_us* values = stbi_load_16_from_memory(bytes,
                                               static_cast<int>(png.size()),
                                               &width,
                                               &height,
                                               &channels,
                                               components);
    if (values == nullptr) {
        return {};
    }
    std::vector<std::uint8_t> result(static_cast<std::size_t>(width) * height * components
                                     * sizeof(stbi_us));
    std::memcpy(result.data(), values, result.size());
    stbi_image_free(values);
    return result;
}

/// テストごとの空のフォルダ（日本語を含む名前）。終わったら消す
class ProjectWriterTest : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::string test_name = testing::UnitTest::GetInstance()->current_test_info()->name();
        m_folder = std::filesystem::temp_directory_path() / ("ppa3d-project-" + test_name)
                   / std::filesystem::path(u8"プロジェクト");
        std::filesystem::remove_all(m_folder.parent_path());
        std::filesystem::create_directories(m_folder);
    }
    void TearDown() override
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_folder.parent_path(), ignored);
    }

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return m_folder; }
    [[nodiscard]] std::ptrdiff_t fileCount() const
    {
        return std::distance(std::filesystem::directory_iterator(m_folder),
                             std::filesystem::directory_iterator());
    }

private:
    std::filesystem::path m_folder;
};

} // namespace

TEST_F(ProjectWriterTest, WritesStoredEntriesToAJapanesePath)
{
    const std::filesystem::path path = folder() / std::filesystem::path(u8"ロボット.3dppa");
    ProjectWriter writer(path);
    ASSERT_TRUE(writer.open().ok());
    ASSERT_TRUE(writer.addEntry("project.json", "{\"format\":\"3dppa-project\"}\n").ok());
    ASSERT_TRUE(writer.addImage("layers/1/baseColor.png", makeImage(ChannelFormat::Rgba8Srgb)).ok());
    EXPECT_TRUE(std::filesystem::exists(writer.temporaryPath())); // 書き終わるまでは一時ファイル
    EXPECT_FALSE(std::filesystem::exists(path));
    ASSERT_TRUE(writer.commit().ok());

    EXPECT_EQ(fileCount(), 1); // 一時ファイルを残さない
    const auto entries = readZip(path);
    ASSERT_EQ(entries.size(), 2U);
    const Entry& json = entries.at("project.json");
    EXPECT_EQ(json.bytes, "{\"format\":\"3dppa-project\"}\n");
    EXPECT_EQ(json.compressedSize, json.bytes.size()); // 圧縮しない
    const Entry& png = entries.at("layers/1/baseColor.png");
    EXPECT_EQ(png.compressedSize, png.bytes.size());
}

TEST_F(ProjectWriterTest, KeepsEveryFormatsValues)
{
    const std::filesystem::path path = folder() / "formats.3dppa";
    const TextureImage color = makeImage(ChannelFormat::Rgba8Srgb, 1);
    const TextureImage normal = makeImage(ChannelFormat::Rgba8Unorm, 2);
    const TextureImage roughness = makeImage(ChannelFormat::Rg8Unorm, 3);
    const TextureImage height_map = makeImage(ChannelFormat::Rg16Unorm, 4);
    ProjectWriter writer(path);
    ASSERT_TRUE(writer.open().ok());
    ASSERT_TRUE(writer.addImage("color.png", color).ok());
    ASSERT_TRUE(writer.addImage("normal.png", normal).ok());
    ASSERT_TRUE(writer.addImage("roughness.png", roughness).ok());
    ASSERT_TRUE(writer.addImage("height.png", height_map).ok());
    ASSERT_TRUE(writer.commit().ok());

    const auto entries = readZip(path);
    ASSERT_FALSE(entries.empty());
    int width = 0;
    int height = 0;
    EXPECT_EQ(decodePng(entries.at("color.png").bytes, 4, width, height), color.pixels);
    EXPECT_EQ(width, static_cast<int>(kWidth));
    EXPECT_EQ(height, static_cast<int>(kHeight));
    EXPECT_EQ(decodePng(entries.at("normal.png").bytes, 4, width, height), normal.pixels);
    // RG の形式は、値と不透明度をグレーとアルファで入れる（ADR-069）
    EXPECT_EQ(decodePng(entries.at("roughness.png").bytes, 2, width, height), roughness.pixels);
    EXPECT_EQ(decodePng16(entries.at("height.png").bytes, 2), height_map.pixels); // 16bit のまま
    // ベースカラーだけが sRGB の印を持つ
    EXPECT_NE(entries.at("color.png").bytes.find("sRGB"), std::string::npos);
    EXPECT_EQ(entries.at("normal.png").bytes.find("sRGB"), std::string::npos);
}

TEST_F(ProjectWriterTest, RejectsBrokenImages)
{
    ProjectWriter writer(folder() / "rejected.3dppa");
    ASSERT_TRUE(writer.open().ok());
    TextureImage broken = makeImage(ChannelFormat::Rgba8Srgb);
    broken.pixels.pop_back();
    EXPECT_EQ(writer.addImage("broken.png", broken).code, ProjectErrorCode::InvalidImage);
    TextureImage broken16 = makeImage(ChannelFormat::Rg16Unorm);
    broken16.pixels.resize(broken16.pixels.size() - 4); // 1 画素足りない
    EXPECT_EQ(writer.addImage("broken16.png", broken16).code, ProjectErrorCode::InvalidImage);
}

TEST_F(ProjectWriterTest, ReplacesAnExistingFileOnlyWhenCommitted)
{
    const std::filesystem::path path = folder() / "robot.3dppa";
    {
        ProjectWriter first(path);
        ASSERT_TRUE(first.open().ok());
        ASSERT_TRUE(first.addEntry("project.json", "first").ok());
        ASSERT_TRUE(first.commit().ok());
    }
    const std::string before = readFile(path);
    {
        // 途中でやめる（失敗したときと同じ）。元のファイルは残り、一時ファイルは消える
        ProjectWriter abandoned(path);
        ASSERT_TRUE(abandoned.open().ok());
        ASSERT_TRUE(abandoned.addEntry("project.json", "abandoned").ok());
    }
    EXPECT_EQ(readFile(path), before);
    EXPECT_EQ(fileCount(), 1);

    ProjectWriter second(path);
    ASSERT_TRUE(second.open().ok());
    ASSERT_TRUE(second.addEntry("project.json", "second").ok());
    ASSERT_TRUE(second.commit().ok());
    const auto entries = readZip(path);
    ASSERT_FALSE(entries.empty());
    EXPECT_EQ(entries.at("project.json").bytes, "second");
}

TEST_F(ProjectWriterTest, KeepsTheExistingFileWhenItCannotBeReplaced)
{
    const std::filesystem::path path = folder() / "read-only.3dppa";
    {
        ProjectWriter first(path);
        ASSERT_TRUE(first.open().ok());
        ASSERT_TRUE(first.addEntry("project.json", "first").ok());
        ASSERT_TRUE(first.commit().ok());
    }
    const std::string before = readFile(path);
    std::filesystem::permissions(path,
                                 std::filesystem::perms::owner_write
                                     | std::filesystem::perms::group_write
                                     | std::filesystem::perms::others_write,
                                 std::filesystem::perm_options::remove);
    ProjectWriter second(path);
    ASSERT_TRUE(second.open().ok());
    ASSERT_TRUE(second.addEntry("project.json", "second").ok());
    const auto error = second.commit();
    std::filesystem::permissions(path,
                                 std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::add);
    EXPECT_EQ(error.code, ProjectErrorCode::ReplaceFailed);
    EXPECT_EQ(readFile(path), before);
    EXPECT_EQ(fileCount(), 1);
}

TEST_F(ProjectWriterTest, ReportsAMissingFolderAndUnopenedWrites)
{
    ProjectWriter missing(folder() / "missing" / "robot.3dppa");
    EXPECT_EQ(missing.open().code, ProjectErrorCode::CreateFailed);
    EXPECT_EQ(missing.addEntry("project.json", "{}").code, ProjectErrorCode::NotOpen);
    EXPECT_EQ(missing.commit().code, ProjectErrorCode::NotOpen);
    EXPECT_EQ(fileCount(), 0);
}
