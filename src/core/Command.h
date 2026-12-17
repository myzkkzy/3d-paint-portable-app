#pragma once

// 編集操作のコマンドと Undo の履歴（#78、ADR-010、ADR-040）
//   ドキュメントを変える操作はすべてコマンドにし、CommandHistory に入れて取り消し・やり直しできるようにする。
//   カメラ操作・表示の切替など、ドキュメントを変えない操作は入れない（ADR-010）。
//   コマンドはレイヤーを ID で指す（レイヤーの並びが変わっても壊れないように）。Qt・Vulkan に依存しない。

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace ppa3d::core {

class Document;

/// コマンドの種類。Undo 履歴パネル（#140）やメニューの表示名は、app がこれから tr() で作る（ADR-011）。
/// コマンドを足すときに値を足す
enum class CommandType : std::uint8_t {
    Stroke,          ///< ブラシのストローク（StrokeCommand）
    AddLayer,        ///< レイヤーの追加（AddLayerCommand）
    DeleteLayer,     ///< レイヤーの削除（DeleteLayerCommand）
    LayerOpacity,    ///< レイヤーの不透明度（SetLayerOpacityCommand）
    LayerVisibility, ///< レイヤーの表示切替（SetLayerVisibleCommand）
    LayerBlendMode,  ///< レイヤーのブレンドモード（SetLayerBlendModeCommand。#92）
    RenameLayer,     ///< レイヤーの名前の変更（RenameLayerCommand。#93）
    LayerLock,       ///< レイヤーのロック（SetLayerLockedCommand。#93）
    MoveLayer,       ///< レイヤーの並べ替え（MoveLayerCommand。#93）
    DuplicateLayer,  ///< レイヤーの複製（DuplicateLayerCommand。#210）
    MergeLayerDown,  ///< 下のレイヤーとの結合（MergeLayerDownCommand。#210）
    HeightStrength,  ///< 高さから作る法線の強さ（SetHeightStrengthCommand。#108）
};

/// 編集操作 1 回分。undo と redo は、ドキュメントを実行の前と後の状態に交互に戻す
class Command
{
public:
    Command() = default;
    virtual ~Command() = default;

    Command(const Command&) = delete;
    Command& operator=(const Command&) = delete;
    Command(Command&&) = delete;
    Command& operator=(Command&&) = delete;

    [[nodiscard]] virtual CommandType type() const noexcept = 0;

    /// 初めて実行する（CommandHistory::execute が呼ぶ）。実行できなければ false を返し、何も変えない。
    /// 既定は redo と同じ
    [[nodiscard]] virtual bool execute(Document& document)
    {
        redo(document);
        return true;
    }

    /// 実行の前の状態に戻す
    virtual void undo(Document& document) = 0;
    /// 実行の後の状態にする
    virtual void redo(Document& document) = 0;

    /// 取り消しのために持っているデータの大きさ（バイト。タイルの差分など）。履歴のメモリ上限（N-09、#147）に使う
    [[nodiscard]] virtual std::size_t memoryBytes() const noexcept { return 0; }
};

/// 履歴のメモリの上限の既定値（1 GiB）。設定で変えられるようにするのは #147（ADR-053）
inline constexpr std::size_t kDefaultHistoryMemoryLimit = std::size_t{1} << 30U;

/// Undo の履歴。ドキュメント 1 つに 1 つ持つ
class CommandHistory
{
public:
    /// command を実行し、成功したら履歴に入れる。実行できなかったら（または command が空なら）false で、何も入れない。
    /// やり直しの履歴は捨てる
    bool execute(std::unique_ptr<Command> command, Document& document);

    /// すでにドキュメントに反映した操作を、実行せずに履歴に入れる。
    /// ストロークのように、操作の途中で直接反映し、終わってからまとめて入れるものに使う（ADR-040）。
    /// やり直しの履歴は捨てる。command が空なら何もしない
    void push(std::unique_ptr<Command> command);

    /// 最後の操作を取り消す。取り消せるものが無ければ false
    bool undo(Document& document);
    /// 取り消した操作をやり直す。やり直せるものが無ければ false
    bool redo(Document& document);

    [[nodiscard]] bool canUndo() const noexcept { return m_position > 0; }
    [[nodiscard]] bool canRedo() const noexcept { return m_position < m_commands.size(); }
    /// 取り消せる操作の数
    [[nodiscard]] std::size_t undoCount() const noexcept { return m_position; }
    /// やり直せる操作の数
    [[nodiscard]] std::size_t redoCount() const noexcept { return m_commands.size() - m_position; }

    /// 次に取り消す操作（メニューの「Undo ○○」の表示用）。無ければ nullptr
    [[nodiscard]] const Command* nextUndo() const noexcept;
    /// 次にやり直す操作。無ければ nullptr
    [[nodiscard]] const Command* nextRedo() const noexcept;

    /// 履歴をすべて捨てる（新しいドキュメントを開いたときなど）。今の状態を保存済みとみなす
    void clear() noexcept;

    /// 今の状態を保存済みにする（保存したときに呼ぶ）
    void markClean() noexcept { m_cleanPosition = m_position; }
    /// 保存済みの状態と同じか（未保存の変更の確認 #98 に使う）。
    /// 保存した後に取り消してから別の操作をすると、保存済みの状態には戻れないので false のまま
    [[nodiscard]] bool isClean() const noexcept { return m_cleanPosition == m_position; }
    /// 今の状態を、保存済みの状態に戻れないものにする（markClean するまで isClean は false）。
    /// 自動保存から復元したドキュメントのように、履歴は空でも保存していないときに使う（#99）
    void markUnsaved() noexcept { m_cleanPosition.reset(); }

    /// 履歴が動く（execute・push・undo・redo・clear）たびに増える番号。
    /// 前に調べたときから操作があったかを比べる（自動保存 #99）。同じ状態に戻っても番号は戻らない
    [[nodiscard]] std::uint64_t revision() const noexcept { return m_revision; }

    /// 履歴の全コマンドの memoryBytes の合計
    [[nodiscard]] std::size_t memoryBytes() const noexcept;

    /// 履歴のメモリの上限（バイト）。execute・push で入れた後、合計が上限を超えていれば、
    /// 古い操作から捨てる（N-09）。最後に入れた操作は、上限より大きくても残す
    void setMemoryLimit(std::size_t bytes);
    [[nodiscard]] std::size_t memoryLimit() const noexcept { return m_memoryLimit; }
    /// 上限に収まるよう捨てた、古い操作の数の合計（ログ・テスト用）
    [[nodiscard]] std::size_t droppedCount() const noexcept { return m_droppedCount; }

    /// 履歴を捨てて、memoryBytes の合計を bytes 以上減らす（GPU メモリが足りなくなりそうなとき。#102、ADR-066）。
    /// やり直しの履歴（新しいものから）、次に実行済みの古いものから捨てる。足りなければすべて捨てる。
    /// 捨てた操作のデータ（GPU に残したテクスチャなど）は、捨てたときに手放される。減った大きさを返す
    std::size_t releaseMemory(std::size_t bytes);

private:
    /// やり直しの履歴（m_position から後）を捨てる
    void dropRedo() noexcept;
    /// 合計が上限を超えていれば、古い操作から捨てる
    void trimToLimit();
    /// 実行済みの古いものから count 個を捨てる
    void dropOldest(std::size_t count);

    /// 先頭が一番古い。[0, m_position) が実行済み、[m_position, size) が取り消し済み
    std::vector<std::unique_ptr<Command>> m_commands;
    std::size_t m_position = 0;
    /// 保存済みの状態の位置。保存済みの状態に戻れなくなったら空
    std::optional<std::size_t> m_cleanPosition = 0;
    std::size_t m_memoryLimit = kDefaultHistoryMemoryLimit;
    std::size_t m_droppedCount = 0;
    std::uint64_t m_revision = 0;
};

} // namespace ppa3d::core
