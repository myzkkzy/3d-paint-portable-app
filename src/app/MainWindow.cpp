#include "app/MainWindow.h"

#include "app/AutosaveStore.h"
#include "app/BrushPanel.h"
#include "app/ChannelViewMenu.h"
#include "app/ExportNames.h"
#include "app/GpuMemory.h"
#include "app/LayerPanel.h"
#include "app/ModelTextureImport.h"
#include "app/PanelScrollArea.h"
#include "app/PortableSettings.h"
#include "app/ProjectLoader.h"
#include "app/ProjectSaver.h"
#include "app/RecentFiles.h"
#include "app/TextureExporter.h"
#include "core/Bounds.h"
#include "core/Brush.h"
#include "core/Channel.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/LayerCommands.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/MeshBvh.h"
#include "core/NewDocument.h"
#include "core/StrokeCommand.h"
#include "core/TextureSetCommands.h"
#include "core/UvCheck.h"
#include "core/Version.h"
#include "io/AssimpImporter.h"
#include "io/IImporter.h"
#include "io/PngWriter.h"
#include "io/ProjectJson.h"
#include "io/ProjectReader.h"
#include "io/ProjectWriter.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QStringList>
#include <QTimer>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ppa3d::app {

namespace {

// 初回起動時（settings.ini に位置が無いとき）のウィンドウサイズ
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 800;

/// settings.ini のキー：最後にモデルを開いたフォルダ
constexpr const char* kLastOpenFolderKey = "paths/lastOpenFolder";
/// settings.ini のキー：最後にテクスチャを書き出したフォルダ
constexpr const char* kLastExportFolderKey = "paths/lastExportFolder";
/// settings.ini のキー：最後にプロジェクトを保存したフォルダ（#96）
constexpr const char* kLastProjectFolderKey = "paths/lastProjectFolder";
// 最近使ったファイルのメニューで、パスを省かずに出す幅（論理ピクセル。長ければ途中を省く）
constexpr int kRecentFileTextWidth = 480;
/// settings.ini のキー：新規作成のテクスチャの既定の解像度（"256"〜"8K"。ADR-038）
constexpr const char* kDefaultTextureResolutionKey = "document/defaultTextureResolution";
/// settings.ini のキー：自動保存の間隔（分。0 で自動保存しない。#99、ADR-060）
constexpr const char* kAutosaveIntervalKey = "autosave/intervalMinutes";
/// 自動保存の間隔の既定値と上限（分）
constexpr int kDefaultAutosaveMinutes = 5;
constexpr int kMaxAutosaveMinutes = 24 * 60;
/// 1 分（ミリ秒）
constexpr int kMinuteMs = 60 * 1000;
/// 保存・書き出しなどの途中で自動保存できなかったときに、やり直すまでの時間（ミリ秒）
constexpr int kAutosaveRetryMs = 10 * 1000;
/// 自動保存したことをステータスバーに出す時間（ミリ秒）
constexpr int kAutosaveMessageMs = 3000;

/// 1 MiB
constexpr double kMebibyte = 1024.0 * 1024.0;
/// RGBA8 の 1 テクセルのバイト数
constexpr std::uint32_t kRgba8Bytes = 4;

/// 割合（0〜1）を百分率にする
constexpr double kPercent = 100.0;

/// ステータスバーに一時的なメッセージを出す時間（ミリ秒）
constexpr int kTransientMessageMs = 2000;
/// GPU メモリが足りなくなりそうなときの知らせを出しておく時間（#102）
constexpr int kLowMemoryMessageMs = 10000;
/// 履歴を捨てた後、次に捨てるかを決めるまでに待つ、GPU メモリの表示の更新の回数（#102）
constexpr int kGpuMemoryReleaseWaitTicks = static_cast<int>(rhi::kFramesInFlight) + 1;
/// ロックしたレイヤーに塗ろうとしたときの知らせを出す時間（ミリ秒）。
/// 押したときに出すので、ドラッグし終えてからも読めるよう長めにする（#93）
constexpr int kLockedMessageMs = 5000;
/// 半径から直径にする倍率
constexpr float kDiameterPerRadius = 2.0F;

/// 読み込みに失敗した理由を利用者向けの文言にする（ADR-011。io はエラーコードだけを返す）
QString importErrorText(io::ImportErrorCode code)
{
    switch (code) {
    case io::ImportErrorCode::FileNotFound:
        return MainWindow::tr("The file was not found or could not be opened.");
    case io::ImportErrorCode::UnsupportedFormat:
        return MainWindow::tr(
            "This file format is not supported. Open a glTF (.gltf, .glb), OBJ (.obj) "
            "or FBX (.fbx) file.");
    case io::ImportErrorCode::ParseFailed:
        return MainWindow::tr("The file could not be read. It may be damaged or use features "
                              "that are not supported.");
    case io::ImportErrorCode::NoTriangles:
        return MainWindow::tr("The file contains no polygons to display.");
    case io::ImportErrorCode::TooLarge:
        return MainWindow::tr("The model is too large to load.");
    case io::ImportErrorCode::None:
        break;
    }
    return MainWindow::tr("The model could not be loaded.");
}

/// モデルのテクスチャを読み込めない理由を利用者向けの文言にする（ADR-011）
QString skippedTextureText(core::SkippedTextureReason reason)
{
    switch (reason) {
    case core::SkippedTextureReason::NotFound:
        return MainWindow::tr("the file was not found");
    case core::SkippedTextureReason::UnsupportedFormat:
        return MainWindow::tr("not a readable PNG or JPEG image (up to 8192 x 8192)");
    case core::SkippedTextureReason::UnsupportedUv:
        return MainWindow::tr("it uses a second UV set or a UV transform");
    }
    return {};
}

/// 書き出しに失敗した理由を利用者向けの文言にする（ADR-011）
QString exportErrorText(io::ExportErrorCode code)
{
    switch (code) {
    case io::ExportErrorCode::CreateFailed:
        return MainWindow::tr("The file could not be created. Check that the folder exists and "
                              "that you are allowed to save files in it.");
    case io::ExportErrorCode::WriteFailed:
        return MainWindow::tr("The file could not be written. The disk may be full.");
    case io::ExportErrorCode::ReplaceFailed:
        return MainWindow::tr("The existing file could not be replaced. It may be read-only or "
                              "open in another application.");
    case io::ExportErrorCode::EncodeFailed:
        return MainWindow::tr("The image could not be converted to PNG. There may not be enough "
                              "memory.");
    case io::ExportErrorCode::InvalidImage:
    case io::ExportErrorCode::None:
        break;
    }
    return MainWindow::tr("The texture could not be exported. See the log file for details.");
}

/// プロジェクトの保存に失敗した理由を、利用者向けの文言にする（#96、ADR-011）
QString projectErrorText(io::ProjectErrorCode code)
{
    switch (code) {
    case io::ProjectErrorCode::CreateFailed:
        return MainWindow::tr("The file could not be created. Check that the folder exists and "
                              "that you are allowed to save files in it.");
    case io::ProjectErrorCode::WriteFailed:
        return MainWindow::tr("The file could not be written. The disk may be full.");
    case io::ProjectErrorCode::ReplaceFailed:
        return MainWindow::tr("The existing file could not be replaced. It may be read-only or "
                              "open in another application.");
    case io::ProjectErrorCode::EncodeFailed:
        return MainWindow::tr("A layer could not be converted to PNG. There may not be enough "
                              "memory.");
    case io::ProjectErrorCode::InvalidImage:
    case io::ProjectErrorCode::NotOpen:
    case io::ProjectErrorCode::None:
        break;
    }
    return MainWindow::tr("The project could not be saved. See the log file for details.");
}

/// プロジェクトを開けなかった理由を、利用者向けの文言にする（#97、ADR-011）
QString projectReadErrorText(io::ProjectReadErrorCode code)
{
    switch (code) {
    case io::ProjectReadErrorCode::OpenFailed:
        return MainWindow::tr("The file was not found or could not be opened.");
    case io::ProjectReadErrorCode::NotAProject:
        return MainWindow::tr("This file is not a 3DPPA project.");
    case io::ProjectReadErrorCode::BrokenJson:
    case io::ProjectReadErrorCode::InvalidContent:
        return MainWindow::tr("The project file is damaged.");
    case io::ProjectReadErrorCode::TooNew:
        return MainWindow::tr("This project was saved by a newer version of %1. Use a newer "
                              "version to open it.")
            .arg(QApplication::applicationName());
    case io::ProjectReadErrorCode::MissingImage:
        return MainWindow::tr("The project file is damaged: a paint layer is missing.");
    case io::ProjectReadErrorCode::InvalidImage:
        return MainWindow::tr("The project file is damaged: a paint layer could not be read.");
    case io::ProjectReadErrorCode::None:
        break;
    }
    return MainWindow::tr("The project could not be opened. See the log file for details.");
}

/// 開いたモデルが、プロジェクトを保存したときのモデルと違うか（頂点数か UV の範囲。ADR-014）
bool modelDiffers(const io::SavedModelReference& saved,
                  std::size_t vertex_count,
                  const core::UvBounds& uv_bounds)
{
    // JSON の数は float と同じ値に戻るが、別のツールで書き出し直したモデルの小さな誤差は許す
    constexpr float kUvTolerance = 1.0e-4F;
    const auto near = [](float lhs, float rhs) { return std::abs(lhs - rhs) <= kUvTolerance; };
    if (saved.vertexCount != 0 && saved.vertexCount != vertex_count) {
        return true;
    }
    return saved.uvBounds.has_value()
           && !(near(saved.uvBounds->min.x, uv_bounds.min.x)
                && near(saved.uvBounds->min.y, uv_bounds.min.y)
                && near(saved.uvBounds->max.x, uv_bounds.max.x)
                && near(saved.uvBounds->max.y, uv_bounds.max.y));
}

/// 確保済みのチャンネルの画像（テクスチャセット・レイヤー（下から）・チャンネルの順）
std::vector<LayerImageRef> allocatedImages(const core::Document& document)
{
    std::vector<LayerImageRef> images;
    for (const core::TextureSet& texture_set : document.textureSets()) {
        for (const core::Layer& layer : texture_set.layers) {
            for (const core::Channel channel : core::kChannels) {
                if (layer.isAllocated(channel)) {
                    images.push_back(LayerImageRef{.layer = layer.id(), .channel = channel});
                }
            }
        }
    }
    return images;
}

/// UV の問題を、利用者向けの文言にする（F-21、ADR-035）。問題が無ければ空
QString uvWarningText(const core::UvReport& report)
{
    if (!report.isPaintable()) {
        return MainWindow::tr("This model has no usable UVs, so it cannot be painted.\n\n"
                              "Create UVs in a modeling application such as Blender, "
                              "then open the model again.");
    }
    const QLocale locale;
    QStringList problems;
    if (report.hasOverlap()) {
        // 0.1% に満たない重なりも 0.0% と出さない
        constexpr double kSmallestShown = 0.1;
        const double percent = std::max(report.overlapRatio * kPercent, kSmallestShown);
        problems << MainWindow::tr("The UVs overlap: %1% of the used UV area is shared by more "
                                   "than one place (%2 of %3 triangles). Painting one of these "
                                   "places also paints the others.")
                        .arg(locale.toString(percent, 'f', 1),
                             locale.toString(static_cast<qulonglong>(report.overlappingTriangles)),
                             locale.toString(static_cast<qulonglong>(report.triangleCount)));
    }
    if (report.collapsedTriangles > 0) {
        problems << MainWindow::tr("%1 of %2 triangles have no UV area and cannot be painted.")
                        .arg(locale.toString(static_cast<qulonglong>(report.collapsedTriangles)),
                             locale.toString(static_cast<qulonglong>(report.triangleCount)));
    }
    return problems.join(QStringLiteral("\n\n"));
}

/// QString のパス → std::filesystem::path（日本語などを含むパスを失わないよう UTF-16 のまま渡す）
std::filesystem::path toPath(const QString& path)
{
    return {QDir::toNativeSeparators(path).toStdWString()};
}

} // namespace

