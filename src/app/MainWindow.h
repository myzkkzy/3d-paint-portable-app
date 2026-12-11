#pragma once

#include "app/TextureExporter.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/LayerCommands.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "core/StrokeCommand.h"
#include "core/UvCheck.h"
#include "viewport/ViewportWidget.h"

#include <QMainWindow>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QAction;
class QDockWidget;
class QSettings;
class QLabel;

namespace ppa3d::app {

class BrushPanel;

/// 使用中の GPU の表示用の情報（N-06）。文字列は表示する形に整えたもの
struct GpuDisplayInfo
{
    QString name;          ///< 例："NVIDIA GeForce RTX 3060"
    QString type;          ///< 例："Discrete GPU"（翻訳済み）
    QString vulkanVersion; ///< GPU が対応している Vulkan の版。例："1.4.341"
    QString apiVersion;    ///< アプリが使う Vulkan の版。例："1.3.0"
    QString driver;        ///< 例："NVIDIA 610.88"
};

/// 読み込んだモデルを描画に渡す（GPU に送る）。送れなければ false（前のモデルを描き続ける）
using ModelUploader = std::function<bool(const core::Model& model)>;
/// 表示するドキュメントを描画に渡す（#81。nullptr なら外す）。GPU のテクスチャを作れなければ false
using DocumentBinder = std::function<bool(const core::Document* document)>;
/// 塗り終わったストロークの画素の変化を描画から受け取る（#89、ADR-053。古い順。何も塗らなければ空）
using StrokeChangeTaker = std::function<std::vector<std::unique_ptr<core::PixelChange>>()>;

/// 外したレイヤーのテクスチャを手放す関数を描画から受け取る（#90、ADR-054。ドキュメントを渡した後に呼ぶ）
using LayerReleaserFactory = std::function<core::LayerReleaser()>;

/// 描画とのつなぎ（app は Vulkan を知らないので、main.cpp が作って渡す）
struct RenderLink
{
    ModelUploader uploadModel;
    DocumentBinder bindDocument;
    StrokeChangeTaker takeStrokeChanges;
    /// レイヤーの構成・設定を変えた（取り消し・やり直しを含む）ので、次のフレームで合成し直す（#90）
    std::function<void()> documentChanged;
    LayerReleaserFactory layerReleaser;
    /// 書き出すテクスチャを GPU から読む（#86）
    TextureReader textureReader;
    /// 作れるテクスチャの 1 辺の最大（GPU の maxImageDimension2D）。新規作成の解像度をこれに合わせる
    std::uint32_t maxTextureSize = 0;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(GpuDisplayInfo gpu,
               viewport::SurfaceFactory surface_factory,
               RenderLink render_link,
               QWidget* parent = nullptr);
    ~MainWindow() override;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    /// 中央の 3D 表示
    [[nodiscard]] viewport::ViewportWidget* viewport() const noexcept { return m_viewport; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    /// 右のドックにブラシの設定パネルを置く（#84）。createMenus より先に呼ぶ
    void createBrushDock();
    void createMenus();
    /// ブラシの大きさを steps 段（正で大きく）変え、ステータスバーに出す（#80、[ ]）
    void stepBrushSize(int steps);
    /// ストロークを始める前に、塗るレイヤーのチャンネルを確保する（#82）
    void prepareStroke();
    /// 塗り終わったストロークを Undo の履歴に入れる（#89、ADR-053）
    void recordStroke();
    /// 「編集 > 元に戻す」「やり直す」（#89、F-10）
    void undo();
    void redo();
    /// 取り消し・やり直し・レイヤーの操作のメニューの表示と、使えるかを今の状態に合わせる
    void updateUndoActions();
    /// command を実行して履歴に入れ、合成し直す（#90）。実行できなければ何もせず false
    bool executeCommand(std::unique_ptr<core::Command> command);
    /// レイヤーの構成・設定を変えたので、合成し直して描き直す
    void notifyDocumentChanged();
    /// 「レイヤー > 新しいレイヤー」「レイヤーを削除」（#90、F-11）
    void addLayer();
    void deleteLayer();
    /// 履歴の操作の表示名（ADR-011。core は種類だけを返す）
    [[nodiscard]] static QString commandName(core::CommandType type);
    /// 「ファイル > 開く」：ファイルを選んで読み込み、表示する（#35）
    void openModel();
    /// path のモデルを読み込んで表示する。失敗したら理由を表示し、前のモデルを残す
    void loadModel(const QString& path);
    /// 「ファイル > 書き出し」：保存先を選び、テクスチャセットごとに PNG で書き出す（#86、ADR-048）
    void exportTextures();
    /// 保存先を選ぶ。取り消したら空
    [[nodiscard]] QString chooseExportPath();
    /// paths のうち今あるファイルを上書きしてよいか尋ねる（無ければ尋ねない）
    [[nodiscard]] bool confirmOverwrite(const QStringList& paths);
    /// 書き出しの結果を知らせ、後片付けをする
    void finishExport(TextureExporter::Outcome outcome);
    /// 書き出せるとき（ドキュメントがあり、書き出しの途中でない）だけメニューを有効にする
    void updateExportAction();
    /// 読み込んだモデルの UV の検査の結果をログに書き、問題があれば警告する（#73、F-21）
    void reportUvProblems(const QString& file_name, const core::UvReport& report);
    /// settings.ini の既定のテクスチャ解像度（無い・読めなければ 2K。ADR-038）
    [[nodiscard]] core::TextureResolution defaultTextureResolution() const;
    /// 既定の解像度を、GPU が作れる大きさまで下げたもの（#81。下げたらログに出す）
    [[nodiscard]] core::TextureResolution fittedTextureResolution() const;
    void createStatusBar();
    void restoreWindowState();
    void saveWindowState();
    void showAbout();

    std::unique_ptr<QSettings> m_settings;
    GpuDisplayInfo m_gpu;
    RenderLink m_renderLink;
    /// 開いているモデルのドキュメント（#77、ADR-038、ADR-039）。塗れないモデルなら空。
    /// GPU のテクスチャ（#81）は、これのレイヤーの ID とチャンネルで作る。描画はこれを指すので、
    /// 置き換える・壊す前に描画から外す（RenderLink::bindDocument(nullptr)）
    std::optional<core::Document> m_document;
    /// m_document の Undo の履歴（#89、ADR-040、ADR-053）。ドキュメントを替えたら消す
    core::CommandHistory m_history;
    /// 塗っているストロークで塗るレイヤーと、そのストロークで初めて確保したチャンネル
    std::vector<core::StrokeLayer> m_strokeLayers;
    /// ストロークを始めてから、書き込みを履歴に入れるまで（この間は取り消し・やり直しをしない）
    bool m_strokeInProgress = false;
    QAction* m_undoAction = nullptr;
    QAction* m_redoAction = nullptr;
    /// レイヤーを操作するテクスチャセット。切り替える UI は #94 で作る（それまでは最初のテクスチャセット）
    std::size_t m_currentTextureSet = 0;
    QAction* m_addLayerAction = nullptr;
    QAction* m_deleteLayerAction = nullptr;
    /// 開いているモデルのファイル名（拡張子なし）。書き出すファイルの名前の初期値
    QString m_modelName;
    QAction* m_exportAction = nullptr;
    /// 書き出しの途中だけある（親子関係で所有する）
    TextureExporter* m_exporter = nullptr;
    /// ブラシの設定パネル（今のブラシの設定はこれが持つ。#84）と、それを入れたドック
    BrushPanel* m_brushPanel = nullptr;
    QDockWidget* m_brushDock = nullptr;
    QLabel* m_gpuLabel = nullptr; ///< ステータスバーの GPU 名と Vulkan・ドライバの版
    viewport::ViewportWidget* m_viewport = nullptr; ///< 中央の 3D 表示（親子関係で所有する）
};

} // namespace ppa3d::app
