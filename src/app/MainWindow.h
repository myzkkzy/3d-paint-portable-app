#pragma once

#include "app/AutosaveStore.h"
#include "app/ProjectLoader.h"
#include "app/ProjectSaver.h"
#include "app/TextureExporter.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/LayerCommands.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "core/StrokeCommand.h"
#include "core/UvCheck.h"
#include "io/ProjectJson.h"
#include "render/LayerThumbnails.h"
#include "rhi/Types.h"
#include "viewport/ViewportWidget.h"

#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QAction;
class QDockWidget;
class QDragEnterEvent;
class QDropEvent;
class QMenu;
class QSettings;
class QLabel;
class QTimer;

namespace ppa3d::app {

class BrushPanel;
class LayerPanel;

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
/// 複製・結合した新しいレイヤーの画素を作る関数を描画から受け取る（#210、ADR-064。ドキュメントを渡した後に呼ぶ）
using LayerPixelWriterFactory = std::function<core::LayerPixelWriter()>;

/// 描画とのつなぎ（app は Vulkan を知らないので、main.cpp が作って渡す）
struct RenderLink
{
    ModelUploader uploadModel;
    DocumentBinder bindDocument;
    StrokeChangeTaker takeStrokeChanges;
    /// レイヤーの構成・設定を変えた（取り消し・やり直しを含む）ので、次のフレームで合成し直す（#90）
    std::function<void()> documentChanged;
    LayerReleaserFactory layerReleaser;
    LayerPixelWriterFactory layerPixelWriter;
    /// 描き直したレイヤーのサムネイルを受け取る（#91、ADR-055。待たない）
    std::function<render::ThumbnailPoll()> pollThumbnails;
    /// 書き出すテクスチャを GPU から読む（#86）
    TextureReader textureReader;
    /// 保存するレイヤーのテクスチャを GPU から読む（#96）
    LayerReader layerReader;
    /// 開いたプロジェクトのレイヤーの画素を GPU に送る（#97）
    LayerUploader uploadLayer;
    /// 作れるテクスチャの 1 辺の最大（GPU の maxImageDimension2D）。新規作成の解像度をこれに合わせる
    std::uint32_t maxTextureSize = 0;
    /// GPU メモリの使用量・使える量・確保に失敗した回数（#102、ADR-066。待たない）
    std::function<rhi::GpuMemoryStatus()> memoryStatus;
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