MainWindow::MainWindow(GpuDisplayInfo gpu,
                       viewport::SurfaceFactory surface_factory,
                       RenderLink render_link,
                       QWidget* parent)
    : QMainWindow(parent)
    , m_settings(createPortableSettings())
    , m_autosave(std::make_unique<AutosaveStore>(portableAutosaveFolder()))
    , m_gpu(std::move(gpu))
    , m_renderLink(std::move(render_link))
{
    setWindowTitle(QApplication::applicationName());
    resize(kDefaultWidth, kDefaultHeight);

    // 中央は Vulkan の描画先（ネイティブウィンドウ）
    // UI 文字列は tr() で書き、元の文字列は英語（ADR-011）。日本語は 1.0 で翻訳ファイルから与える
    m_viewport = new viewport::ViewportWidget(std::move(surface_factory), this);
    setCentralWidget(m_viewport);
    connect(m_viewport, &viewport::ViewportWidget::strokeStarted, this, &MainWindow::prepareStroke);
    connect(m_viewport, &viewport::ViewportWidget::strokeCommitted, this, &MainWindow::recordStroke);

    createBrushDock();
    createLayerDock();
    createMenus();
    createStatusBar();
    restoreWindowState();
    setupAutosave();
    // モデル・プロジェクトのファイルをドロップして開く（#100）。ビューポートの上に落としても、ここで受ける
    setAcceptDrops(true);
    // 画面を出してから、前回に異常終了して残った作業を復元するか尋ねる
    QTimer::singleShot(0, this, &MainWindow::startUp);
}

