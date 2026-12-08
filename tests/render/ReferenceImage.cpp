#include "render/ReferenceImage.h"

#include "render/Image.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace ppa3d::test {

namespace {

constexpr std::string_view kUpdateVariable = "PPA3D_UPDATE_REFERENCE_IMAGES";

/// 環境変数が "1" か
bool environmentFlag(std::string_view name)
{
    const std::string terminated(name);
#ifdef _MSC_VER
    // MSVC では std::getenv が非推奨の警告（C4996）になるので _dupenv_s を使う
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, terminated.c_str()) != 0 || value == nullptr) {
        return false;
    }
    const std::string text(value);
    std::free(value); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    return text == "1";
#else
    const char* value = std::getenv(terminated.c_str()); // NOLINT(concurrency-mt-unsafe)
    return value != nullptr && std::string_view(value) == "1";
#endif
}

std::filesystem::path outputImage(std::string_view name)
{
    std::filesystem::path path = std::filesystem::path(PPA3D_TEST_OUTPUT_DIR) / "render"
                                 / (std::string(name) + ".png");
    return path.make_preferred();
}

} // namespace

bool updateReferenceImagesRequested()
{
    return environmentFlag(kUpdateVariable);
}

std::filesystem::path referenceImagePath(std::string_view name)
{
    std::filesystem::path path = std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "render"
                                 / (std::string(name) + ".png");
    return path.make_preferred(); // メッセージに出すので区切り文字をそろえる
}

testing::AssertionResult matchesReference(std::string_view name,
                                          const Image& actual,
                                          std::string_view gpu_name,
                                          const ImageTolerance& tolerance)
{
    const std::filesystem::path reference = referenceImagePath(name);
    const std::optional<Image> expected = loadPng(reference);
    if (!expected) {
        return testing::AssertionFailure()
               << "cannot read the reference image " << reference.string() << " (run with "
               << kUpdateVariable << "=1 to create it, or check that Git LFS fetched it)";
    }
    const ImageComparison comparison = compareImages(*expected, actual, tolerance);
    // 許容誤差を決める・見直すときのために、一致したときも差を出しておく
    std::cout << "[ compare  ] " << name << " on " << gpu_name << ": " << comparison.summary()
              << '\n';
    if (comparison.matches) {
        return testing::AssertionSuccess();
    }
    const std::filesystem::path actual_path = outputImage(std::string(name) + "-actual");
    const std::filesystem::path diff_path = outputImage(std::string(name) + "-diff");
    const bool saved = savePng(actual_path, actual)
                       && (comparison.diff.rgba.empty() || savePng(diff_path, comparison.diff));
    auto failure = testing::AssertionFailure();
    failure << name << " differs from the reference on " << gpu_name << ": " << comparison.summary()
            << " (tolerance: channel " << tolerance.channel << ", ratio " << tolerance.mismatchRatio
            << ")";
    if (saved) {
        failure << "\n  actual: " << actual_path.string() << "\n  diff:   " << diff_path.string();
    }
    return failure;
}

} // namespace ppa3d::test
