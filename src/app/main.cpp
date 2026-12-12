#include "app/MainWindow.h"
#include "app/PortableSettings.h"
#include "app/QtLogBridge.h"
#include "core/Bounds.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/MeshBvh.h"
#include "core/Primitives.h"
#include "core/Version.h"
#include "render/MeshRenderer.h"
#include "rhi/InitError.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/Surface.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QMessageBox>
#include <QString>
#include <QSysInfo>
#include <QVersionNumber>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>

namespace {

ppa3d::core::LogConfig makeLogConfig()
{
    ppa3d::core::LogConfig config;
#ifdef NDEBUG
    config.level = ppa3d::core::LogLevel::Info;
#else
    config.level = ppa3d::core::LogLevel::Debug;
#endif
    config.file = std::filesystem::path(ppa3d::app::portableLogFilePath().toStdWString());
    return config;
}

ppa3d::rhi::vk::InstanceDesc makeInstanceDesc()
{
    ppa3d::rhi::vk::InstanceDesc desc;
    desc.applicationName = QApplication::applicationName().toStdString();
    const QVersionNumber version = QVersionNumber::fromString(QApplication::applicationVersion());
    desc.applicationVersion
        = VK_MAKE_API_VERSION(0,
                              static_cast<std::uint32_t>(version.majorVersion()),
                              static_cast<std::uint32_t>(version.minorVersion()),
                              static_cast<std::uint32_t>(version.microVersion()));
    return desc;
}

/// Vulkan を初期化できなかったときに利用者へ見せる文言（N-06）
QString vulkanInitErrorText(ppa3d::rhi::InitErrorCode code)
{
    using ppa3d::rhi::InitErrorCode;
    QString reason;
    QString remedy = QCoreApplication::translate(
        "Startup", "Install or update the graphics driver. See the log file for details.");
    switch (code) {
    case InitErrorCode::LoaderNotFound:
        reason = QCoreApplication::translate("Startup", "Vulkan is not available on this computer.");
        break;
    case InitErrorCode::ApiVersionTooOld:
        reason = QCoreApplication::translate(
            "Startup",
            "This application requires a GPU and graphics driver that support Vulkan 1.3.");
        break;
    case InitErrorCode::CreateFailed:
        reason = QCoreApplication::translate("Startup", "Failed to initialize Vulkan.");
        break;
    case InitErrorCode::NoSuitableGpu:
        reason = QCoreApplication::translate(
            "Startup",
            "No GPU that supports Vulkan 1.3 and the features this application needs was found.");
        break;
    case InitErrorCode::DeviceCreateFailed:
        reason = QCoreApplication::translate("Startup", "Failed to initialize the GPU.");
        break;
    case InitErrorCode::SurfaceCreateFailed:
        reason = QCoreApplication::translate("Startup", "Failed to prepare the window for drawing.");
        break;
    case InitErrorCode::ResourceCreateFailed:
        reason = QCoreApplication::translate("Startup", "Failed to prepare the data for drawing.");
        break;
    case InitErrorCode::ShaderLoadFailed:
        // 配布物の shaders/ が欠けている（展開の失敗など）ことが多い。ドライバの問題ではない
        reason = QCoreApplication::translate("Startup", "Failed to load the shaders.");
        remedy
            = QCoreApplication::translate("Startup",
                                          "The application files may be incomplete. Extract "
                                          "the application again. See the log file for details.");
        break;
    }
    return reason + QStringLiteral("\n\n") + remedy;
}

/// Vulkan の instance と device、描く中身。宣言と逆の順（mesh → device → instance）に破棄される
struct VulkanContext
{
    std::unique_ptr<ppa3d::rhi::vk::Instance> instance;
    std::unique_ptr<ppa3d::rhi::vk::Device> device;
    /// 表示するモデル（最初は組み込みの立方体。「ファイル > 開く」（#35）で読み込んだモデルに替える）。
    /// rhi の抽象（rhi::Device）だけで描く（ADR-030）
    std::unique_ptr<ppa3d::render::MeshRenderer> mesh;
    /// 表示するモデルの範囲（最初はこれが収まるようにカメラを置く）
    ppa3d::core::Bounds bounds;
    /// 表示するモデルの BVH（ブラシカーソルの当たり判定。#80）
    ppa3d::core::MeshBvh bvh;
};

/// シェーダー（.spv）の置き場所：実行ファイルの隣の shaders/（architecture.md 4.3）
std::filesystem::path shaderDirectory()
{
    const QDir app_dir(QCoreApplication::applicationDirPath());
    return {QDir::toNativeSeparators(app_dir.filePath(QStringLiteral("shaders"))).toStdWString()};
}

/// 起動オプション
struct StartupOptions
{
    /// --gpu <番号>：使う GPU。番号はログに出す GPU の一覧の番号
    std::optional<std::uint32_t> gpuIndex;
    /// --measure-strokes：ストロークの遅延とフレームの時間を測り、ログに出す（#87、ADR-049）
    bool measureStrokes = false;
};

StartupOptions parseStartupOptions()
{
    StartupOptions options;
    QCommandLineParser parser;
    const QCommandLineOption
        gpu_option(QStringLiteral("gpu"),
                   QCoreApplication::translate("Startup",
                                               "Index of the GPU to use (listed in the log)."),
                   QStringLiteral("index"));
    parser.addOption(gpu_option);
    const QCommandLineOption measure_option(
        QStringLiteral("measure-strokes"),
        QCoreApplication::translate("Startup",
                                    "Measure the latency of brush strokes and write it to the "
                                    "log."));
    parser.addOption(measure_option);
    if (!parser.parse(QCoreApplication::arguments())) {
        ppa3d::core::log::warning("app",
                                  "Ignoring command line: {}",
                                  parser.errorText().toStdString());
    }
    options.measureStrokes = parser.isSet(measure_option);
    if (!parser.isSet(gpu_option)) {
        return options;
    }
    bool is_number = false;
    const uint index = parser.value(gpu_option).toUInt(&is_number);
    if (!is_number) {
        ppa3d::core::log::warning("app",
                                  "Ignoring --gpu {}: not a GPU index",
                                  parser.value(gpu_option).toStdString());
        return options;
    }
    options.gpuIndex = static_cast<std::uint32_t>(index);
    return options;
}

/// Vulkan の instance と device を作り、シェーダーを読む。失敗したら理由を表示して false を返す
bool createVulkan(VulkanContext& context, const StartupOptions& options)
{
    try {
        context.instance = ppa3d::rhi::vk::Instance::create(makeInstanceDesc());
        ppa3d::rhi::vk::DeviceDesc device_desc;
        device_desc.gpuIndex = options.gpuIndex;
        device_desc.frameTiming = options.measureStrokes;
        context.device = ppa3d::rhi::vk::Device::create(*context.instance, device_desc);
        const ppa3d::core::Model model = ppa3d::core::makeCubeModel();
        context.mesh = ppa3d::render::MeshRenderer::create(*context.device,
                                                           shaderDirectory(),
                                                           model);
        context.bounds = ppa3d::core::computeBounds(model.mesh);
        context.bvh = ppa3d::core::MeshBvh(model.mesh);
        return true;
    } catch (const ppa3d::rhi::InitError& e) {
        ppa3d::core::log::critical("app", "Vulkan initialization failed: {}", e.what());
        QMessageBox box(QMessageBox::Critical,
                        QApplication::applicationName(),
                        vulkanInitErrorText(e.code()));
        if (e.code() == ppa3d::rhi::InitErrorCode::NoSuitableGpu) {
            // GPU ごとの対応していない理由（英語）を「詳細」に出す
            box.setDetailedText(QString::fromUtf8(e.what()));
        }
        box.exec();
        return false;
    }
}

/// 選んだ GPU の情報を、画面に出す形に整える（N-06）
ppa3d::app::GpuDisplayInfo makeGpuDisplayInfo(const ppa3d::rhi::vk::GpuInfo& gpu)
{
    ppa3d::app::GpuDisplayInfo info;
    info.name = QString::fromStdString(gpu.name);
    switch (gpu.type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        info.type = QCoreApplication::translate("Startup", "Discrete GPU");
        break;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        info.type = QCoreApplication::translate("Startup", "Integrated GPU");
        break;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        info.type = QCoreApplication::translate("Startup", "Virtual GPU");
        break;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        info.type = QCoreApplication::translate("Startup", "Software (CPU)");
        break;
    default:
        info.type = QCoreApplication::translate("Startup", "Other");
        break;
    }
    info.vulkanVersion = QString::fromStdString(ppa3d::rhi::vk::apiVersionText(gpu.apiVersion));
    info.apiVersion = QString::fromStdString(
        ppa3d::rhi::vk::apiVersionText(ppa3d::rhi::vk::kRequiredApiVersion));
    info.driver = QString::fromStdString(gpu.driverName + ' ' + gpu.driverInfo).trimmed();
    if (info.driver.isEmpty()) {
        info.driver = QCoreApplication::translate("Startup", "Unknown driver");
    }
    return info;
}

/// アプリ本体。main から例外を漏らさないように分けている
int run(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(
        QString::fromUtf8(ppa3d::core::kAppName.data(),
                          static_cast<qsizetype>(ppa3d::core::kAppName.size())));
    QApplication::setApplicationVersion(
        QString::fromUtf8(ppa3d::core::versionString().data(),
                          static_cast<qsizetype>(ppa3d::core::versionString().size())));

    // ログ（ADR-016）：Qt のログもここに流す。破棄は逆順（ブリッジ → セッション）
    const ppa3d::core::LogSession log_session(makeLogConfig());
    const ppa3d::app::QtLogBridge qt_log_bridge;

    namespace log = ppa3d::core::log;
    try {
        log::info("app", "{} {} started", ppa3d::core::kAppName, ppa3d::core::versionString());
        log::info("app", "Qt {} ({})", qVersion(), QSysInfo::buildAbi().toStdString());
        log::info("app",
                  "OS {} ({})",
                  QSysInfo::prettyProductName().toStdString(),
                  QSysInfo::currentCpuArchitecture().toStdString());
        if (log_session.fileEnabled()) {
            log::info("app",
                      "Log file: {}",
                      QDir::toNativeSeparators(ppa3d::app::portableLogFilePath()).toStdString());
        }

        // Vulkan は MainWindow より先に作り、後に破棄する
        const StartupOptions options = parseStartupOptions();
        VulkanContext vulkan;
        if (!createVulkan(vulkan, options)) {
            return EXIT_FAILURE;
        }

        int exit_code = 0;
        {
            // viewport は Vulkan のヘッダを見ないので、surface の作り方をここで渡す
            auto surface_factory =
                [&vulkan](
                    const ppa3d::rhi::SurfaceDesc& desc) -> std::unique_ptr<ppa3d::rhi::Surface> {
                return ppa3d::rhi::vk::Surface::create(*vulkan.instance,
                                                       *vulkan.device,
                                                       desc,
                                                       vulkan.mesh.get());
            };
            // 「ファイル > 開く」で読み込んだモデルと、そのドキュメント（#81）を描画に渡す
            ppa3d::app::RenderLink render_link{
                .uploadModel =
                    [&vulkan](const ppa3d::core::Model& model) {
                        return vulkan.mesh->setModel(model);
                    },
                .bindDocument =
                    [&vulkan](const ppa3d::core::Document* document) {
                        return vulkan.mesh->setDocument(document);
                    },
                .takeStrokeChanges =
                    [&vulkan] { return vulkan.mesh->paintTextures().takeStrokeChanges(); },
                .documentChanged = [&vulkan] { vulkan.mesh->paintTextures().markAllDirty(); },
                .layerReleaser = [&vulkan] { return vulkan.mesh->paintTextures().layerReleaser(); },
                .pollThumbnails =
                    [&vulkan] { return vulkan.mesh->paintTextures().pollThumbnails(); },
                .textureReader
                = {.poll =
                       [&vulkan](std::size_t texture_set) {
                           return vulkan.mesh->paintTextures().pollComposite(texture_set);
                       },
                   .cancel = [&vulkan] { vulkan.mesh->paintTextures().cancelCompositeRead(); }},
                .layerReader
                = {.poll =
                       [&vulkan](ppa3d::core::LayerId layer, ppa3d::core::Channel channel) {
                           return vulkan.mesh->paintTextures().pollLayer(layer, channel);
                       },
                   .cancel = [&vulkan] { vulkan.mesh->paintTextures().cancelLayerRead(); }},
                .uploadLayer =
                    [&vulkan](ppa3d::core::LayerId layer,
                              ppa3d::core::Channel channel,
                              const ppa3d::core::TextureImage& image) {
                        return vulkan.mesh->paintTextures().uploadLayer(layer, channel, image);
                    },
                .maxTextureSize = vulkan.device->maxTextureDimension()};
            ppa3d::app::MainWindow window(makeGpuDisplayInfo(vulkan.device->gpu()),
                                          surface_factory,
                                          std::move(render_link));
            window.viewport()->setSceneBounds(vulkan.bounds);
            window.viewport()->setPickingBvh(std::move(vulkan.bvh));
            window.viewport()->setStrokeTimingEnabled(options.measureStrokes);
            window.show();
            exit_code = QApplication::exec();
        }
        log::info("app", "Exited with code {}", exit_code);
        return exit_code;
    } catch (const std::exception& e) {
        log::critical("app", "Unhandled exception: {}", e.what());
        return EXIT_FAILURE;
    }
}

} // namespace

int main(int argc, char* argv[])
{
    try {
        return run(argc, argv);
    } catch (...) {
        // ログを開始する前（QApplication・LogSession の作成）の失敗。出力先が無いので終了だけする
        return EXIT_FAILURE;
    }
}