MainWindow::~MainWindow()
{
    // 描画がドキュメントを指したまま残らないようにする
    if (m_document && m_renderLink.bindDocument) {
        static_cast<void>(m_renderLink.bindDocument(nullptr));
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (isBusy()) {
        // 書きかけのファイルを壊さないよう、保存・読み込み・書き出しの途中では閉じない
        event->ignore();
        statusBar()->showMessage(tr("Wait until the current operation finishes before closing"));
        return;
    }
    if (confirmUnsavedChanges([this] { close(); }) != UnsavedChangesAnswer::Proceed) {
        event->ignore(); // やめた、または保存できてから閉じ直す
        return;
    }
    // 普通に終了するので、自動保存を消す（保存しないを選んだときも。復元した作業も）
    stopAutosave();
    m_autosave->end();
    if (const std::optional<RecoverableWork> work = std::exchange(m_recoveredWork, std::nullopt)) {
        AutosaveStore::remove(*work);
    }
    saveWindowState();
    QMainWindow::closeEvent(event);
}

void MainWindow::createBrushDock()
{
    m_brushPanel = new BrushPanel(this);
    m_brushDock = new QDockWidget(tr("Brush"), this);
    m_brushDock->setObjectName("brushDock"); // 配置の保存（saveState）に使う名前
    // 低いウィンドウでは Brush パネルをスクロールし、Layers パネルの高さを残す（#201、ADR-075）
    m_brushDock->setWidget(new PanelScrollArea(m_brushPanel, m_brushDock));
    addDockWidget(Qt::RightDockWidgetArea, m_brushDock);

    m_viewport->setBrush(m_brushPanel->brush());
    connect(m_brushPanel,
            &BrushPanel::brushChanged,
            m_viewport,
            &viewport::ViewportWidget::setBrush);
}

void MainWindow::createLayerDock()
{
    m_layerPanel = new LayerPanel(this);
    m_layerDock = new QDockWidget(tr("Layers"), this);
    m_layerDock->setObjectName("layerDock"); // 配置の保存（saveState）に使う名前
    m_layerDock->setWidget(m_layerPanel);
    addDockWidget(Qt::RightDockWidgetArea, m_layerDock); // Brush パネルの下

    // 一覧の項目のシグナルの中で一覧を作り直す（項目を消す）と、Qt が処理中の項目を指したままになるので、
    // 選択と表示切替は処理が終わってから受け取る
    connect(m_layerPanel,
            &LayerPanel::layerSelected,
            this,
            &MainWindow::selectLayer,
            Qt::QueuedConnection);
    connect(m_layerPanel, &LayerPanel::textureSetSelected, this, &MainWindow::selectTextureSet);
    connect(m_layerPanel,
            &LayerPanel::visibilityChanged,
            this,
            &MainWindow::setLayerVisible,
            Qt::QueuedConnection);
    connect(m_layerPanel, &LayerPanel::opacityPreviewed, this, &MainWindow::previewLayerOpacity);
    connect(m_layerPanel, &LayerPanel::opacityChanged, this, &MainWindow::setLayerOpacity);
    connect(m_layerPanel,
            &LayerPanel::heightStrengthPreviewed,
            this,
            &MainWindow::previewHeightStrength);
    connect(m_layerPanel, &LayerPanel::heightStrengthChanged, this, &MainWindow::setHeightStrength);
    // 選んだ項目のシグナルの中で、出し直し（setLayers）がコンボボックスの値を変えないよう、終わってから受け取る
    connect(m_layerPanel,
            &LayerPanel::blendModeChanged,
            this,
            &MainWindow::setLayerBlendMode,
            Qt::QueuedConnection);
    // 名前の書き換え・行のドラッグの処理の中で一覧を作り直さないよう、終わってから受け取る（#93）
    connect(m_layerPanel,
            &LayerPanel::layerRenamed,
            this,
            &MainWindow::renameLayer,
            Qt::QueuedConnection);
    connect(m_layerPanel,
            &LayerPanel::layerMoved,
            this,
            &MainWindow::moveLayer,
            Qt::QueuedConnection);
    connect(m_layerPanel,
            &LayerPanel::lockChanged,
            this,
            &MainWindow::setLayerLocked,
            Qt::QueuedConnection);

    constexpr int kThumbnailPollMilliseconds = 50;
    m_thumbnailTimer = new QTimer(this);
    m_thumbnailTimer->setInterval(kThumbnailPollMilliseconds);
    connect(m_thumbnailTimer, &QTimer::timeout, this, &MainWindow::pollThumbnails);
}

void MainWindow::refreshLayerPanel()
{
    if (m_layerPanel == nullptr) {
        return;
    }
    // テクスチャセット（マテリアル）の名前。モデルに名前が無ければ番号で出す
    QStringList texture_sets;
    if (m_document) {
        for (std::size_t i = 0; i < m_document->textureSets().size(); ++i) {
            texture_sets << textureSetName(i);
        }
    }
    m_layerPanel->setTextureSets(texture_sets, currentTextureSetIndex());
    m_layerPanel->setHeightStrength(
        m_document && currentTextureSetIndex() < m_document->textureSets().size()
            ? m_document->textureSets().at(currentTextureSetIndex()).heightStrength
            : core::kDefaultHeightStrength);

    std::vector<LayerRow> rows;
    core::LayerId active{};
    if (m_document && currentTextureSetIndex() < m_document->textureSets().size()) {
        const core::TextureSet& texture_set = m_document->textureSets().at(currentTextureSetIndex());
        rows.reserve(texture_set.layers.size());
        for (const core::Layer& layer : texture_set.layers) {
            rows.push_back(LayerRow{.id = layer.id(),
                                    .name = QString::fromStdString(layer.name()),
                                    .visible = layer.isVisible(),
                                    .opacity = layer.opacity(),
                                    .blendMode = layer.blendMode(),
                                    .locked = layer.isLocked(),
                                    .painted = layer.isAllocated(core::Channel::BaseColor)});
        }
        active = texture_set.activeLayer;
    }
    m_layerPanel->setLayers(rows, active);
    m_layerPanel->setEnabled(m_document.has_value());
}

void MainWindow::selectLayer(core::LayerId layer)
{
    // 塗る対象を替えるだけで、画素も見た目も変えないので、履歴には入れない（ADR-055）
    if (m_document && !m_strokeInProgress
        && m_document->textureSetOf(layer) == std::optional<std::size_t>{currentTextureSetIndex()}) {
        m_document->textureSets().at(currentTextureSetIndex()).activeLayer = layer;
    }
    updateUndoActions(); // 塗っている最中なら、パネルの選択を元に戻す
}

void MainWindow::selectTextureSet(std::size_t texture_set)
{
    // 塗っている最中は替えない（ストロークの対象がそろわなくなる）。パネルの選択は updateUndoActions で戻す
    if (m_document && !m_strokeInProgress && m_document->setActiveTextureSet(texture_set)) {
        statusBar()
            ->showMessage(tr("Painting on texture set \"%1\"").arg(textureSetName(texture_set)),
                          kTransientMessageMs);
    }
    updateUndoActions();
}

void MainWindow::setLayerVisible(core::LayerId layer, bool visible)
{
    executeCommand(std::make_unique<core::SetLayerVisibleCommand>(layer, visible));
}

void MainWindow::previewLayerOpacity(core::LayerId layer, float opacity)
{
    if (!m_document || m_strokeInProgress) {
        return;
    }
    core::Layer* target = m_document->findLayer(layer);
    if (target == nullptr) {
        return;
    }
    if (m_opacityDragLayer != layer) {
        m_opacityDragLayer = layer;
        m_opacityDragStart = target->opacity();
    }
    target->setOpacity(opacity);
    notifyDocumentChanged();
}

void MainWindow::setLayerOpacity(core::LayerId layer, float opacity)
{
    if (m_document && m_opacityDragLayer == layer) {
        // ドラッグの間に直接変えた値を戻してから、1 回の操作として実行する
        if (core::Layer* target = m_document->findLayer(layer)) {
            target->setOpacity(m_opacityDragStart);
        }
        m_opacityDragLayer = core::LayerId{};
        notifyDocumentChanged(); // 実行できなかった（値が同じ）ときも、戻した値で合成し直す
    }
    executeCommand(std::make_unique<core::SetLayerOpacityCommand>(layer, opacity));
}

// テクスチャセットの番号と強さは、LayerPanel のシグナルの形のまま受ける
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void MainWindow::previewHeightStrength(std::size_t texture_set, float strength)
{
    if (!m_document || m_strokeInProgress || texture_set >= m_document->textureSets().size()) {
        return;
    }
    core::TextureSet& target = m_document->textureSets().at(texture_set);
    if (m_heightDragSet != texture_set) {
        m_heightDragSet = texture_set;
        m_heightDragStart = target.heightStrength;
    }
    // 強さは描くときに読むだけで、合成は変わらない。描き直すだけでよい
    target.heightStrength = core::clampHeightStrength(strength);
    m_viewport->update();
}

void MainWindow::setHeightStrength(std::size_t texture_set, float strength)
{
    if (m_document && m_heightDragSet == texture_set
        && texture_set < m_document->textureSets().size()) {
        // ドラッグの間に直接変えた値を戻してから、1 回の操作として実行する
        m_document->textureSets().at(texture_set).heightStrength = m_heightDragStart;
        m_viewport->update(); // 実行できなかった（値が同じ）ときも、戻した値で描き直す
    }
    m_heightDragSet.reset();
    executeCommand(std::make_unique<core::SetHeightStrengthCommand>(texture_set, strength));
}

void MainWindow::setLayerBlendMode(core::LayerId layer, core::BlendMode mode)
{
    executeCommand(std::make_unique<core::SetLayerBlendModeCommand>(layer, mode));
}

void MainWindow::renameLayer(core::LayerId layer, const QString& name)
{
    executeCommand(std::make_unique<core::RenameLayerCommand>(layer, name.trimmed().toStdString()));
}

void MainWindow::setLayerLocked(core::LayerId layer, bool locked)
{
    executeCommand(std::make_unique<core::SetLayerLockedCommand>(layer, locked));
}

void MainWindow::moveLayer(core::LayerId layer, std::size_t position)
{
    executeCommand(std::make_unique<core::MoveLayerCommand>(layer, position));
}

void MainWindow::moveActiveLayer(int steps)
{
    const core::TextureSet* texture_set = currentTextureSet();
    const core::Layer* layer = activeLayer();
    if (texture_set == nullptr || layer == nullptr) {
        return;
    }
    const std::size_t position = texture_set->indexOf(layer->id());
    if (steps < 0 && position == 0) {
        return; // 一番下
    }
    moveLayer(layer->id(), steps > 0 ? position + 1 : position - 1);
}

QString MainWindow::textureSetName(std::size_t texture_set) const
{
    if (!m_document || texture_set >= m_document->textureSets().size()) {
        return {};
    }
    const std::string& name = m_document->textureSets().at(texture_set).name;
    return name.empty() ? tr("Material %1").arg(static_cast<qulonglong>(texture_set + 1))
                        : QString::fromStdString(name);
}

std::size_t MainWindow::currentTextureSetIndex() const
{
    return m_document ? m_document->activeTextureSet() : 0;
}

const core::TextureSet* MainWindow::currentTextureSet() const
{
    if (!m_document || currentTextureSetIndex() >= m_document->textureSets().size()) {
        return nullptr;
    }
    return &m_document->textureSets().at(currentTextureSetIndex());
}

const core::Layer* MainWindow::activeLayer() const
{
    const core::TextureSet* texture_set = currentTextureSet();
    if (texture_set == nullptr) {
        return nullptr;
    }
    const std::size_t index = texture_set->indexOf(texture_set->activeLayer);
    return index < texture_set->layers.size() ? &texture_set->layers.at(index) : nullptr;
}

void MainWindow::startThumbnailPolling()
{
    if (m_thumbnailTimer != nullptr && m_renderLink.pollThumbnails) {
        m_thumbnailTimer->start();
    }
}

void MainWindow::pollThumbnails()
{
    if (!m_renderLink.pollThumbnails) {
        m_thumbnailTimer->stop();
        return;
    }
    render::ThumbnailPoll poll = m_renderLink.pollThumbnails();
    for (const render::LayerThumbnail& thumbnail : poll.ready) {
        m_layerPanel->setThumbnail(thumbnail.layer, thumbnail.image);
    }
    if (!poll.pending) {
        m_thumbnailTimer->stop();
    }
}

void MainWindow::createMenus()
{
    QMenu* file_menu = menuBar()->addMenu(tr("&File"));
    QAction* open_action = file_menu->addAction(tr("&Open..."));
    open_action->setShortcut(QKeySequence::Open);
    connect(open_action, &QAction::triggered, this, &MainWindow::openFile);
    m_recentFilesMenu = file_menu->addMenu(tr("Open &Recent"));
    // ファイルメニューを開くたびに、無いファイルを外して作り直す（#100、ADR-061）
    connect(file_menu, &QMenu::aboutToShow, this, &MainWindow::updateRecentFilesMenu);
    updateRecentFilesMenu();
    file_menu->addSeparator();
    m_saveAction = file_menu->addAction(tr("&Save"));
    m_saveAction->setShortcut(QKeySequence::Save);
    connect(m_saveAction, &QAction::triggered, this, &MainWindow::saveProject);
    m_saveAsAction = file_menu->addAction(tr("Save &As..."));
    // Windows では QKeySequence::SaveAs に既定のキーが無いので、ほかのアプリの慣習どおりに決める
    m_saveAsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    connect(m_saveAsAction, &QAction::triggered, this, &MainWindow::saveProjectAs);
    file_menu->addSeparator();
    m_exportAction = file_menu->addAction(tr("&Export Textures..."));
    m_exportAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    connect(m_exportAction, &QAction::triggered, this, &MainWindow::exportTextures);
    updateFileActions();
    file_menu->addSeparator();
    QAction* quit_action = file_menu->addAction(tr("E&xit"));
    quit_action->setShortcut(QKeySequence::Quit);
    connect(quit_action, &QAction::triggered, this, &QWidget::close);

    // 取り消し・やり直し（#89、F-10、F-49）。Windows の慣習どおり Ctrl+Z・Ctrl+Y（Ctrl+Shift+Z も）
    QMenu* edit_menu = menuBar()->addMenu(tr("&Edit"));
    m_undoAction = edit_menu->addAction(tr("&Undo"));
    m_undoAction->setShortcut(QKeySequence::Undo);
    connect(m_undoAction, &QAction::triggered, this, &MainWindow::undo);
    m_redoAction = edit_menu->addAction(tr("&Redo"));
    m_redoAction->setShortcuts(
        {QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    connect(m_redoAction, &QAction::triggered, this, &MainWindow::redo);

    // レイヤー（#90、F-11）。一覧・不透明度・表示切替はレイヤーパネル（#91）
    QMenu* layer_menu = menuBar()->addMenu(tr("&Layer"));
    m_addLayerAction = layer_menu->addAction(tr("&New Layer"));
    m_addLayerAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    connect(m_addLayerAction, &QAction::triggered, this, &MainWindow::addLayer);
    m_deleteLayerAction = layer_menu->addAction(tr("&Delete Layer"));
    connect(m_deleteLayerAction, &QAction::triggered, this, &MainWindow::deleteLayer);
    // 複製・下との結合（#210）。Ctrl+E は書き出しに使っているので、結合にはショートカットを付けない
    m_duplicateLayerAction = layer_menu->addAction(tr("Du&plicate Layer"));
    m_duplicateLayerAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_J));
    connect(m_duplicateLayerAction, &QAction::triggered, this, &MainWindow::duplicateLayer);
    m_mergeLayerDownAction = layer_menu->addAction(tr("&Merge Down"));
    connect(m_mergeLayerDownAction, &QAction::triggered, this, &MainWindow::mergeLayerDown);
    layer_menu->addSeparator();
    // 名前の変更・ロック・並べ替え（#93、F-40）。パネルでもできる（ダブルクリック・Lock・ドラッグ）
    m_renameLayerAction = layer_menu->addAction(tr("&Rename Layer..."));
    m_renameLayerAction->setShortcut(QKeySequence(Qt::Key_F2));
    connect(m_renameLayerAction, &QAction::triggered, this, [this] {
        m_layerDock->show();
        m_layerDock->raise();
        m_layerPanel->editSelectedName();
    });
    m_lockLayerAction = layer_menu->addAction(tr("&Lock Layer"));
    m_lockLayerAction->setCheckable(true);
    connect(m_lockLayerAction, &QAction::triggered, this, [this](bool locked) {
        if (const core::Layer* layer = activeLayer()) {
            setLayerLocked(layer->id(), locked);
        }
    });
    m_moveLayerUpAction = layer_menu->addAction(tr("Move Layer &Up"));
    m_moveLayerUpAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_BracketRight));
    connect(m_moveLayerUpAction, &QAction::triggered, this, [this] { moveActiveLayer(1); });
    m_moveLayerDownAction = layer_menu->addAction(tr("Move Layer Do&wn"));
    m_moveLayerDownAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_BracketLeft));
    connect(m_moveLayerDownAction, &QAction::triggered, this, [this] { moveActiveLayer(-1); });
    m_layerPanel->setLayerActions(m_addLayerAction, m_deleteLayerAction);
    updateUndoActions();

    // カメラの操作（#33）。ドラッグとホイールは ViewportWidget が受ける
    QMenu* view_menu = menuBar()->addMenu(tr("&View"));
    QAction* frame_action = view_menu->addAction(tr("&Frame All"));
    frame_action->setShortcut(QKeySequence(Qt::Key_F));
    connect(frame_action, &QAction::triggered, m_viewport, &viewport::ViewportWidget::frameScene);
    // 環境光の回転（#107、ADR-073）。回すのは Shift＋右ドラッグ
    QAction* reset_light_action = view_menu->addAction(tr("&Reset Light Rotation"));
    connect(reset_light_action,
            &QAction::triggered,
            m_viewport,
            &viewport::ViewportWidget::resetEnvironmentRotation);
    // 1 チャンネルだけの表示（#105、F-27、ADR-071）
    auto* channel_menu = new ChannelViewMenu(view_menu);
    view_menu->addMenu(channel_menu);
    connect(channel_menu,
            &ChannelViewMenu::channelChanged,
            this,
            [this](std::optional<core::Channel> channel) {
                m_viewport->setDisplayChannel(channel);
                m_channelLabel->setText(ChannelViewMenu::statusText(channel));
                m_channelLabel->setVisible(channel.has_value());
            });
    view_menu->addSeparator();
    view_menu->addAction(m_brushDock->toggleViewAction()); // 閉じたパネルを出し直せるように
    view_menu->addAction(m_layerDock->toggleViewAction());

    // ブラシの大きさ（#80、F-49）。ほかの設定はブラシのパネル（#84）
    QMenu* brush_menu = menuBar()->addMenu(tr("&Brush"));
    QAction* larger_action = brush_menu->addAction(tr("&Increase Size"));
    larger_action->setShortcut(QKeySequence(Qt::Key_BracketRight));
    connect(larger_action, &QAction::triggered, this, [this] { stepBrushSize(1); });
    QAction* smaller_action = brush_menu->addAction(tr("&Decrease Size"));
    smaller_action->setShortcut(QKeySequence(Qt::Key_BracketLeft));
    connect(smaller_action, &QAction::triggered, this, [this] { stepBrushSize(-1); });

    QMenu* help_menu = menuBar()->addMenu(tr("&Help"));
    QAction* about_action = help_menu->addAction(
        tr("&About %1").arg(QApplication::applicationName()));
    connect(about_action, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::stepBrushSize(int steps)
{
    core::Brush brush = m_brushPanel->brush();
    brush.radius = core::stepBrushRadius(brush, steps);
    m_brushPanel->setBrush(brush);
    m_viewport->setBrush(brush);
    // 直径で見せる（画面上の円の大きさ）
    statusBar()->showMessage(tr("Brush size: %1 px").arg(qRound(brush.radius * kDiameterPerRadius)),
                             kTransientMessageMs);
}

void MainWindow::prepareStroke()
{
    if (!m_document) {
        return;
    }
    // 塗る対象のテクスチャセットの塗る対象のレイヤーに、ブラシで選んだチャンネルを確保する（#104、ADR-070）。
    // render が塗るのと同じレイヤー・チャンネルだけを選ぶ（ADR-044、ADR-065）
    m_strokeInProgress = true;
    const core::Brush brush = m_brushPanel->brush();
    std::vector<core::Channel> channels;
    for (const core::ChannelPaint& paint :
         core::channelPaints(core::clampPaintChannels(brush.channels), brush.color)) {
        channels.push_back(paint.channel);
    }
    m_strokeLayers = core::prepareStrokeLayers(*m_document, channels);
    // 塗る対象のテクスチャセットの塗る対象がロックしてあって塗れない（ADR-063）。塗れない理由を知らせる
    if (const core::Layer* layer = activeLayer(); layer != nullptr && layer->isLocked()) {
        statusBar()->showMessage(tr("\"%1\" is locked and cannot be painted")
                                     .arg(QString::fromStdString(layer->name())),
                                 kLockedMessageMs);
    }
    updateUndoActions();
}

void MainWindow::recordStroke()
{
    m_strokeInProgress = false;
    std::vector<core::StrokeLayer> layers = std::exchange(m_strokeLayers, {});
    if (!m_document || !m_renderLink.takeStrokeChanges) {
        updateUndoActions();
        return;
    }
    std::vector<std::unique_ptr<core::PixelChange>> changes = m_renderLink.takeStrokeChanges();
    if (changes.empty()) {
        // 何も塗らなかった（モデルの外だけを塗ったなど）。履歴には入れず、確保したチャンネルを戻す
        for (const core::StrokeLayer& stroke_layer : layers) {
            if (core::Layer* layer = m_document->findLayer(stroke_layer.layer)) {
                for (const core::Channel channel : stroke_layer.allocatedChannels) {
                    layer->release(channel);
                }
            }
        }
        updateUndoActions();
        return;
    }
    // 描けなかったフレームがあると、前のストロークの分も一緒に届く。どれも 1 つずつ入れる
    for (std::unique_ptr<core::PixelChange>& change : changes) {
        m_history.push(
            std::make_unique<core::StrokeCommand>(std::exchange(layers, {}), std::move(change)));
    }
    core::log::debug("app",
                     "Undo history: {} steps, {:.1f} MiB",
                     m_history.undoCount(),
                     static_cast<double>(m_history.memoryBytes()) / kMebibyte);
    updateUndoActions();
    startThumbnailPolling(); // 塗ったレイヤーのサムネイル
}

void MainWindow::undo()
{
    if (!m_document || m_strokeInProgress) {
        return; // 塗っている最中は、塗り終わって履歴に入るまで待つ
    }
    if (m_history.undo(*m_document)) {
        notifyDocumentChanged(); // 次のフレームで、レイヤーのタイルを戻して合成し直す
    }
    updateUndoActions();
}

void MainWindow::redo()
{
    if (!m_document || m_strokeInProgress) {
        return;
    }
    if (m_history.redo(*m_document)) {
        notifyDocumentChanged();
    }
    updateUndoActions();
}

void MainWindow::updateUndoActions()
{
    if (m_undoAction == nullptr || m_redoAction == nullptr) {
        return;
    }
    const bool editable = m_document.has_value() && !m_strokeInProgress;
    const core::Command* next_undo = m_history.nextUndo();
    const core::Command* next_redo = m_history.nextRedo();
    m_undoAction->setText(next_undo != nullptr ? tr("&Undo %1").arg(commandName(next_undo->type()))
                                               : tr("&Undo"));
    m_redoAction->setText(next_redo != nullptr ? tr("&Redo %1").arg(commandName(next_redo->type()))
                                               : tr("&Redo"));
    m_undoAction->setEnabled(editable && next_undo != nullptr);
    m_redoAction->setEnabled(editable && next_redo != nullptr);

    if (m_addLayerAction != nullptr && m_deleteLayerAction != nullptr) {
        const bool has_set = editable
                             && currentTextureSetIndex() < m_document->textureSets().size();
        m_addLayerAction->setEnabled(has_set);
        // テクスチャセットの最後の 1 枚は消さない（DeleteLayerCommand）
        m_deleteLayerAction->setEnabled(
            has_set && m_document->textureSets().at(currentTextureSetIndex()).layers.size() > 1);
        // 塗る対象のレイヤーへの操作（#93）
        const core::TextureSet* texture_set = editable ? currentTextureSet() : nullptr;
        const core::Layer* layer = texture_set != nullptr ? activeLayer() : nullptr;
        const std::size_t count = layer != nullptr ? texture_set->layers.size() : 0;
        const std::size_t position = layer != nullptr ? texture_set->indexOf(layer->id()) : 0;
        m_renameLayerAction->setEnabled(layer != nullptr);
        m_lockLayerAction->setEnabled(layer != nullptr);
        m_lockLayerAction->setChecked(layer != nullptr && layer->isLocked());
        m_moveLayerUpAction->setEnabled(layer != nullptr && position + 1 < count);
        m_moveLayerDownAction->setEnabled(layer != nullptr && position > 0);
        m_duplicateLayerAction->setEnabled(layer != nullptr);
        m_mergeLayerDownAction->setEnabled(layer != nullptr
                                           && core::canMergeDown(*m_document, layer->id()));
    }
    refreshLayerPanel();
    updateModifiedMark(); // 履歴が動いたら、未保存の印も合わせる
}

bool MainWindow::executeCommand(std::unique_ptr<core::Command> command)
{
    if (!m_document || m_strokeInProgress) {
        updateUndoActions(); // パネルで変えた表示を、ドキュメントの値に戻す
        return false;        // 塗っている最中は、ストロークが履歴に入るまで待つ
    }
    const bool executed = m_history.execute(std::move(command), *m_document);
    if (executed) {
        notifyDocumentChanged();
    }
    updateUndoActions();
    return executed;
}

void MainWindow::notifyDocumentChanged()
{
    if (m_renderLink.documentChanged) {
        m_renderLink.documentChanged();
    }
    m_viewport->update();
    startThumbnailPolling(); // 取り消し・やり直しで変わったレイヤーのサムネイル
}

void MainWindow::addLayer()
{
    if (!m_document || currentTextureSetIndex() >= m_document->textureSets().size()) {
        return;
    }
    const std::size_t count = m_document->textureSets().at(currentTextureSetIndex()).layers.size();
    const QString name = tr("Layer %1").arg(static_cast<qulonglong>(count + 1));
    executeCommand(std::make_unique<core::AddLayerCommand>(currentTextureSetIndex(),
                                                           name.toStdString(),
                                                           layerReleaser()));
}

void MainWindow::deleteLayer()
{
    if (!m_document || currentTextureSetIndex() >= m_document->textureSets().size()) {
        return;
    }
    executeCommand(std::make_unique<core::DeleteLayerCommand>(
        m_document->textureSets().at(currentTextureSetIndex()).activeLayer, layerReleaser()));
}

void MainWindow::duplicateLayer()
{
    const core::Layer* layer = m_document ? activeLayer() : nullptr;
    if (layer == nullptr) {
        return;
    }
    const QString name = tr("%1 Copy").arg(QString::fromStdString(layer->name()));
    executeCommand(std::make_unique<core::DuplicateLayerCommand>(layer->id(),
                                                                 name.toStdString(),
                                                                 layerReleaser(),
                                                                 layerPixelWriter()));
}

void MainWindow::mergeLayerDown()
{
    const core::Layer* layer = m_document ? activeLayer() : nullptr;
    if (layer == nullptr) {
        return;
    }
    executeCommand(std::make_unique<core::MergeLayerDownCommand>(layer->id(),
                                                                 layerReleaser(),
                                                                 layerPixelWriter()));
}

core::LayerReleaser MainWindow::layerReleaser() const
{
    return m_renderLink.layerReleaser ? m_renderLink.layerReleaser() : core::LayerReleaser{};
}

core::LayerPixelWriter MainWindow::layerPixelWriter() const
{
    return m_renderLink.layerPixelWriter ? m_renderLink.layerPixelWriter()
                                         : core::LayerPixelWriter{};
}

QString MainWindow::commandName(core::CommandType type)
{
    switch (type) {
    case core::CommandType::Stroke:
        return tr("Stroke");
    case core::CommandType::AddLayer:
        return tr("New Layer");
    case core::CommandType::DeleteLayer:
        return tr("Delete Layer");
    case core::CommandType::LayerOpacity:
        return tr("Layer Opacity");
    case core::CommandType::LayerVisibility:
        return tr("Layer Visibility");
    case core::CommandType::LayerBlendMode:
        return tr("Blend Mode");
    case core::CommandType::RenameLayer:
        return tr("Rename Layer");
    case core::CommandType::LayerLock:
        return tr("Layer Lock");
    case core::CommandType::MoveLayer:
        return tr("Move Layer");
    case core::CommandType::DuplicateLayer:
        return tr("Duplicate Layer");
    case core::CommandType::MergeLayerDown:
        return tr("Merge Down");
    case core::CommandType::HeightStrength:
        return tr("Height Strength");
    }
    return {};
}

void MainWindow::openFile()
{
    // 開くファイルを選ぶ前に、今の作業を保存するか尋ねる（保存したら、保存できてから選び直す）
    if (confirmUnsavedChanges([this] { openFile(); }) != UnsavedChangesAnswer::Proceed) {
        return;
    }
    // OS の標準のダイアログを使う。ダイアログの履歴は Qt と Windows がレジストリに書く（N-01 の例外。ADR-029）。
    // アプリの設定（最後に開いたフォルダ）は settings.ini に持つ
    const QString folder = m_settings->value(kLastOpenFolderKey).toString();
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Open"),
        folder,
        tr("Supported files (*.3dppa *.gltf *.glb *.obj *.fbx);;3DPPA projects (*.3dppa);;"
           "3D models (*.gltf *.glb *.obj *.fbx);;glTF files (*.gltf *.glb);;"
           "OBJ files (*.obj);;FBX files (*.fbx);;All files (*)"));
    if (path.isEmpty()) {
        return; // 取り消した
    }
    m_settings->setValue(kLastOpenFolderKey, QFileInfo(path).absolutePath());
    m_settings->sync();
    openPath(path);
}