    /// 起動するときに開くファイル（コマンドライン引数・exe のアイコンへのドロップ。#101、ADR-062）。
    /// 画面を出した直後、自動保存の復元を尋ねた後で、最初の 1 つを開く
    void setStartupFiles(QStringList files) { m_startupFiles = std::move(files); }

protected:
    void closeEvent(QCloseEvent* event) override;
    /// モデル・プロジェクトのファイルを 1 つだけドロップして開く（#100、ADR-061）
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    /// 右のドックにブラシの設定パネルを置く（#84）。createMenus より先に呼ぶ
    void createBrushDock();
    /// 右のドックにレイヤーパネルを置く（#91）。createMenus より先に呼ぶ
    void createLayerDock();
    /// レイヤーパネルに、今のテクスチャセットのレイヤーを出し直す
    void refreshLayerPanel();
    /// レイヤーパネルの操作（#91、F-11）。選択は Undo の履歴に入れない（ADR-055）
    void selectLayer(core::LayerId layer);
    /// 塗る対象のテクスチャセットを替える（#94、F-18、ADR-065）。履歴には入れない
    void selectTextureSet(std::size_t texture_set);
    void setLayerVisible(core::LayerId layer, bool visible);
    /// スライダーのドラッグの間は、ドキュメントの値を直接変えて表示だけを変える
    void previewLayerOpacity(core::LayerId layer, float opacity);
    /// 確定した不透明度を 1 回の操作として履歴に入れる
    void setLayerOpacity(core::LayerId layer, float opacity);
    /// 高さから作る法線の強さ（#108、ADR-074）。ドラッグの間は値を直接変えて表示だけを変え、
    /// 確定したら 1 回の操作として履歴に入れる
    void previewHeightStrength(std::size_t texture_set, float strength);
    void setHeightStrength(std::size_t texture_set, float strength);
    /// ブレンドモードを 1 回の操作として履歴に入れる（#92）
    void setLayerBlendMode(core::LayerId layer, core::BlendMode mode);
    /// 名前の変更・ロック・並べ替え（#93、F-40、ADR-063）を 1 回の操作として履歴に入れる
    void renameLayer(core::LayerId layer, const QString& name);
    void setLayerLocked(core::LayerId layer, bool locked);
    void moveLayer(core::LayerId layer, std::size_t position);
    /// 塗る対象のレイヤーを 1 つ上（steps が正）・下へ動かす（Layer > Move Layer Up / Down）
    void moveActiveLayer(int steps);
    /// テクスチャセットの表示名（マテリアルの名前。無ければ「Material 番号」）。範囲外なら空
    [[nodiscard]] QString textureSetName(std::size_t texture_set) const;
    /// 塗る対象のテクスチャセットの番号（ドキュメントが無ければ 0）
    [[nodiscard]] std::size_t currentTextureSetIndex() const;
    /// 表示しているテクスチャセット（無ければ nullptr）
    [[nodiscard]] const core::TextureSet* currentTextureSet() const;
    /// 塗る対象のレイヤー（無ければ nullptr）
    [[nodiscard]] const core::Layer* activeLayer() const;
    /// サムネイルの受け取りを始める（描き直すものがある間、タイマーで繰り返す）
    void startThumbnailPolling();
    void pollThumbnails();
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
    /// 塗る対象のレイヤーを複製する・下のレイヤーと結合する（#210）
    void duplicateLayer();
    void mergeLayerDown();
    [[nodiscard]] core::LayerReleaser layerReleaser() const;
    [[nodiscard]] core::LayerPixelWriter layerPixelWriter() const;
    /// 履歴の操作の表示名（ADR-011。core は種類だけを返す）
    [[nodiscard]] static QString commandName(core::CommandType type);
    /// 「ファイル > 開く」：モデルかプロジェクト（.3dppa）を選んで開く（#35、#97）
    void openFile();
    /// path を開く（最近使ったファイル・ドロップ。#100）。未保存の変更を確かめ、無いファイルなら一覧から外す
    void requestOpen(const QString& path);
    /// path を拡張子で、プロジェクト（.3dppa）かモデルとして開く
    void openPath(const QString& path);
    /// 保存・読み込み・書き出しの途中か（この間は開かない・閉じない）
    [[nodiscard]] bool isBusy() const noexcept;
    /// path を最近使ったファイルの先頭に入れる（開けた・保存できたとき）
    void rememberRecentFile(const QString& path);
    /// 「ファイル > 最近使ったファイル」を作り直す（無いファイルは一覧から外す）
    void updateRecentFilesMenu();
    /// path のモデルを読み込んで表示し、新しいドキュメントを作る。失敗したら理由を表示し、前のモデルを残す
    void loadModel(const QString& path);
    /// path のモデルを読む（まだ表示しない）。読めなければ理由を title のダイアログで表示し、空を返す
    [[nodiscard]] std::optional<core::Model> importModel(const QString& path, const QString& title);
    /// model を描画に渡して表示し、前のドキュメントと履歴を捨てる（ドキュメントはまだ作らない）。
    /// 渡せなければ理由を表示し、前のモデルとドキュメントを残して false
    [[nodiscard]] bool showModel(const core::Model& model,
                                 const QString& path,
                                 const QString& title);
    /// plan で新しいドキュメントを作って描画に渡す（plan が空なら、表示だけにする）
    void startNewDocument(const std::optional<core::NewDocumentPlan>& plan);
    /// モデルに付いているテクスチャを、作ったドキュメントのレイヤーに読み込み始める（#110、ADR-076）。
    /// 終わったら（取り消し・失敗でも）finished を呼ぶ。読み込むものが無ければ、すぐに呼ぶ
    void importModelTextures(core::Model model,
                             const core::NewDocumentPlan& plan,
                             std::function<void()> finished);
    /// テクスチャの読み込みを終える。取り消し・失敗なら、テクスチャの無いドキュメントを作り直す
    void finishTextureImport(ProjectLoader::Outcome outcome, const core::NewDocumentPlan& plan);
    /// m_loader を始め、進み具合のダイアログで操作を止める（取り消せる）。終わったら finished を呼ぶ
    void startLoader(const QString& title,
                     std::size_t image_count,
                     const QString& label,
                     std::function<void(ProjectLoader::Outcome)> finished);
    /// 読み込めなかったテクスチャがあれば知らせる
    void reportSkippedTextures(const QString& file_name,
                               const std::vector<core::SkippedTexture>& skipped);
    /// m_document を描画に渡す。GPU のテクスチャを作れなければ、ドキュメントを捨てて false
    [[nodiscard]] bool bindDocument();
    /// path のプロジェクトを開く（#97、ADR-058）。モデルが見つからなければ場所を尋ねる。
    /// 開けなければ理由を表示し、前のモデルとドキュメントを残す
    void openProject(const QString& path);
    /// プロジェクトのモデルの場所を探す。無ければ利用者に選んでもらう（取り消したら空）
    [[nodiscard]] QString locateProjectModel(const QString& project_path,
                                             const io::SavedModelReference& model);
    /// プロジェクトを開いた結果を知らせ、後片付けをする。開けなければ、モデルだけを開いた状態にする
    void finishOpen(ProjectLoader::Outcome outcome);
    /// 「ファイル > 書き出し」：保存先を選び、テクスチャセットごとに PNG で書き出す（#86、ADR-048）
    void exportTextures();
    /// 保存先を選ぶ。取り消したら空
    [[nodiscard]] QString chooseExportPath();
    /// paths のうち今あるファイルを上書きしてよいか尋ねる（無ければ尋ねない）
    [[nodiscard]] bool confirmOverwrite(const QStringList& paths);
    /// 書き出しの結果を知らせ、後片付けをする
    void finishExport(TextureExporter::Outcome outcome);
    /// 「ファイル > 保存」（#96、F-12）。まだ保存していなければ「名前を付けて保存」と同じ
    void saveProject();
    /// 「ファイル > 名前を付けて保存」：保存先を選んで保存する
    void saveProjectAs();
    /// path にプロジェクトを保存し始める（進み具合のダイアログで操作を止める。ADR-057）
    void startSave(const QString& path);
    /// 保存の結果を知らせ、後片付けをする
    void finishSave(ProjectSaver::Outcome outcome);
    /// 書き出し・保存ができるとき（ドキュメントがあり、書き出しも保存もしていない）だけメニューを有効にする
    void updateFileActions();
    /// 未保存の変更があるか（保存したときから履歴が動いた、または塗っている最中。#98、ADR-059）
    [[nodiscard]] bool hasUnsavedChanges() const noexcept;
    /// タイトルバーの未保存の印を今の状態に合わせる
    void updateModifiedMark();
    /// 未保存の変更があるときの答え
    enum class UnsavedChangesAnswer : std::uint8_t {
        Proceed,     ///< 変更が無い・保存しない。そのまま続けてよい
        SavingFirst, ///< 保存を始めた。保存できたら after_save を呼ぶので、今は続けない
        Cancel,      ///< やめる（保存の取り消し・保存できないときも）
    };
    /// 未保存の変更があれば「保存 / 保存しない / キャンセル」を尋ねる（#98、ADR-059）。
    /// 保存を選んだら保存を始め、保存できたときだけ after_save を呼ぶ
    [[nodiscard]] UnsavedChangesAnswer confirmUnsavedChanges(std::function<void()> after_save);
    /// 自動保存（#99、ADR-060）：settings.ini の間隔でタイマーを始める（0 なら自動保存しない）
    void setupAutosave();
    /// GPU メモリの表示を 1 秒ごとに更新する（#102、ADR-066）
    void setupGpuMemoryMonitor();
    /// GPU メモリの使い方を読み、表示する。足りなくなりそうなら警告し、取り消しの履歴を捨てて空ける。
    /// 確保に失敗していれば知らせる
    void updateGpuMemory();
    /// settings.ini の自動保存の間隔（分）。無い・読めなければ既定値
    [[nodiscard]] int autosaveIntervalMinutes() const;
    /// 前の自動保存から変わっていれば、操作を止めずに自動保存を始める（保存などの途中なら少し後にやり直す）
    void maybeAutosave();
    void finishAutosave(ProjectSaver::Outcome outcome);
    /// 途中の自動保存をやめる（手で保存する・書き出す・ドキュメントを替える前）。
    /// PNG にしている途中の画像があれば、それを書き終えるまで待つ
    void stopAutosave();
    /// 画面を出した直後：復元を尋ね、復元しなければ起動するときに渡されたファイルを開く
    void startUp();
    /// 前回に異常終了して残った作業があれば、復元するか尋ねる。復元を始めたら true
    [[nodiscard]] bool offerRecovery();
    /// 起動するときに渡されたファイルの最初の 1 つを開く（開けない形式なら知らせる）
    void openStartupFile();
    /// work を開いて復元する（プロジェクトを開くのと同じ。ADR-058）
    void recoverWork(const RecoverableWork& work);
    /// ウィンドウのタイトルを、保存したプロジェクト（無ければモデル）のファイル名にする
    void updateWindowTitle();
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
    /// 自動保存のファイルとロック（exe の隣の autosave/。#99、ADR-060）
    std::unique_ptr<AutosaveStore> m_autosave;
    /// 自動保存の間隔のタイマーと、保存などの途中だったときにやり直すタイマー（親子関係で所有する）
    QTimer* m_autosaveTimer = nullptr;
    QTimer* m_autosaveRetryTimer = nullptr;
    /// 途中の自動保存（受け取ってから壊すので、親子関係にはしない）
    std::unique_ptr<ProjectSaver> m_autosaver;
    /// 最後に自動保存した・今自動保存している履歴の番号（CommandHistory::revision）
    std::uint64_t m_autosavedRevision = 0;
    std::uint64_t m_autosavingRevision = 0;
    /// 復元のために開いている作業と、復元した作業（このセッションで保存できるまでファイルを残す）
    std::optional<RecoverableWork> m_recoveringWork;
    std::optional<RecoverableWork> m_recoveredWork;
    /// 起動するときに開くファイル（#101）と、復元を選んだので開かなかったファイル（復元できたらダイアログで知らせる）
    QStringList m_startupFiles;
    QString m_startupFileNotOpened;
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
    QAction* m_renameLayerAction = nullptr;
    QAction* m_lockLayerAction = nullptr;
    QAction* m_moveLayerUpAction = nullptr;
    QAction* m_moveLayerDownAction = nullptr;
    QAction* m_duplicateLayerAction = nullptr;
    QAction* m_mergeLayerDownAction = nullptr;
    /// 開いているモデルのファイル名（拡張子なし）。書き出すファイルの名前の初期値
    QString m_modelName;
    /// 開いているモデルの絶対パスと、保存したときに比べる頂点数・UV の範囲（ADR-057）
    QString m_modelPath;
    std::size_t m_modelVertexCount = 0;
    core::UvBounds m_modelUvBounds;
    /// 最後に保存したプロジェクトファイル（まだ保存していなければ空）
    QString m_projectPath;
    QAction* m_saveAction = nullptr;
    QAction* m_saveAsAction = nullptr;
    /// 「ファイル > 最近使ったファイル」（#100）
    QMenu* m_recentFilesMenu = nullptr;
    /// 保存の途中なら、その進行（親子関係で所有する）
    ProjectSaver* m_saver = nullptr;
    /// 未保存の変更の確認で「保存」を選んだときの、保存できた後に続ける操作（終了・開く）
    std::function<void()> m_afterSave;
    /// プロジェクトを開く途中・モデルのテクスチャを読み込む途中なら、その進行（親子関係で所有する）と、
    /// 開いているプロジェクトのパス
    ProjectLoader* m_loader = nullptr;
    QString m_openingPath;
    /// プロジェクトを開けなかったときに、代わりに作るドキュメント（モデルだけを開いたときと同じ）
    std::optional<core::NewDocumentPlan> m_openFallback;
    QAction* m_exportAction = nullptr;
    /// 書き出しの途中だけある（親子関係で所有する）
    TextureExporter* m_exporter = nullptr;
    /// ブラシの設定パネル（今のブラシの設定はこれが持つ。#84）と、それを入れたドック
    BrushPanel* m_brushPanel = nullptr;
    QDockWidget* m_brushDock = nullptr;
    /// レイヤーパネル（#91）と、それを入れたドック
    LayerPanel* m_layerPanel = nullptr;
    QDockWidget* m_layerDock = nullptr;
    /// サムネイルを受け取るタイマー（親子関係で所有する）
    QTimer* m_thumbnailTimer = nullptr;
    /// 不透明度のスライダーをドラッグしているレイヤーと、ドラッグを始める前の不透明度
    core::LayerId m_opacityDragLayer{};
    float m_opacityDragStart = 1.0F;
    /// 高さの強さのスライダーをドラッグしているテクスチャセットと、ドラッグを始める前の強さ
    std::optional<std::size_t> m_heightDragSet;
    float m_heightDragStart = core::kDefaultHeightStrength;
    QLabel* m_gpuLabel = nullptr;     ///< ステータスバーの GPU 名と Vulkan・ドライバの版
    QLabel* m_channelLabel = nullptr; ///< 1 チャンネルだけを表示しているときの、その名前（#105）
    /// GPU メモリの使用量（#102）と、それを更新するタイマー（親子関係で所有する）
    QLabel* m_gpuMemoryLabel = nullptr;
    QTimer* m_gpuMemoryTimer = nullptr;
    /// 前に調べたときに足りなくなりそうだったか（足りなくなくなったときにログに出す）
    bool m_gpuMemoryLow = false;
    /// 足りなくなりそうで捨てる履歴も無いことを、もう知らせたか（足りなくなくなるまで 1 回だけ知らせる）
    bool m_gpuMemoryAdvised = false;
    /// 履歴を捨てた後、次に捨てるかを決めるまでに待つ、残りの更新の回数
    int m_gpuMemoryReleaseWait = 0;
    /// 知らせた、確保に失敗した回数
    std::uint32_t m_reportedAllocationFailures = 0;
    /// 確保に失敗したことを知らせているダイアログ（閉じるまで次は出さない。閉じたら自分で消える）
    QPointer<QMessageBox> m_allocationFailureBox;
    viewport::ViewportWidget* m_viewport = nullptr; ///< 中央の 3D 表示（親子関係で所有する）
};

} // namespace ppa3d::app