void MainWindow::requestOpen(const QString& path)
{
    if (isBusy()) {
        return;
    }
    // 今の作業を保存するか尋ねる（保存したら、保存できてから開き直す）
    if (confirmUnsavedChanges([this, path] { requestOpen(path); })
        != UnsavedChangesAnswer::Proceed) {
        return;
    }
    if (!QFileInfo(path).isFile()) {
        // 消された・動かされた。一覧から外す（F-47）
        const QString file_name = QFileInfo(path).fileName();
        core::log::warning("app",
                           "The file to open was not found: {}",
                           QDir::toNativeSeparators(path).toStdString());
        const bool was_recent = removeRecentFile(*m_settings, path);
        updateRecentFilesMenu();
        statusBar()->showMessage(tr("Failed to open %1").arg(file_name));
        const QString native = QDir::toNativeSeparators(path);
        QMessageBox::warning(this,
                             tr("Open"),
                             was_recent ? tr("\"%1\" was not found. It may have been moved or "
                                             "deleted, so it was removed from the recent files.")
                                              .arg(native)
                                        : tr("\"%1\" was not found.").arg(native));
        return;
    }
    openPath(path);
}

void MainWindow::openPath(const QString& path)
{
    // 拡張子で決める（中身で見分けると、壊れたプロジェクトをモデルとして読もうとしてしまう）
    if (path.endsWith(QString::fromUtf8(io::kProjectExtension), Qt::CaseInsensitive)) {
        openProject(path);
    } else {
        loadModel(path);
    }
}

bool MainWindow::isBusy() const noexcept
{
    return m_saver != nullptr || m_loader != nullptr || m_exporter != nullptr;
}

void MainWindow::rememberRecentFile(const QString& path)
{
    addRecentFile(*m_settings, path);
    updateRecentFilesMenu();
}

void MainWindow::updateRecentFilesMenu()
{
    if (removeMissingRecentFiles(*m_settings)) {
        core::log::info("app", "Removed missing files from the recent files");
    }
    const QStringList paths = recentFiles(*m_settings);
    m_recentFilesMenu->clear();
    const QFontMetrics metrics(m_recentFilesMenu->font());
    for (int i = 0; i < paths.size(); ++i) {
        const QString native = QDir::toNativeSeparators(paths.at(i));
        // 1〜9 と 10 の 0 をアクセスキーにする。パスの & はそのまま出す
        const int number = i + 1;
        const QString key = number < 10 ? QStringLiteral("&%1").arg(number) : QStringLiteral("1&0");
        const QString text = metrics.elidedText(native, Qt::ElideMiddle, kRecentFileTextWidth);
        QAction* action = m_recentFilesMenu->addAction(
            key + QLatin1Char(' ') + QString(text).replace(QLatin1Char('&'), QStringLiteral("&&")));
        action->setStatusTip(native);
        const QString& path = paths.at(i);
        connect(action, &QAction::triggered, this, [this, path] { requestOpen(path); });
    }
    if (!paths.isEmpty()) {
        m_recentFilesMenu->addSeparator();
        QAction* clear_action = m_recentFilesMenu->addAction(tr("&Clear Recent Files"));
        connect(clear_action, &QAction::triggered, this, [this] {
            clearRecentFiles(*m_settings);
            updateRecentFilesMenu();
        });
    }
    m_recentFilesMenu->setEnabled(!paths.isEmpty());
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (!isBusy() && !droppedOpenableFile(*event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event)
{
    const QString path = droppedOpenableFile(*event->mimeData());
    if (path.isEmpty() || isBusy()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    core::log::info("app", "Dropped {}", QDir::toNativeSeparators(path).toStdString());
    // ドロップの処理の中でダイアログを出すと、ドラッグ元（エクスプローラー）が待たされて固まる。
    // ドロップを終えてから開く（ADR-061）
    QTimer::singleShot(0, this, [this, path] { requestOpen(path); });
}

// パスとダイアログのタイトルはどちらも文字列だが、役割がはっきり違う
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::optional<core::Model> MainWindow::importModel(const QString& path, const QString& title)
{
    const QString file_name = QFileInfo(path).fileName();
    core::log::info("app", "Opening {}", QDir::toNativeSeparators(path).toStdString());
    statusBar()->showMessage(tr("Loading %1...").arg(file_name));

    // 読み込みは UI のスレッドで行う（M2 の大きさのモデルなら短い）。その間は待ちのカーソルにする
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    io::AssimpImporter importer;
    io::ImportResult result = importer.importModel(toPath(path));
    QGuiApplication::restoreOverrideCursor();
    if (!result.model) {
        core::log::warning("app",
                           "Failed to load {}: {}",
                           file_name.toStdString(),
                           result.error.detail);
        statusBar()->showMessage(tr("Failed to load %1").arg(file_name));
        QMessageBox::warning(this,
                             title,
                             tr("Failed to load \"%1\".\n\n%2")
                                 .arg(file_name, importErrorText(result.error.code)));
        return std::nullopt;
    }
    return std::move(result.model);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool MainWindow::showModel(const core::Model& model, const QString& path, const QString& title)
{
    stopAutosave(); // モデルを替えるとレイヤーのテクスチャを作り直すので、先に読み戻しをやめる
    const QString file_name = QFileInfo(path).fileName();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool uploaded = m_renderLink.uploadModel && m_renderLink.uploadModel(model);
    QGuiApplication::restoreOverrideCursor();
    if (!uploaded) {
        statusBar()->showMessage(tr("Failed to load %1").arg(file_name));
        QMessageBox::warning(this,
                             title,
                             tr("Failed to prepare \"%1\" for display. The GPU may not have "
                                "enough memory. See the log file for details.")
                                 .arg(file_name));
        return false;
    }

    m_viewport->setSceneBounds(core::computeBounds(model.mesh)); // 次に描くときにフレーミングする
    // ブラシカーソルの当たり判定（#79、#80）。10 万ポリゴンで Release なら数十 ms（ADR-041）
    m_viewport->setPickingBvh(core::MeshBvh(model.mesh));
    // 新しいドキュメントは、まだどのプロジェクトファイルにも保存していない
    m_modelPath = QFileInfo(path).absoluteFilePath();
    m_modelName = QFileInfo(path).completeBaseName();
    m_modelVertexCount = model.mesh.vertexCount();
    m_modelUvBounds = core::computeUvBounds(model.mesh);
    m_projectPath.clear();

    // 前のドキュメントは置き換える（未保存の変更は、開くファイルを選ぶ前に確かめた。ADR-059）。
    // モデルを替えた時点で描画からは外れている（MeshRenderer::setModel）
    m_viewport->setPaintEnabled(false);
    // 履歴は前のドキュメントのもの（Undo のタイルは、モデルを替えた時点で render が捨てている）
    m_history.clear();
    m_opacityDragLayer = core::LayerId{};
    m_heightDragSet.reset();
    m_layerPanel->clearThumbnails(); // 前のドキュメントのレイヤー（新しいドキュメントの ID も 1 から）
    m_strokeLayers.clear();
    m_strokeInProgress = false;
    m_document.reset();
    updateWindowTitle(); // 履歴を消したので、未保存の印も消える
    return true;
}

bool MainWindow::bindDocument()
{
    if (m_document && m_renderLink.bindDocument && !m_renderLink.bindDocument(&*m_document)) {
        // GPU のテクスチャを作れない。塗れないので、表示だけにする
        core::log::warning("app", "Cannot create the paint textures; the model cannot be painted");
        static_cast<void>(m_renderLink.bindDocument(nullptr));
        m_document.reset();
        return false;
    }
    return m_document.has_value();
}

void MainWindow::startNewDocument(const std::optional<core::NewDocumentPlan>& plan)
{
    // 開いたモデルで新しいドキュメントを作る（ダイアログは出さず、既定の解像度で。ADR-038）。
    // 塗れないモデルは表示だけにする
    if (plan) {
        m_document = core::Document::create(*plan, tr("Layer 1").toStdString());
        static_cast<void>(bindDocument());
    }
    m_viewport->setPaintEnabled(m_document.has_value());
    updateFileActions();
    updateUndoActions();
}

void MainWindow::loadModel(const QString& path)
{
    const QString title = tr("Open Model");
    std::optional<core::Model> loaded = importModel(path, title);
    if (!loaded || !showModel(*loaded, path, title)) {
        return; // 前のモデルを残す
    }
    core::Model& model = *loaded;
    const QString file_name = QFileInfo(path).fileName();
    rememberRecentFile(path);
    const core::UvReport uv_report = core::checkUvs(model.mesh);
    std::optional<core::NewDocumentPlan> plan = core::planNewDocument(model,
                                                                      uv_report,
                                                                      fittedTextureResolution());
    if (plan) {
        plan->importedLayerName = tr("Imported").toStdString();
    }
    startNewDocument(plan);
    const QString triangles = QLocale().toString(
        static_cast<qulonglong>(model.mesh.triangleCount()));
    const QString materials = QLocale().toString(static_cast<qulonglong>(model.materials.size()));
    QString message;
    if (m_document) {
        const core::TextureResolution resolution = m_document->resolution();
        const std::uint32_t size = core::textureSize(resolution);
        // MVP で描くベースカラー（RGBA8）の 1 枚の大きさ。ログで見積もりの目安にする
        const auto base_color_bytes = core::textureBytes(resolution, kRgba8Bytes, false);
        const double base_color_mib = static_cast<double>(base_color_bytes) / kMebibyte;
        core::log::info("app",
                        "New document: {} texture sets, {} x {} ({}), base color {:.1f} MiB per "
                        "texture set",
                        m_document->textureSets().size(),
                        size,
                        size,
                        core::toString(resolution),
                        base_color_mib);
        message = tr("Loaded %1 (%2 triangles, %3 materials, %4 x %4 textures)")
                      .arg(file_name, triangles, materials)
                      .arg(size);
    } else {
        core::log::info("app", "No document: the model cannot be painted");
        message = tr("Loaded %1 (%2 triangles, %3 materials)").arg(file_name, triangles, materials);
    }
    statusBar()->showMessage(message);
    if (!m_document || !plan) {
        reportUvProblems(file_name, uv_report); // 塗れないので、テクスチャも読まない
        return;
    }
    // ダイアログを出すのは、テクスチャの読み込みが終わってから（進み具合のダイアログと重ねない）
    importModelTextures(std::move(model), *plan, [this, file_name, uv_report] {
        reportUvProblems(file_name, uv_report);
    });
}

void MainWindow::importModelTextures(core::Model model,
                                     const core::NewDocumentPlan& plan,
                                     std::function<void()> finished)
{
    if (!m_document) {
        finished();
        return;
    }
    const QString file_name = QFileInfo(m_modelPath).fileName();
    const auto textures = std::make_shared<const ModelTextureImport>(*m_document, std::move(model));
    std::vector<LayerImageRef> images = textures->targets();
    if (images.empty()) {
        reportSkippedTextures(file_name, textures->skippedTextures({}));
        finished();
        return;
    }
    core::log::info("app", "Importing {} model textures", images.size());
    const std::size_t count = images.size();
    m_loader = new ProjectLoader(
        [textures](core::LayerId layer, core::Channel channel, core::TextureImage& image) {
            return textures->read(layer, channel, image);
        },
        m_renderLink.uploadLayer,
        std::move(images),
        ProjectLoader::OnReadError::Skip,
        this);
    startLoader(tr("Open Model"),
                count,
                tr("Loading textures..."),
                [this,
                 textures,
                 file_name,
                 used_plan = core::NewDocumentPlan(plan),
                 finished = std::move(finished)](ProjectLoader::Outcome outcome) {
                    // 見出しは正しいが、画素に戻せなかった画像も知らせる
                    const std::vector<core::SkippedTexture> skipped = textures->skippedTextures(
                        m_loader->skippedImages());
                    finishTextureImport(outcome, used_plan);
                    if (outcome == ProjectLoader::Outcome::Loaded) {
                        reportSkippedTextures(file_name, skipped);
                    }
                    finished();
                });
}

void MainWindow::finishTextureImport(ProjectLoader::Outcome outcome,
                                     const core::NewDocumentPlan& plan)
{
    const std::vector<LayerImageRef> skipped = m_loader->skippedImages();
    m_loader->deleteLater();
    m_loader = nullptr;
    if (outcome == ProjectLoader::Outcome::Loaded && m_document) {
        for (const LayerImageRef& target : skipped) {
            if (core::Layer* layer = m_document->findLayer(target.layer)) {
                layer->release(target.channel); // 読めなかったチャンネルは、テクスチャが無い
            }
        }
        m_viewport->setPaintEnabled(true);
        updateFileActions();
        updateUndoActions();
        notifyDocumentChanged(); // 合成とサムネイルを作り直す
        return;
    }

    // 送りかけたレイヤーを捨て、テクスチャの無い新しいドキュメントにする
    static_cast<void>(m_renderLink.bindDocument(nullptr));
    m_layerPanel->clearThumbnails();
    m_document.reset();
    core::NewDocumentPlan plain = plan;
    for (core::TextureSetPlan& set : plain.textureSets) {
        set.importedChannels.clear();
    }
    startNewDocument(plain);
    if (outcome == ProjectLoader::Outcome::Cancelled) {
        statusBar()->showMessage(tr("The model was opened without its textures."));
        return;
    }
    QMessageBox::warning(this,
                         tr("Open Model"),
                         tr("The model was opened without its textures: they could not be sent to "
                            "the GPU. The GPU may not have enough memory. See the log file for "
                            "details."));
}

void MainWindow::reportSkippedTextures(const QString& file_name,
                                       const std::vector<core::SkippedTexture>& skipped)
{
    if (skipped.empty()) {
        return;
    }
    // 多くてもダイアログが画面からはみ出さないようにする（残りはログにある）
    constexpr std::size_t kMaxNames = 10;
    QStringList lines;
    for (const core::SkippedTexture& texture : skipped | std::views::take(kMaxNames)) {
        lines.append(QStringLiteral("%1: %2").arg(QString::fromStdString(texture.name),
                                                  skippedTextureText(texture.reason)));
    }
    if (skipped.size() > kMaxNames) {
        lines.append(tr("... and %1 more").arg(skipped.size() - kMaxNames));
    }
    QMessageBox::warning(this,
                         tr("Open Model"),
                         tr("\"%1\" was loaded, but some of its textures could not be "
                            "loaded.\n\n%2")
                             .arg(file_name, lines.join(QLatin1Char('\n'))));
}

void MainWindow::startLoader(const QString& title,
                             std::size_t image_count,
                             const QString& label,
                             std::function<void(ProjectLoader::Outcome)> finished)
{
    m_viewport->setPaintEnabled(false);
    updateFileActions();
    updateUndoActions();
    // 読み込みの間は塗る・設定を変えると中身がそろわないので、操作を止める（取り消せる）
    const auto count = static_cast<int>(image_count);
    auto* progress = new QProgressDialog(label,
                                         tr("Cancel"),
                                         0,
                                         count > 1 ? count : 0, // 1 枚以下なら割合を出せない
                                         this);
    progress->setWindowTitle(title);
    progress->setWindowModality(Qt::WindowModal);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    connect(progress, &QProgressDialog::canceled, m_loader, &ProjectLoader::cancel);
    if (count > 1) {
        connect(m_loader, &ProjectLoader::progressed, progress, [progress](std::size_t loaded) {
            progress->setValue(static_cast<int>(loaded));
        });
    }
    connect(m_loader,
            &ProjectLoader::finished,
            this,
            [progress, finished = std::move(finished)](ProjectLoader::Outcome outcome) {
                progress->hide();
                progress->deleteLater();
                finished(outcome);
            });
    progress->show();
    m_loader->start();
}

QString MainWindow::locateProjectModel(const QString& project_path,
                                       const io::SavedModelReference& model)
{
    if (const std::optional<std::filesystem::path> found = io::locateModel(toPath(project_path),
                                                                           model)) {
        return QString::fromStdWString(found->wstring());
    }
    // 見つからない。保存したときの名前を出して、場所を尋ねる（F-12）
    const std::filesystem::path& saved = !model.absolutePath.empty() ? model.absolutePath
                                                                     : model.relativePath;
    const QString saved_name = QString::fromStdWString(saved.filename().wstring());
    core::log::warning("app",
                       "The model of the project was not found: {}",
                       QString::fromStdWString(saved.wstring()).toStdString());
    const QString question = saved_name.isEmpty()
                                 ? tr("The project does not say which model it uses.")
                                 : tr("The model \"%1\" used by this project was not found. It "
                                      "may have been moved or renamed.")
                                       .arg(saved_name);
    if (QMessageBox::question(this,
                              tr("Open Project"),
                              question + QStringLiteral("\n\n") + tr("Do you want to locate it?"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::Yes)
        != QMessageBox::Yes) {
        return {};
    }
    return QFileDialog::getOpenFileName(this,
                                        tr("Locate Model"),
                                        QFileInfo(project_path).absolutePath(),
                                        tr("3D models (*.gltf *.glb *.obj *.fbx);;All files (*)"));
}

void MainWindow::openProject(const QString& path)
{
    if (isBusy()) {
        return;
    }
    const QString title = tr("Open Project");
    const QString file_name = QFileInfo(path).fileName();
    core::log::info("app", "Opening the project {}", QDir::toNativeSeparators(path).toStdString());

    // project.json と、レイヤーの画像がそろっているかを先に確かめる（今の作業はまだ捨てない）
    auto reader = std::make_unique<io::ProjectReader>();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const io::ProjectReadError error = reader->open(toPath(path));
    QGuiApplication::restoreOverrideCursor();
    std::optional<io::ProjectContents> contents = error.ok() ? reader->takeContents()
                                                             : std::nullopt;
    if (!contents) {
        core::log::warning("app",
                           "Failed to open the project {}: {}",
                           file_name.toStdString(),
                           error.detail);
        statusBar()->showMessage(tr("Failed to open %1").arg(file_name));
        QMessageBox::warning(this,
                             title,
                             tr("Failed to open \"%1\".\n\n%2")
                                 .arg(file_name, projectReadErrorText(error.code)));
        return;
    }

    const QString model_path = locateProjectModel(path, contents->model);
    if (model_path.isEmpty()) {
        statusBar()->showMessage(tr("Opening %1 was canceled").arg(file_name));
        return;
    }
    const std::optional<core::Model> model = importModel(model_path, title);
    if (!model) {
        return;
    }

    // このモデルで開けるか：塗れる・プロジェクトのマテリアルがある・解像度を GPU が作れる
    const core::UvReport uv_report = core::checkUvs(model->mesh);
    std::optional<core::NewDocumentPlan> plan = core::planNewDocument(*model,
                                                                      uv_report,
                                                                      fittedTextureResolution());
    std::set<std::uint32_t> materials;
    if (plan) {
        for (core::TextureSetPlan& set : plan->textureSets) {
            materials.insert(set.materialIndex);
            // レイヤーはプロジェクトのものを使う。開けなかったときも、モデルのテクスチャは読まない（ADR-076）
            set.importedChannels.clear();
        }
    }
    const core::Document& document = contents->document;
    const bool materials_match = std::ranges::all_of(document.textureSets(), [&](const auto& set) {
        return materials.contains(set.materialIndex);
    });
    const std::uint32_t size = core::textureSize(document.resolution());
    const bool fits = m_renderLink.maxTextureSize == 0 || size <= m_renderLink.maxTextureSize;
    if (!plan || !materials_match || !fits) {
        core::log::warning("app",
                           "The project cannot be opened with this model (paintable {}, materials "
                           "match {}, texture size {} fits {})",
                           plan.has_value(),
                           materials_match,
                           size,
                           fits);
        statusBar()->showMessage(tr("Failed to open %1").arg(file_name));
        QMessageBox::warning(
            this,
            title,
            tr("Failed to open \"%1\".\n\n%2")
                .arg(file_name,
                     !fits ? tr("The textures of this project (%1 x %1) are larger than this GPU "
                                "can create.")
                                 .arg(size)
                           : tr("The model \"%1\" does not match the project: it cannot be "
                                "painted or its materials are different.")
                                 .arg(QFileInfo(model_path).fileName())));
        return;
    }
    if (modelDiffers(contents->model, model->mesh.vertexCount(), core::computeUvBounds(model->mesh))
        && QMessageBox::warning(this,
                                title,
                                tr("The model \"%1\" is different from the one the project was "
                                   "saved with (the number of vertices or the UVs changed). The "
                                   "paint may not line up with the model.\n\nDo you want to open "
                                   "the project anyway?")
                                    .arg(QFileInfo(model_path).fileName()),
                                QMessageBox::Yes | QMessageBox::No,
                                QMessageBox::No)
               != QMessageBox::Yes) {
        statusBar()->showMessage(tr("Opening %1 was canceled").arg(file_name));
        return;
    }
    if (!showModel(*model, model_path, title)) {
        return; // 前のモデルとドキュメントを残す
    }

    // ここからは前の作業を捨てている。開けなければ、モデルだけを開いた状態にする
    m_openFallback = std::move(plan);
    m_document = std::move(contents->document);
    if (!bindDocument()) {
        startNewDocument(m_openFallback);
        m_openFallback.reset();
        QMessageBox::warning(this,
                             title,
                             tr("Failed to open \"%1\": the paint layers could not be created. "
                                "The GPU may not have enough memory.")
                                 .arg(file_name));
        return;
    }
    std::vector<LayerImageRef> images = allocatedImages(*m_document);
    core::log::info("app", "Loading {} layer images", images.size());
    const std::size_t count = images.size();
    m_openingPath = path;
    m_loader = new ProjectLoader(std::move(reader),
                                 m_renderLink.uploadLayer,
                                 std::move(images),
                                 this);
    startLoader(title, count, tr("Opening project..."), [this](ProjectLoader::Outcome outcome) {
        finishOpen(outcome);
    });
}

void MainWindow::finishOpen(ProjectLoader::Outcome outcome)
{
    const io::ProjectReadErrorCode error = m_loader->readError().code;
    m_loader->deleteLater();
    m_loader = nullptr;
    const QString path = std::exchange(m_openingPath, QString());
    const std::optional<core::NewDocumentPlan> fallback = std::exchange(m_openFallback,
                                                                        std::nullopt);
    const QString file_name = QFileInfo(path).fileName();

    std::optional<RecoverableWork> recovering = std::exchange(m_recoveringWork, std::nullopt);
    if (outcome == ProjectLoader::Outcome::Loaded) {
        // 履歴は保存していないので空から始める（ADR-057）。そのまま上書き保存できる
        if (recovering) {
            // 自動保存から復元した（ADR-060）。保存先は元のプロジェクト（無ければ名前を付けて保存）。
            // まだ保存していないので未保存にし、このセッションの自動保存に書けたら元のファイルを消す
            m_projectPath = recovering->originalProjectPath;
            m_history.markUnsaved();
            m_recoveredWork = std::move(recovering);
            QTimer::singleShot(0, this, &MainWindow::maybeAutosave);
        } else {
            m_projectPath = path;
            m_settings->setValue(kLastProjectFolderKey, QFileInfo(path).absolutePath());
            m_settings->sync();
            rememberRecentFile(path);
        }
        updateWindowTitle();
        m_viewport->setPaintEnabled(true);
        updateFileActions();
        updateUndoActions();
        notifyDocumentChanged(); // 合成とサムネイルを作り直す
        statusBar()->showMessage(m_recoveredWork ? tr("Recovered the work")
                                                 : tr("Opened %1").arg(file_name));
        if (const QString skipped = std::exchange(m_startupFileNotOpened, QString());
            m_recoveredWork && !skipped.isEmpty()) {
            // ステータスバーは直後の自動保存で消えるので、ダイアログで知らせる（ADR-062）。
            // 答えを待たない（待つと、読み込みの後片付け（deleteLater）が終わらず、復元したファイルを開いたままになる）
            auto* box = new QMessageBox(QMessageBox::Information,
                                        tr("Recover Work"),
                                        tr("The work was recovered, so \"%1\" was not opened. "
                                           "Open it after saving the recovered work.")
                                            .arg(QDir::toNativeSeparators(skipped)),
                                        QMessageBox::Ok,
                                        this);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open();
        }
        return;
    }

    // 送りかけたレイヤーを捨て、モデルだけを開いたときと同じ新しいドキュメントにする
    static_cast<void>(m_renderLink.bindDocument(nullptr));
    m_layerPanel->clearThumbnails();
    m_document.reset();
    startNewDocument(fallback);
    if (outcome == ProjectLoader::Outcome::Cancelled) {
        statusBar()->showMessage(
            tr("Opening %1 was canceled. The model was opened without the project's layers.")
                .arg(file_name));
        return;
    }
    const QString reason = outcome == ProjectLoader::Outcome::ReadFailed
                               ? projectReadErrorText(error)
                               : tr("The paint layers could not be sent to the GPU. The GPU may "
                                    "not have enough memory. See the log file for details.");
    statusBar()->showMessage(tr("Failed to open %1").arg(file_name));
    QMessageBox::warning(this,
                         tr("Open Project"),
                         tr("Failed to open \"%1\". The model was opened without the project's "
                            "layers.\n\n%2")
                             .arg(file_name, reason));
}

void MainWindow::exportTextures()
{
    if (!m_document || m_exporter != nullptr || m_saver != nullptr) {
        return;
    }
    QStringList material_names;
    for (const core::TextureSet& texture_set : m_document->textureSets()) {
        material_names << QString::fromStdString(texture_set.name);
    }
    m_viewport->flushStroke(); // ドラッグの途中でショートカットを押したときも、そこまでを書き出す
    const QString chosen = chooseExportPath();
    if (chosen.isEmpty()) {
        return; // 取り消した
    }
    const QStringList paths = exportFilePaths(chosen, material_names);
    if (!confirmOverwrite(paths)) {
        return;
    }
    m_settings->setValue(kLastExportFolderKey, QFileInfo(chosen).absolutePath());
    m_settings->sync();

    stopAutosave(); // 書き出しの間は自動保存しない（読み戻しを重ねない）
    m_exporter = new TextureExporter(m_renderLink.textureReader, paths, this);
    updateFileActions();
    // 書き出しの間に塗る・別のモデルを開くと中身がそろわないので、終わるまで操作を止める（取り消せる）
    const auto count = static_cast<int>(paths.size());
    auto* progress = new QProgressDialog(tr("Exporting textures..."),
                                         tr("Cancel"),
                                         0,
                                         count > 1 ? count : 0, // 1 枚なら割合を出せない
                                         this);
    progress->setWindowTitle(tr("Export Textures"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    connect(progress, &QProgressDialog::canceled, m_exporter, &TextureExporter::cancel);
    if (count > 1) {
        connect(m_exporter, &TextureExporter::progressed, progress, [progress](qsizetype saved) {
            progress->setValue(static_cast<int>(saved));
        });
    }
    connect(m_exporter, &TextureExporter::finished, this, [this, progress](auto outcome) {
        progress->hide();
        progress->deleteLater();
        finishExport(outcome);
    });
    progress->show();
    m_viewport->update(); // 合成し直す印が残っていれば、ここで合成する
    m_exporter->start();
}

QString MainWindow::chooseExportPath()
{
    // OS の標準のダイアログを使う（履歴の扱いは「開く」と同じ。ADR-029）。
    // 書くファイルの名前はマテリアルの数で変わるので、上書きの確認は confirmOverwrite で行う
    const QString folder
        = m_settings->value(kLastExportFolderKey, m_settings->value(kLastOpenFolderKey)).toString();
    return QFileDialog::getSaveFileName(this,
                                        tr("Export Textures"),
                                        QDir(folder).filePath(m_modelName + ".png"),
                                        tr("PNG images (*.png)"),
                                        nullptr,
                                        QFileDialog::DontConfirmOverwrite);
}

bool MainWindow::confirmOverwrite(const QStringList& paths)
{
    QStringList existing;
    for (const QString& path : paths) {
        if (QFileInfo::exists(path)) {
            existing << QFileInfo(path).fileName();
        }
    }
    if (existing.isEmpty()) {
        return true;
    }
    // 多いときは先頭だけを見せる
    constexpr qsizetype kMaxShown = 10;
    QString names = existing.first(std::min(existing.size(), kMaxShown)).join(u'\n');
    if (existing.size() > kMaxShown) {
        names += tr("\n...and %1 more").arg(existing.size() - kMaxShown);
    }
    return QMessageBox::warning(this,
                                tr("Export Textures"),
                                tr("These files already exist. Do you want to replace them?\n\n%1")
                                    .arg(names),
                                QMessageBox::Yes | QMessageBox::No,
                                QMessageBox::No)
           == QMessageBox::Yes;
}

void MainWindow::finishExport(TextureExporter::Outcome outcome)
{
    const qsizetype saved = m_exporter->savedCount();
    const QString file_name = QFileInfo(m_exporter->currentPath()).fileName();
    const io::ExportErrorCode error = m_exporter->writeError().code;
    m_exporter->deleteLater();
    m_exporter = nullptr;
    updateFileActions();

    switch (outcome) {
    case TextureExporter::Outcome::Saved:
        statusBar()->showMessage(tr("Exported %1 texture(s)").arg(saved));
        return;
    case TextureExporter::Outcome::Cancelled:
        statusBar()->showMessage(tr("Export canceled (%1 texture(s) saved)").arg(saved));
        return;
    case TextureExporter::Outcome::ReadFailed:
    case TextureExporter::Outcome::WriteFailed:
        break;
    }
    const QString reason = outcome == TextureExporter::Outcome::WriteFailed
                               ? exportErrorText(error)
                               : tr("The texture could not be read from the GPU. There may not be "
                                    "enough memory. See the log file for details.");
    statusBar()->showMessage(tr("Failed to export %1").arg(file_name));
    QMessageBox::warning(this,
                         tr("Export Textures"),
                         tr("Failed to export \"%1\".\n\n%2").arg(file_name, reason));
}

void MainWindow::saveProject()
{
    if (m_projectPath.isEmpty()) {
        saveProjectAs();
    } else {
        startSave(m_projectPath);
    }
}

void MainWindow::saveProjectAs()
{
    if (!m_document || m_exporter != nullptr || m_saver != nullptr) {
        return;
    }
    m_viewport->flushStroke(); // ドラッグの途中でショートカットを押したときも、そこまでを保存する
    const QString extension = QString::fromUtf8(io::kProjectExtension);
    QString suggested = m_projectPath;
    if (suggested.isEmpty()) {
        const QString folder = m_settings
                                   ->value(kLastProjectFolderKey,
                                           m_settings->value(kLastOpenFolderKey))
                                   .toString();
        suggested = QDir(folder).filePath(m_modelName + extension);
    }
    // OS の標準のダイアログを使う（ADR-029）。今あるファイルを選べば、ダイアログが上書きを確かめる
    QString path = QFileDialog::getSaveFileName(this,
                                                tr("Save Project As"),
                                                suggested,
                                                tr("3DPPA projects (*%1)").arg(extension));
    if (path.isEmpty()) {
        return; // 取り消した
    }
    if (!path.endsWith(extension, Qt::CaseInsensitive)) {
        path += extension;
        // 拡張子を足した名前はダイアログが確かめていない
        if (QFileInfo::exists(path)
            && QMessageBox::warning(this,
                                    tr("Save Project As"),
                                    tr("\"%1\" already exists. Do you want to replace it?")
                                        .arg(QFileInfo(path).fileName()),
                                    QMessageBox::Yes | QMessageBox::No,
                                    QMessageBox::No)
                   != QMessageBox::Yes) {
            return;
        }
    }
    startSave(path);
}

void MainWindow::startSave(const QString& path)
{
    if (!m_document || m_exporter != nullptr || m_saver != nullptr) {
        return;
    }
    m_viewport->flushStroke();
    std::string json;
    std::vector<LayerImageRef> images;
    try {
        json = io::makeProjectJson(
            io::ProjectDescription{.document = &*m_document,
                                   .model = io::ModelReference{.path = toPath(m_modelPath),
                                                               .vertexCount = m_modelVertexCount,
                                                               .uvBounds = m_modelUvBounds},
                                   .projectPath = toPath(path),
                                   .appVersion = core::versionString()});
        images = allocatedImages(*m_document);
    } catch (const std::exception& e) {
        core::log::error("app", "Cannot prepare the project: {}", e.what());
        QMessageBox::warning(this,
                             tr("Save Project"),
                             tr("The project could not be saved. There may not be enough "
                                "memory."));
        return;
    }
    core::log::info("app",
                    "Saving the project {} ({} layer images)",
                    QDir::toNativeSeparators(path).toStdString(),
                    images.size());

    const auto count = static_cast<int>(images.size());
    stopAutosave(); // レイヤーの読み戻しは一度に 1 つだけ
    m_saver = new ProjectSaver(m_renderLink.layerReader,
                               path,
                               std::move(json),
                               std::move(images),
                               this);
    updateFileActions();
    // 保存の間に塗る・設定を変えると中身がそろわないので、終わるまで操作を止める（取り消せる。ADR-057）
    auto* progress = new QProgressDialog(tr("Saving project..."),
                                         tr("Cancel"),
                                         0,
                                         count > 1 ? count : 0, // 1 枚以下なら割合を出せない
                                         this);
    progress->setWindowTitle(tr("Save Project"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    connect(progress, &QProgressDialog::canceled, m_saver, &ProjectSaver::cancel);
    if (count > 1) {
        connect(m_saver, &ProjectSaver::progressed, progress, [progress](std::size_t saved) {
            progress->setValue(static_cast<int>(saved));
        });
    }
    connect(m_saver, &ProjectSaver::finished, this, [this, progress](auto outcome) {
        progress->hide();
        progress->deleteLater();
        finishSave(outcome);
    });
    progress->show();
    m_viewport->update(); // 塗り終わったストロークの写しと合成が残っていれば、ここで行う
    m_saver->start();
}

void MainWindow::finishSave(ProjectSaver::Outcome outcome)
{
    // 未保存の変更の確認から始めた保存なら、保存できたときだけ続ける（失敗・取り消しならやめる）
    std::function<void()> after_save = std::exchange(m_afterSave, {});
    const QString path = m_saver->path();
    const io::ProjectErrorCode error = m_saver->writeError().code;
    m_saver->deleteLater();
    m_saver = nullptr;
    updateFileActions();
    const QString file_name = QFileInfo(path).fileName();

    switch (outcome) {
    case ProjectSaver::Outcome::Saved:
        m_projectPath = path;
        m_settings->setValue(kLastProjectFolderKey, QFileInfo(path).absolutePath());
        m_settings->sync();
        rememberRecentFile(path);
        // 保存の間は進み具合のダイアログで操作を止めているので、今の状態が保存した状態
        m_history.markClean();
        // 保存したので、自動保存はいらない（復元した作業も、保存したもので置き換わった）
        m_autosave->discard();
        m_autosavedRevision = m_history.revision();
        if (const std::optional<RecoverableWork> work = std::exchange(m_recoveredWork,
                                                                      std::nullopt)) {
            AutosaveStore::remove(*work);
        }
        updateWindowTitle();
        statusBar()->showMessage(tr("Saved %1").arg(file_name));
        if (after_save) {
            QTimer::singleShot(0, this, std::move(after_save)); // 保存の後片付けを終えてから続ける
        }
        return;
    case ProjectSaver::Outcome::Cancelled:
        statusBar()->showMessage(tr("Save canceled"));
        return;
    case ProjectSaver::Outcome::ReadFailed:
    case ProjectSaver::Outcome::WriteFailed:
        break;
    }
    const QString reason = outcome == ProjectSaver::Outcome::WriteFailed
                               ? projectErrorText(error)
                               : tr("The paint layers could not be read from the GPU. There may "
                                    "not be enough memory. See the log file for details.");
    statusBar()->showMessage(tr("Failed to save %1").arg(file_name));
    QMessageBox::warning(this,
                         tr("Save Project"),
                         tr("Failed to save \"%1\". If the file already existed, it was not "
                            "changed.\n\n%2")
                             .arg(file_name, reason));
}

void MainWindow::updateFileActions()
{
    const bool idle = m_document.has_value() && m_exporter == nullptr && m_saver == nullptr
                      && m_loader == nullptr;
    m_exportAction->setEnabled(idle);
    m_saveAction->setEnabled(idle);
    m_saveAsAction->setEnabled(idle);
}

void MainWindow::updateWindowTitle()
{
    // [*] は Qt が未保存の印（*）に置き換える（setWindowModified）
    const QString& file = m_projectPath.isEmpty() ? m_modelPath : m_projectPath;
    if (file.isEmpty()) {
        setWindowTitle(QApplication::applicationName() + QStringLiteral("[*]"));
    } else {
        setWindowTitle(
            tr("%1[*] - %2").arg(QFileInfo(file).fileName(), QApplication::applicationName()));
    }
    updateModifiedMark();
}

void MainWindow::setupAutosave()
{
    const int minutes = autosaveIntervalMinutes();
    if (minutes == 0) {
        core::log::info("app", "Autosave is off ({}=0)", kAutosaveIntervalKey);
        return;
    }
    if (!m_autosave->begin()) {
        return; // 書けないフォルダ（理由はログ）。自動保存はしない
    }
    core::log::info("app", "Autosave every {} minutes", minutes);
    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setInterval(minutes * kMinuteMs);
    connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::maybeAutosave);
    m_autosaveTimer->start();
    m_autosaveRetryTimer = new QTimer(this);
    m_autosaveRetryTimer->setSingleShot(true);
    m_autosaveRetryTimer->setInterval(kAutosaveRetryMs);
    connect(m_autosaveRetryTimer, &QTimer::timeout, this, &MainWindow::maybeAutosave);
}

int MainWindow::autosaveIntervalMinutes() const
{
    const QVariant value = m_settings->value(kAutosaveIntervalKey);
    if (!value.isValid()) {
        return kDefaultAutosaveMinutes;
    }
    bool parsed = false;
    const int minutes = value.toString().trimmed().toInt(&parsed);
    if (parsed && minutes >= 0 && minutes <= kMaxAutosaveMinutes) {
        return minutes;
    }
    core::log::warning("app",
                       "Ignoring {}={} in settings.ini (use 0 to {}); using {}",
                       kAutosaveIntervalKey,
                       value.toString().toStdString(),
                       kMaxAutosaveMinutes,
                       kDefaultAutosaveMinutes);
    return kDefaultAutosaveMinutes;
}

void MainWindow::maybeAutosave()
{
    if (!m_autosave->isActive() || !m_document) {
        return;
    }
    if (m_history.isClean()) {
        // 保存した状態と同じ（取り消して戻ったときも）。古い自動保存は復元しないよう消す
        m_autosave->discard();
        m_autosavedRevision = m_history.revision();
        return;
    }
    if (m_history.revision() == m_autosavedRevision) {
        return; // 前の自動保存から変わっていない
    }
    if (m_saver != nullptr || m_exporter != nullptr || m_loader != nullptr || m_autosaver
        || m_strokeInProgress) {
        m_autosaveRetryTimer->start(); // 終わってからやり直す
        return;
    }
    const QString file = m_autosave->projectFile();
    std::string json;
    std::vector<LayerImageRef> images;
    try {
        json = io::makeProjectJson(
            io::ProjectDescription{.document = &*m_document,
                                   .model = io::ModelReference{.path = toPath(m_modelPath),
                                                               .vertexCount = m_modelVertexCount,
                                                               .uvBounds = m_modelUvBounds},
                                   .projectPath = toPath(file),
                                   .appVersion = core::versionString()});
        images = allocatedImages(*m_document);
    } catch (const std::exception& e) {
        core::log::warning("app", "Cannot prepare the autosave: {}", e.what());
        return;
    }
    // 進み具合のダイアログは出さず、操作も止めない。読む間に塗ったレイヤーは、読んだ時点のものになる
    m_autosavingRevision = m_history.revision();
    m_autosaver = std::make_unique<ProjectSaver>(m_renderLink.layerReader,
                                                 file,
                                                 std::move(json),
                                                 std::move(images));
    ProjectSaver* saver = m_autosaver.get();
    // 受け取ってから壊せるよう、後で呼ぶ。やめた（stopAutosave）後に届いたものは捨てる
    connect(
        saver,
        &ProjectSaver::finished,
        this,
        [this, saver](ProjectSaver::Outcome outcome) {
            if (m_autosaver.get() == saver) {
                finishAutosave(outcome);
            }
        },
        Qt::QueuedConnection);
    m_autosaver->start();
}

void MainWindow::finishAutosave(ProjectSaver::Outcome outcome)
{
    const std::unique_ptr<ProjectSaver> saver = std::move(m_autosaver);
    switch (outcome) {
    case ProjectSaver::Outcome::Saved:
        m_autosavedRevision = m_autosavingRevision;
        m_autosave->recordProject(m_projectPath);
        if (const std::optional<RecoverableWork> work = std::exchange(m_recoveredWork,
                                                                      std::nullopt)) {
            AutosaveStore::remove(*work); // 復元した作業は、このセッションの自動保存に移った
        }
        statusBar()->showMessage(tr("Autosaved"), kAutosaveMessageMs);
        return;
    case ProjectSaver::Outcome::Cancelled:
        return;
    case ProjectSaver::Outcome::ReadFailed:
    case ProjectSaver::Outcome::WriteFailed:
        // 読む間にレイヤーを消したときなど。次の間隔でやり直す
        core::log::warning("app", "Autosave failed; trying again at the next interval");
        return;
    }
}

void MainWindow::stopAutosave()
{
    if (!m_autosaver) {
        return;
    }
    if (m_renderLink.layerReader.cancel) {
        m_renderLink.layerReader.cancel();
    }
    m_autosaver->cancel();
    m_autosaver
        .reset(); // PNG にしている途中の画像があれば、書き終わるまで待ってから一時ファイルを消す
    core::log::debug("app", "Stopped the autosave in progress");
}

void MainWindow::startUp()
{
    if (offerRecovery()) {
        // 復元した作業を、すぐに別のファイルで置き換えない。開かなかったことは復元できたら知らせる
        if (!m_startupFiles.isEmpty()) {
            m_startupFileNotOpened = m_startupFiles.front();
            core::log::info("app",
                            "Not opening {}: recovering the autosaved work",
                            QDir::toNativeSeparators(m_startupFileNotOpened).toStdString());
            m_startupFiles.clear();
        }
        return;
    }
    openStartupFile();
}

void MainWindow::openStartupFile()
{
    const QStringList files = std::exchange(m_startupFiles, {});
    if (files.isEmpty()) {
        return;
    }
    if (files.size() > 1) {
        // 一度に開けるのは 1 つ（exe のアイコンに複数ドロップしたとき。ADR-062）
        core::log::warning("app",
                           "Opening only the first of {} files given at startup",
                           files.size());
    }
    const QString& path = files.front();
    core::log::info("app",
                    "Opening {} given at startup",
                    QDir::toNativeSeparators(path).toStdString());
    if (!isOpenableFile(path)) {
        core::log::warning("app",
                           "Cannot open {}: not a supported file",
                           QDir::toNativeSeparators(path).toStdString());
        statusBar()->showMessage(tr("Failed to open %1").arg(QFileInfo(path).fileName()));
        QMessageBox::warning(this,
                             tr("Open"),
                             tr("\"%1\" cannot be opened. Open a 3DPPA project (.3dppa) or a 3D "
                                "model (.gltf, .glb, .obj, .fbx).")
                                 .arg(QDir::toNativeSeparators(path)));
        return;
    }
    requestOpen(path);
}

bool MainWindow::offerRecovery()
{
    const QLocale locale;
    for (const RecoverableWork& work : m_autosave->findRecoverable()) {
        QString text = tr("%1 did not close properly last time. Work saved automatically at %2 "
                          "can be recovered.")
                           .arg(QApplication::applicationName(),
                                locale.toString(work.savedAt, QLocale::ShortFormat));
        if (!work.originalProjectPath.isEmpty()) {
            text += QStringLiteral("\n\n")
                    + tr("Project: %1").arg(QDir::toNativeSeparators(work.originalProjectPath));
        }
        text += QStringLiteral("\n\n") + tr("Do you want to recover it?");
        QMessageBox box(QMessageBox::Question, tr("Recover Work"), text, QMessageBox::NoButton, this);
        QPushButton* recover = box.addButton(tr("Recover"), QMessageBox::AcceptRole);
        QPushButton* discard = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
        box.addButton(tr("Decide Later"), QMessageBox::RejectRole);
        box.setDefaultButton(recover);
        box.exec();
        if (box.clickedButton() == recover) {
            recoverWork(work);
            return m_recoveringWork.has_value(); // 開けなければ復元していない
        }
        if (box.clickedButton() != discard) {
            return false; // 後で決める（次の起動でまた尋ねる）
        }
        core::log::info("app",
                        "Discarded the autosaved work {}",
                        QDir::toNativeSeparators(work.projectFile).toStdString());
        AutosaveStore::remove(work); // 次に古いものがあれば続けて尋ねる
    }
    return false;
}

void MainWindow::recoverWork(const RecoverableWork& work)
{
    core::log::info("app",
                    "Recovering the autosaved work {}",
                    QDir::toNativeSeparators(work.projectFile).toStdString());
    m_recoveringWork = work;
    openProject(work.projectFile);
    if (m_loader == nullptr) {
        // 開けなかった（理由は表示した）。ファイルは残し、次の起動でまた尋ねる
        m_recoveringWork.reset();
    }
}

bool MainWindow::hasUnsavedChanges() const noexcept
{
    // 塗っている最中のストロークは、まだ履歴に入っていないが変更に数える
    return m_document.has_value() && (!m_history.isClean() || m_strokeInProgress);
}

void MainWindow::updateModifiedMark()
{
    setWindowModified(hasUnsavedChanges());
}

MainWindow::UnsavedChangesAnswer MainWindow::confirmUnsavedChanges(std::function<void()> after_save)
{
    if (!hasUnsavedChanges()) {
        return UnsavedChangesAnswer::Proceed;
    }
    const QString text = m_projectPath.isEmpty() ? tr("Do you want to save your work as a project?")
                                                 : tr("Do you want to save the changes to \"%1\"?")
                                                       .arg(QFileInfo(m_projectPath).fileName());
    const QMessageBox::StandardButton answer
        = QMessageBox::warning(this,
                               tr("Unsaved Changes"),
                               text + QStringLiteral("\n\n")
                                   + tr("Your changes will be lost if you don't save them."),
                               QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                               QMessageBox::Save);
    switch (answer) {
    case QMessageBox::Discard:
        core::log::info("app", "Discarded the unsaved changes");
        return UnsavedChangesAnswer::Proceed;
    case QMessageBox::Save:
        m_afterSave = std::move(after_save);
        saveProject();
        if (m_saver == nullptr) {
            // 保存先の選択を取り消した、または保存を始められなかった
            m_afterSave = {};
            return UnsavedChangesAnswer::Cancel;
        }
        return UnsavedChangesAnswer::SavingFirst;
    default:
        return UnsavedChangesAnswer::Cancel;
    }
}

core::TextureResolution MainWindow::fittedTextureResolution() const
{
    const core::TextureResolution requested = defaultTextureResolution();
    if (m_renderLink.maxTextureSize == 0) {
        return requested;
    }
    const core::TextureResolution fitted = core::fitTextureResolution(requested,
                                                                      m_renderLink.maxTextureSize);
    if (fitted != requested) {
        core::log::warning("app",
                           "Texture resolution {} exceeds the GPU limit ({} pixels); using {}",
                           core::toString(requested),
                           m_renderLink.maxTextureSize,
                           core::toString(fitted));
    }
    return fitted;
}

core::TextureResolution MainWindow::defaultTextureResolution() const
{
    const QVariant value = m_settings->value(kDefaultTextureResolutionKey);
    if (!value.isValid()) {
        return core::kDefaultTextureResolution;
    }
    const std::string text = value.toString().toStdString();
    if (const auto resolution = core::parseTextureResolution(text)) {
        return *resolution;
    }
    core::log::warning("app",
                       "Ignoring {}={} in settings.ini (use 256, 512, 1K, 2K, 4K or 8K); using {}",
                       kDefaultTextureResolutionKey,
                       text,
                       core::toString(core::kDefaultTextureResolution));
    return core::kDefaultTextureResolution;
}

void MainWindow::reportUvProblems(const QString& file_name, const core::UvReport& report)
{
    core::log::info("app",
                    "UV check of {}: UVs {}, {} triangles, {} collapsed, {} overlapping "
                    "({:.2f}% of the used area), {:.1f}% of the tile used, grid {}",
                    file_name.toStdString(),
                    report.hasUvs ? "yes" : "no",
                    report.triangleCount,
                    report.collapsedTriangles,
                    report.overlappingTriangles,
                    report.overlapRatio * kPercent,
                    report.coverage * kPercent,
                    report.resolution);
    const QString text = uvWarningText(report);
    if (text.isEmpty()) {
        return;
    }
    // モデルは表示したまま、塗れない・塗ると困る所があることを知らせる
    QMessageBox::warning(this,
                         tr("Open Model"),
                         tr("\"%1\" was loaded, but there is a problem with its UVs.\n\n%2")
                             .arg(file_name, text));
}

void MainWindow::createStatusBar()
{
    // 使用中の GPU と Vulkan・ドライバの版（N-06）。詳しい内容はツールチップと「バージョン情報」に出す
    m_gpuLabel
        = new QLabel(tr("%1 | Vulkan %2 | %3").arg(m_gpu.name, m_gpu.vulkanVersion, m_gpu.driver),
                     this);
    m_gpuLabel->setToolTip(
        tr("GPU: %1 (%2)\nVulkan supported by the GPU: %3\n"
           "Vulkan used by the application: %4\nDriver: %5")
            .arg(m_gpu.name, m_gpu.type, m_gpu.vulkanVersion, m_gpu.apiVersion, m_gpu.driver));
    // GPU メモリの使用量（#102）。GPU 名の左に出す
    m_gpuMemoryLabel = new QLabel(this);
    m_gpuMemoryLabel->setObjectName("gpuMemory");
    // 1 チャンネルだけを表示しているときの表示の名前（#105）。マテリアルの表示では隠す
    m_channelLabel = new QLabel(this);
    m_channelLabel->setObjectName("displayChannel");
    m_channelLabel->setVisible(false);
    statusBar()->addPermanentWidget(m_channelLabel);
    statusBar()->addPermanentWidget(m_gpuMemoryLabel);
    statusBar()->addPermanentWidget(m_gpuLabel);
    statusBar()->showMessage(tr("Ready"));
    setupGpuMemoryMonitor();
}

void MainWindow::setupGpuMemoryMonitor()
{
    if (!m_renderLink.memoryStatus) {
        m_gpuMemoryLabel->hide();
        return;
    }
    constexpr int kIntervalMs = 1000;
    m_gpuMemoryTimer = new QTimer(this);
    m_gpuMemoryTimer->setInterval(kIntervalMs);
    connect(m_gpuMemoryTimer, &QTimer::timeout, this, &MainWindow::updateGpuMemory);
    m_gpuMemoryTimer->start();
    const rhi::GpuMemoryStatus status = m_renderLink.memoryStatus();
    core::log::info("app",
                    "GPU memory: {} of {} bytes used (budget {})",
                    status.usedBytes,
                    status.budgetBytes,
                    status.budgetFromDriver ? "reported by the driver" : "estimated");
    updateGpuMemory();
}

void MainWindow::updateGpuMemory()
{
    const rhi::GpuMemoryStatus status = m_renderLink.memoryStatus();
    const bool low = isGpuMemoryLow(status);
    m_gpuMemoryLabel->setText(gpuMemoryText(status));
    m_gpuMemoryLabel->setToolTip(gpuMemoryToolTip(status));
    m_gpuMemoryLabel->setStyleSheet(low ? QStringLiteral("color: #d03030; font-weight: bold;")
                                        : QString());

    // 足りなくなりそうなら、取り消しの履歴を古いものから捨てて、残しているテクスチャを空ける。
    // 手放したテクスチャは、前のフレームが使い終わってから（kFramesInFlight フレーム後に）壊れる。
    // 壊れて使用量に表れるまでは次を捨てない。そのあいだ、フレームを描かせて壊させる
    if (m_gpuMemoryReleaseWait > 0) {
        --m_gpuMemoryReleaseWait;
        m_viewport->update();
    } else if (const std::uint64_t excess = gpuMemoryToRelease(status);
               excess > 0 && !m_strokeInProgress) {
        const std::size_t freed = m_history.releaseMemory(static_cast<std::size_t>(excess));
        if (freed > 0) {
            m_gpuMemoryReleaseWait = kGpuMemoryReleaseWaitTicks;
            m_viewport->update();
            core::log::warning(
                "app",
                "GPU memory is low ({} of {} bytes); discarded {} bytes of undo history",
                status.usedBytes,
                status.budgetBytes,
                freed);
            statusBar()
                ->showMessage(tr("GPU memory is low: discarded old undo steps to free memory"),
                              kLowMemoryMessageMs);
            updateUndoActions();
        } else if (!m_gpuMemoryAdvised) {
            // 履歴を捨て切っても足りないときも含めて、足りなくなくなるまでに 1 回だけ知らせる
            m_gpuMemoryAdvised = true;
            core::log::warning(
                "app",
                "GPU memory is low ({} of {} bytes) and no undo history can be discarded",
                status.usedBytes,
                status.budgetBytes);
            statusBar()->showMessage(tr("GPU memory is almost full. Lower the texture resolution "
                                        "or delete layers you do not need"),
                                     kLowMemoryMessageMs);
        }
    }
    if (m_gpuMemoryLow && !low) {
        core::log::info("app",
                        "GPU memory is no longer low ({} of {} bytes)",
                        status.usedBytes,
                        status.budgetBytes);
    }
    m_gpuMemoryLow = low;
    if (!low) {
        m_gpuMemoryAdvised = false;
    }

    // 確保に失敗した（その操作はできなかった）。開いている知らせがあれば、閉じるまで次は出さない。
    // 塗っている途中には出さない（ダイアログに前面を取られると、マウスを放したことが届かない）。
    // 塗り終わった後の更新で出す
    if (status.allocationFailures > m_reportedAllocationFailures && !m_strokeInProgress) {
        m_reportedAllocationFailures = status.allocationFailures;
        if (m_allocationFailureBox.isNull()) {
            m_allocationFailureBox = new QMessageBox(
                QMessageBox::Warning,
                tr("Not Enough GPU Memory"),
                tr("There was not enough GPU memory, so the last operation could not be "
                   "completed.\n\nLower the texture resolution, delete layers you do not need, "
                   "or close other applications that use the GPU."),
                QMessageBox::Ok,
                this);
            m_allocationFailureBox->setAttribute(Qt::WA_DeleteOnClose);
            // QMessageBox は既定でアプリケーションモーダル。モーダルにせず、閉じなくても操作を続けられるようにする
            m_allocationFailureBox->setWindowModality(Qt::NonModal);
            m_allocationFailureBox->show();
        }
    }
}

void MainWindow::restoreWindowState()
{
    const QByteArray geometry = m_settings->value("window/geometry").toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
    const QByteArray state = m_settings->value("window/state").toByteArray();
    if (!state.isEmpty()) {
        restoreState(state);
    }
}

void MainWindow::saveWindowState()
{
    m_settings->setValue("window/geometry", saveGeometry());
    m_settings->setValue("window/state", saveState());
    m_settings->sync();
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this,
        tr("About %1").arg(QApplication::applicationName()),
        tr("<b>%1</b> %2<br><br>"
           "Portable 3D texture painting application<br><br>"
           "This application uses Qt %3 under the GNU LGPL v3.<br>"
           "Qt source code: <a href=\"https://download.qt.io/\">https://download.qt.io/</a><br>"
           "See the <i>licenses</i> folder for third-party licenses.<br><br>"
           "GPU: %4 (%5)<br>"
           "Vulkan: %6 (the application uses %7)<br>"
           "Driver: %8")
            .arg(QApplication::applicationName(),
                 QApplication::applicationVersion(),
                 QString::fromLatin1(qVersion()),
                 m_gpu.name.toHtmlEscaped(),
                 m_gpu.type.toHtmlEscaped(),
                 m_gpu.vulkanVersion.toHtmlEscaped(),
                 m_gpu.apiVersion.toHtmlEscaped(),
                 m_gpu.driver.toHtmlEscaped()));
}

} // namespace ppa3d::app
