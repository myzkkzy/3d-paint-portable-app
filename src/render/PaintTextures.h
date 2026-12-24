#pragma once

// ペイントのテクスチャと表示用の合成（#81、#82、ADR-039、ADR-043、ADR-044）
//   塗った画素は GPU のテクスチャだけにある（ADR-039）。ここでは次のものを持つ。
//   - レイヤーのテクスチャ：レイヤーの ID とチャンネルで引く。チャンネルを確保したレイヤーにだけ作る
//   - 合成のテクスチャ：マテリアルごと・チャンネルごとに 1 枚（形式はレイヤーと同じ、ミップマップ付き。#105、ADR-071）。
//     メッシュはこれを読んで描く。ドキュメントのテクスチャセットがあるマテリアルは、ベースの値から始めて
//     レイヤーを下から重ねる。ベースカラーはいつもドキュメントの大きさ。ほかのチャンネルは、どれかのレイヤーが
//     そのチャンネルを確保するまでは 1×1 で、確保したら合成し直すときにドキュメントの大きさで作り直す
//     （古いテクスチャは GPU が使い終わってから壊す）。
//     無いマテリアル（塗れないモデル・三角形の無いマテリアル）は、1×1 をマテリアルの基本色・既定の値で塗りつぶす
//   - ストロークのマスクと書き込み用のテクスチャ（テクスチャセットごと。最初に塗るときに作る。ADR-044）。
//     塗っている間は、塗る対象のレイヤーの上にマスク × 不透明度でストロークの色・値を重ねて表示し
//     （塗っているチャンネルすべて。ADR-071）、塗り終わったら同じ計算でレイヤーに書き込む。
//     1 回のストロークで、選んだチャンネルをまとめて塗る（マスクは共通。#104、ADR-070）。
//     書き込み用のテクスチャは形式ごとに 1 枚を使い回す
//   レイヤーを消しても、テクスチャはすぐには壊さない（Undo で同じ ID のレイヤーが戻ったら、そのまま合成する）。
//   消したまま履歴から捨てられたら、layerReleaser で頼まれ、GPU が使い終わってから壊す（#90、ADR-054）。
//   レイヤーの複製・下との結合では、新しいレイヤーの画素を GPU で作る（layerPixelWriter。#210、ADR-064）。
//   頼まれたら次のフレームで、取り消しのタイルの写しと頼まれた順に記録する。
//   UV アイランドの外側は、合成のときに一番近い内側の色で埋める（継ぎ目対策。#85、ADR-047、SeamPadding）。
//   合成し直すのは、印を付けたチャンネル（markDirty）だけ。フレームの描画の前（recordOffscreen）に行う。
//   ストロークでは、塗っているチャンネルだけに印を付ける

#include "core/Brush.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/LayerCommands.h"
#include "core/Mesh.h"
#include "core/StrokeCommand.h"
#include "render/GpuMesh.h"
#include "render/LayerThumbnails.h"
#include "render/SeamPadding.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ppa3d::rhi {
class CommandList;
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

class UndoTiles;

/// ストロークで塗るテクスチャセット 1 つ分
struct StrokeTarget
{
    /// document のテクスチャセットの番号
    std::size_t textureSet = 0;
    /// テクスチャセットのマテリアル（Model::materials の番号）。この区分だけを描いて塗る
    std::uint32_t materialIndex = 0;
    /// 塗るレイヤー（テクスチャセットの塗る対象のレイヤー）
    core::LayerId layer{};
    /// ストロークのマスク（R8。ドキュメントの解像度）。投影スタンプはここに濃さを書く
    rhi::TextureHandle mask;
    /// 塗るチャンネルと値（kChannels の順。レイヤーに確保してあるものだけ）
    std::vector<core::ChannelPaint> channels;
};

/// 合成のテクスチャの読み戻しの途中経過（#86）
struct CompositeRead
{
    rhi::ReadbackStatus status = rhi::ReadbackStatus::Pending;
    /// 合成の結果（sRGB。UV アイランドの外側も埋めてある）。status が Ready のときだけ入る
    core::ImageRgba8 image;
};

/// レイヤーのテクスチャの読み戻しの途中経過（#96）
struct LayerRead
{
    rhi::ReadbackStatus status = rhi::ReadbackStatus::Pending;
    /// レイヤーの画素（テクスチャの形式のまま）。status が Ready のときだけ入る
    core::TextureImage image;
};

/// レイヤーのテクスチャ・合成のテクスチャを持ち、合成を記録する。Device より先に破棄すること
class PaintTextures
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の composite.vert.spv と composite.frag.spv を読み、サンプラーと pipeline を作る。
    /// シェーダーを読めなければ rhi::InitError（ShaderLoadFailed）、
    /// サンプラー・layout・pipeline を作れなければ rhi::InitError（ResourceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<PaintTextures> create(
        rhi::Device& device, const std::filesystem::path& shader_dir);

    PaintTextures(Key /*key*/, rhi::Device& device)
        : m_device(&device)
    {}
    ~PaintTextures();

    PaintTextures(const PaintTextures&) = delete;
    PaintTextures& operator=(const PaintTextures&) = delete;
    PaintTextures(PaintTextures&&) = delete;
    PaintTextures& operator=(PaintTextures&&) = delete;

    /// メッシュの pipeline の set 1 の layout（binding 0〜4 に、core::Channel の順の合成のテクスチャ）
    [[nodiscard]] rhi::BindGroupLayoutHandle materialLayout() const noexcept
    {
        return m_materialLayout;
    }

    /// materials（モデルのマテリアル）・mesh（GPU に送ったモデル）・document（無ければ nullptr）から、
    /// 合成のテクスチャを作り直す。
    /// 前のテクスチャ（レイヤーのテクスチャ・ストロークのテクスチャも）は壊すので、GPU がそれを使い終わってから
    /// 呼ぶこと。塗っている最中なら、そのストロークはやめる。
    /// document は、次に rebuild するまで生きていること。すべて合成し直す印を付ける。
    /// 作れなければ false（理由はログに出す。そのマテリアルは描かない）
    [[nodiscard]] bool rebuild(std::span<const core::Material> materials,
                               const GpuMesh& mesh,
                               const core::Document* document);

    /// material 番目のマテリアルの BindGroup（set 1）。無ければ無効なハンドル
    [[nodiscard]] rhi::BindGroupHandle materialGroup(std::uint32_t material) const noexcept;
    /// material 番目のマテリアルの、高さから作る法線の強さ（テクスチャセットの値。#108、ADR-074）。
    /// ドキュメント・テクスチャセットが無ければ既定の値
    [[nodiscard]] float heightStrength(std::uint32_t material) const noexcept;

    /// layer_id のレイヤーの channel のテクスチャ（ドキュメントの解像度。ミップマップなし）。
    /// 無ければ作る（作った直後は透明）。ドキュメントが無い・作れなければ無効なハンドル（理由はログに出す）
    [[nodiscard]] rhi::TextureHandle ensureLayerTexture(core::LayerId layer_id,
                                                        core::Channel channel);
    /// 作ってあれば、layer_id のレイヤーの channel のテクスチャ。無ければ無効なハンドル
    [[nodiscard]] rhi::TextureHandle layerTexture(core::LayerId layer_id,
                                                  core::Channel channel) const noexcept;

    /// document の texture_set 番目のテクスチャセットのすべてのチャンネルを、次のフレームの前に合成し直す
    /// （レイヤーの設定を変えたとき）
    void markDirty(std::size_t texture_set) noexcept;
    /// texture_set の channel だけを合成し直す（塗ったとき）
    void markDirty(std::size_t texture_set, core::Channel channel) noexcept;
    /// すべて合成し直す
    void markAllDirty() noexcept;

    // ストローク（#82、ADR-044）

    /// ストロークを始める。ドキュメントの塗る対象のテクスチャセット（#94、ADR-065）に、塗る対象のレイヤーがあり、
    /// ロックされていなければ、それを塗る対象にする。paints のうち、そのレイヤーに確保済み（app が確保する）の
    /// チャンネルを塗り、必要なテクスチャ（レイヤー・マスク・書き込み用）を作る。塗る対象があれば true。
    /// 塗る対象は今は多くて 1 つだが、strokeTargets は並びのまま扱う
    [[nodiscard]] bool beginStroke(std::span<const core::ChannelPaint> paints, float opacity);
    /// 塗っている最中か
    [[nodiscard]] bool isStroking() const noexcept { return !m_strokeTargets.empty(); }
    /// 今のストロークで塗るテクスチャセット
    [[nodiscard]] std::span<const StrokeTarget> strokeTargets() const noexcept
    {
        return m_strokeTargets;
    }
    /// 塗るテクスチャセットのマスクを 0 にする（ストロークを始めたフレームで、スタンプの前に記録する）
    void recordClearMasks(rhi::CommandList& commands);
    /// 塗ったテクスチャセットを、次の合成で合成し直す（スタンプを記録した後に呼ぶ）
    void markStrokeDirty() noexcept;
    /// マスクをレイヤーに書き込み、ストロークを終える（合成の前に記録する）。
    /// tiles[i] は strokeTargets()[i] の変わりうるタイル（core::strokeTiles）。その外は書き込まない。
    /// 書き込む前と後のタイルを Undo のために残し、takeStrokeChanges で渡す（#89、ADR-053）
    void recordCommitStroke(rhi::CommandList& commands,
                            std::span<const std::vector<std::uint32_t>> tiles);

    // Undo（#89、ADR-053）

    /// フレームの記録を始める（使い終わった Undo のタイルを壊す）。recordOffscreen の始めに呼ぶ
    void beginFrame();
    /// 取り消し・やり直しで頼まれた、タイルを写す命令と、レイヤーの複製・結合（#210）の命令を、頼まれた順に記録する
    /// （ストロークの書き込みの後、始めの前、合成の前に呼ぶ）
    void recordUndoRequests(rhi::CommandList& commands);
    /// 書き込みを終えたストロークの画素の変化（古い順）。app の履歴に入れる
    [[nodiscard]] std::vector<std::unique_ptr<core::PixelChange>> takeStrokeChanges();
    /// ドキュメントのテクスチャの 1 辺（ドキュメントが無ければ 0）
    [[nodiscard]] std::uint32_t documentTextureSize() const noexcept;

    /// 印を付けた合成のテクスチャを合成し直し、ミップマップを作り直す
    /// （FrameRecorder::recordOffscreen から呼ぶ）。rebuild の後の最初の 1 回は、mesh の UV で継ぎ目対策の表も描く
    void recordComposite(rhi::CommandList& commands, const GpuMesh& mesh);

    // レイヤーの削除（#90、ADR-054）

    /// ドキュメントから外したレイヤーのテクスチャを手放す関数（core::DeleteLayerCommand などに渡す）。
    /// 頼まれたレイヤーのテクスチャは、GPU が使い終わってから（kFramesInFlight フレームの後の beginFrame で）壊す。
    /// rebuild より前に作った関数は、rebuild の後は何もしない（新しいドキュメントの ID は 1 から始まるため）。
    /// PaintTextures が先に無くなっても安全に何もしない
    [[nodiscard]] core::LayerReleaser layerReleaser() const;

    // レイヤーの複製・結合（#210、ADR-064）

    /// 新しいレイヤーの画素を作る関数（core::DuplicateLayerCommand・MergeLayerDownCommand に渡す）。
    /// 頼まれたら、次のフレームの recordUndoRequests で、取り消しのタイルの写しと頼まれた順に記録する。
    /// 書いたレイヤーのテクスチャは、ほかのレイヤーと同じく layerReleaser で頼まれるまで持つ。
    /// rebuild より前に作った関数は、rebuild の後は何もしない。PaintTextures が先に無くなっても安全に何もしない
    [[nodiscard]] core::LayerPixelWriter layerPixelWriter() const;
    /// 記録していないレイヤーの複製・結合があるか
    [[nodiscard]] bool hasLayerOperations() const noexcept
    {
        return !m_layerRequests->operations.empty();
    }

    // サムネイル（#91、ADR-055）

    /// layer_id のサムネイルを次のフレームで描き直す（塗った・取り消したレイヤーには自動で付く）
    void markThumbnailDirty(core::LayerId layer_id);
    /// 描いたサムネイルの読み戻しを始め、読み終わったものを返す（フレームを送った後に呼ぶ。待たない）
    [[nodiscard]] ThumbnailPoll pollThumbnails();

    // 書き出し（#86、ADR-048）

    /// texture_set の合成のテクスチャを CPU に読む。待たないので、Ready か Failed になるまで繰り返し呼ぶ。
    /// 最初の呼び出しで読み戻しを始める。合成し直す印が付いていれば、次のフレームで合成されるまで始めない。
    /// 一度に読めるのは 1 つだけ（別のテクスチャセットを渡すと、前の読み戻しはやめる）
    [[nodiscard]] CompositeRead pollComposite(std::size_t texture_set);
    /// texture_set の channel の合成のテクスチャ（ミップマップの一番細かい段）を CPU に読む（#105。テスト用）。
    /// 待たないので、Ready か Failed になるまで繰り返し呼ぶ。1×1 のままのチャンネルは 1×1 で読む。
    /// pollComposite と同じく、一度に読めるのは 1 つだけ
    [[nodiscard]] LayerRead pollChannelComposite(std::size_t texture_set, core::Channel channel);
    /// 途中の読み戻しをやめる（無ければ何もしない）
    void cancelCompositeRead() noexcept;

    // プロジェクトの保存（#96、ADR-057）

    /// layer_id の channel のテクスチャを CPU に読む。待たないので、Ready か Failed になるまで繰り返し呼ぶ。
    /// 最初の呼び出しで読み戻しを始める。塗っている途中・合成し直す印が付いていれば（塗り終わったストロークを
    /// まだテクスチャに写していないかもしれない）・記録していないレイヤーの複製・結合があれば、
    /// 次のフレームが終わるまで始めない。
    /// 一度に読めるのは 1 つだけ（別のものを渡すと、前の読み戻しはやめる）。テクスチャが無ければ Failed
    [[nodiscard]] LayerRead pollLayer(core::LayerId layer_id, core::Channel channel);
    /// 途中の読み戻しをやめる（無ければ何もしない）
    void cancelLayerRead() noexcept;

    // プロジェクトを開く（#97、ADR-058）

    /// layer_id のレイヤーの channel のテクスチャを作り（あれば使う）、image の画素を送る（GPU の完了を待つ）。
    /// 合成とサムネイルを作り直す印も付ける。image の形式・大きさがテクスチャと違う・ドキュメントに無いレイヤー・
    /// 作れない・送れなければ false（理由はログに出す）
    [[nodiscard]] bool uploadLayer(core::LayerId layer_id,
                                   core::Channel channel,
                                   const core::TextureImage& image);

private:
    /// マテリアル 1 つ分の、チャンネル 1 つの合成のテクスチャ
    struct ChannelComposite
    {
        rhi::TextureHandle texture;
        /// texture の 1 辺（1 か、ドキュメントの大きさ）
        std::uint32_t size = 0;
        /// 合成の始めに塗りつぶす値（core::ChannelValues の形）。テクスチャセットがあればそのベースの値、
        /// 無ければマテリアルの基本色・既定の値
        glm::vec4 base{0.0F};
        bool dirty = true;
    };

    /// マテリアル 1 つ分の合成のテクスチャ
    struct Composite
    {
        /// core::Channel の順
        std::array<ChannelComposite, core::kChannelCount> channels{};
        /// メッシュの set 1（channels のテクスチャと sampler）
        rhi::BindGroupHandle group;
        /// m_repeatSampler か m_clampSampler
        rhi::SamplerHandle sampler;
        /// document のテクスチャセットの番号（無ければ空）
        std::optional<std::size_t> textureSet;
    };

    /// 作り直した合成の、前のテクスチャと BindGroup（前のフレームが読んでいるので、すぐには壊さない）
    struct RetiredComposite
    {
        rhi::TextureHandle texture;
        rhi::BindGroupHandle group;
        /// 作り直したフレーム（beginFrame の回数）
        std::uint64_t frame = 0;
    };

    /// オーバーレイ・法線で重ねる前に、直前までの合成結果を写すテクスチャ（形式ごと。#92、ADR-056）
    struct BlendSource
    {
        rhi::TextureHandle texture;
        rhi::BindGroupHandle group;
    };

    /// レイヤーのチャンネルのテクスチャ
    struct LayerTexture
    {
        rhi::TextureHandle texture;
        /// 合成の pipeline の set 0（texture と空のマスク）
        rhi::BindGroupHandle group;
    };
    using LayerKey = std::pair<core::LayerId, core::Channel>;

    /// レイヤーの複製（Copy）・結合（Merge）の頼み（#210、ADR-064）
    struct LayerOperation
    {
        enum class Kind : std::uint8_t { Copy, Merge };
        Kind kind = Kind::Copy;
        std::size_t textureSet = 0;
        /// Copy：写す元。Merge：下のレイヤー
        core::LayerId source{};
        /// Merge：上のレイヤー
        core::LayerId upper{};
        core::LayerId target{};
        float upperOpacity = 1.0F;
        core::BlendMode upperBlendMode = core::BlendMode::Normal;
        /// 頼まれたときに残っていた取り消しのタイルの頼みの数（それを先に記録する）
        std::size_t undoRequestsBefore = 0;
    };

    /// layerReleaser・layerPixelWriter から頼まれたもの（PaintTextures と関数で共有する）
    struct LayerRequests
    {
        /// rebuild のたびに増やす。違う世代の関数からの頼みは受けない
        std::uint64_t generation = 0;
        std::vector<core::LayerId> layers;
        /// 頼まれた順
        std::vector<LayerOperation> operations;
    };
    /// 壊すのを待っているレイヤー
    struct PendingRelease
    {
        core::LayerId layer{};
        /// 頼みを受け取ったフレーム
        std::uint64_t frame = 0;
    };

    void createResources(const std::filesystem::path& shader_dir);
    /// 頼まれたレイヤーを受け取り、GPU が使い終わったものを壊す（beginFrame から）
    void releaseLayers();
    /// layer_id のレイヤーのすべてのチャンネルのテクスチャと、ストロークの BindGroup を壊す
    void destroyLayer(core::LayerId layer_id);
    /// layer_id のレイヤーの channel のテクスチャを、texture_set の継ぎ目対策の表と組にして作る（あれば使う）。
    /// 作れなければ無効なハンドル（理由はログに出す）
    [[nodiscard]] rhi::TextureHandle createLayerTexture(core::LayerId layer_id,
                                                        core::Channel channel,
                                                        std::size_t texture_set);
    /// レイヤーの複製・結合を記録する（recordUndoRequests から）
    void recordLayerOperation(rhi::CommandList& commands, const LayerOperation& operation);
    void recordCopy(rhi::CommandList& commands, const LayerOperation& operation);
    void recordMerge(rhi::CommandList& commands, const LayerOperation& operation);
    /// material の合成のテクスチャ（ベースカラーは size、ほかは 1×1）と BindGroup を作る。作れなければ空
    [[nodiscard]] std::optional<Composite> createComposite(std::uint32_t material,
                                                           rhi::SamplerHandle sampler,
                                                           std::uint32_t size);
    /// material の channel の合成のテクスチャ（1 辺 size）を作る。作れなければ無効なハンドル
    [[nodiscard]] rhi::TextureHandle createCompositeTexture(std::uint32_t material,
                                                            core::Channel channel,
                                                            std::uint32_t size);
    /// composite のテクスチャを結んだメッシュの set 1 を作る。作れなければ無効なハンドル
    [[nodiscard]] rhi::BindGroupHandle createMaterialGroup(std::uint32_t material,
                                                           const Composite& composite);
    /// テクスチャセットのどれかのレイヤーが channel を確保していて、合成が 1×1 のままなら、
    /// ドキュメントの大きさで作り直す（前のものは GPU が使い終わってから壊す）。作れなければ false（1×1 のまま）
    [[nodiscard]] bool growComposite(std::uint32_t material, core::Channel channel);
    void destroyComposite(const Composite& composite) noexcept;
    /// 作り直した合成の前のテクスチャのうち、GPU が使い終わったものを壊す（all なら全部）
    void destroyRetiredComposites(bool all) noexcept;
    void destroyLayerTexture(const LayerTexture& layer) noexcept;
    void destroyTextures() noexcept;
    /// target の paint のチャンネルに、マスクで重ねた結果を tiles だけ書き込み、Undo のタイルを残す
    void recordCommitChannel(rhi::CommandList& commands,
                             const StrokeTarget& target,
                             const core::ChannelPaint& paint,
                             std::span<const std::uint32_t> tiles);
    /// texture_set のストロークのマスク（無ければ作る）。作れなければ無効なハンドル
    [[nodiscard]] rhi::TextureHandle ensureStrokeMask(std::size_t texture_set);
    /// format の書き込み用のテクスチャ（無ければ作る）。作れなければ無効なハンドル
    [[nodiscard]] rhi::TextureHandle ensureStrokeScratch(core::ChannelFormat format);
    /// m_document のテクスチャセットの継ぎ目対策の表を作り直す（size：1 辺のテクセルの数）
    void rebuildPadding(std::uint32_t size);
    /// texture_set の継ぎ目対策の表。無ければ 0 の 1×1（埋めない）
    [[nodiscard]] rhi::TextureHandle seamOffsets(std::size_t texture_set) const noexcept;
    /// layer の channel のテクスチャと mask を組にした BindGroup（無ければ作る）
    [[nodiscard]] rhi::BindGroupHandle ensureStrokeGroup(std::size_t texture_set,
                                                         core::LayerId layer,
                                                         core::Channel channel,
                                                         rhi::TextureHandle mask);
    /// レイヤーの channel を重ねる BindGroup：塗っている最中のレイヤーで、そのチャンネルを塗っていれば
    /// マスクとの組、それ以外は空のマスクとの組
    [[nodiscard]] rhi::BindGroupHandle layerGroup(std::size_t texture_set,
                                                  core::LayerId layer,
                                                  core::Channel channel) const;
    /// texture_set の channel に、下の結果を読んで重ねるレイヤー（オーバーレイ・2 枚目からの法線）があれば、
    /// 直前までの合成結果を写す
    /// テクスチャ（channel の形式）を作る（#92、ADR-056）。作れなければ false
    [[nodiscard]] bool ensureBlendSource(std::size_t texture_set, core::Channel channel);
    /// composite（channel の合成のテクスチャ）に、テクスチャセットの見えているレイヤーを下から重ねる。
    /// composite の描画を始めた状態で呼ぶ。下の結果を読むレイヤーの前では描画を区切り、合成結果を写す。
    /// 描画を始め直せなかったら false（描画は終わっている）
    [[nodiscard]] bool drawLayers(rhi::CommandList& commands,
                                  std::size_t texture_set,
                                  core::Channel channel,
                                  rhi::TextureHandle composite) const;
    /// 合成のテクスチャの読み戻しを始めるか、途中のものを調べる（pollComposite・pollChannelComposite から）
    [[nodiscard]] LayerRead pollCompositeTexture(std::size_t texture_set, core::Channel channel);

    rhi::Device* m_device;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_fragmentShader;
    /// オーバーレイで重ねるシェーダー（#92）
    rhi::ShaderHandle m_overlayShader;
    /// 法線を法線用の式で重ねるシェーダー（#109、ADR-075）
    rhi::ShaderHandle m_normalShader;
    /// メッシュが合成のテクスチャを読む（線形補間・ミップマップ）。UV が 0〜1 に収まるマテリアルは、
    /// テクスチャの端で反対側の色が混ざらないよう繰り返さない（#85）
    rhi::SamplerHandle m_repeatSampler;
    rhi::SamplerHandle m_clampSampler;
    /// 合成がレイヤーとマスクを読む（同じ大きさなので最も近い画素を読む）
    rhi::SamplerHandle m_layerSampler;
    rhi::BindGroupLayoutHandle m_materialLayout;
    /// binding 0 にレイヤー、binding 1 にストロークのマスク、binding 2 に継ぎ目対策の表
    rhi::BindGroupLayoutHandle m_layerLayout;
    /// オーバーレイ・法線の set 1：binding 0 に直前までの合成結果（#92）
    rhi::BindGroupLayoutHandle m_blendSourceLayout;
    /// 合成。合成先の形式（core::ChannelFormat の値の順。ADR-071）ごとに、重ね方（core::BlendMode の順。ADR-056）ごと
    std::array<std::array<rhi::PipelineHandle, core::kBlendModeCount>, core::kChannelFormatCount>
        m_blendPipelines{};
    /// 法線のレイヤー（一番下を除く）の合成（composite_normal.frag。#109、ADR-075）
    rhi::PipelineHandle m_normalPipeline;
    /// 塗り終わったときの書き込み。書き込むチャンネルの形式ごと（core::ChannelFormat の値の順。ADR-070）
    std::array<rhi::PipelineHandle, core::kChannelFormatCount> m_commitPipelines{};
    /// 下との結合（layer_merge.frag。#210）。set 0 に下、set 1 に上のレイヤーの BindGroup。
    /// パイプラインは書き込むチャンネルの形式ごと（core::ChannelFormat の値の順。ADR-069）
    rhi::ShaderHandle m_mergeShader;
    std::array<rhi::PipelineHandle, core::kChannelFormatCount> m_mergePipelines{};
    /// チャンネルの無いレイヤーの代わりに結合で読む、透明な 1×1 と、その BindGroup
    rhi::TextureHandle m_emptyLayer;
    rhi::BindGroupHandle m_emptyLayerGroup;
    /// オーバーレイ・法線で重ねる前に、直前までの合成結果を写す（ドキュメントの大きさ。形式ごと
    /// （core::ChannelFormat の値の順）に、使うときだけ作る）
    std::array<BlendSource, core::kChannelFormatCount> m_blendSources{};
    /// 塗っていないレイヤーに組にする、0 の 1×1 のマスク（継ぎ目対策の表が無いときの代わりにも使う）
    rhi::TextureHandle m_emptyMask;

    std::unique_ptr<SeamPadding> m_padding;
    std::unique_ptr<LayerThumbnails> m_thumbnails;
    /// Undo のタイル（ADR-053）。TilePixelChange が weak_ptr で指す
    std::shared_ptr<UndoTiles> m_undo;
    /// 外したレイヤーのテクスチャを手放す頼みと、レイヤーの複製・結合の頼み
    /// （layerReleaser・layerPixelWriter が weak_ptr で指す）
    std::shared_ptr<LayerRequests> m_layerRequests = std::make_shared<LayerRequests>();
    std::vector<PendingRelease> m_pendingReleases;
    /// beginFrame の回数
    std::uint64_t m_frame = 0;

    const core::Document* m_document = nullptr;
    /// マテリアルの番号の順
    std::vector<Composite> m_composites;
    std::vector<RetiredComposite> m_retiredComposites;
    std::map<LayerKey, LayerTexture> m_layers;
    /// ストロークのマスク（テクスチャセットの番号の順。作っていなければ空のハンドル）
    std::vector<rhi::TextureHandle> m_strokeMasks;
    /// 塗り終わったときに、レイヤーとストロークを重ねた結果を書く（それからレイヤーに写す）。
    /// 形式ごと（core::ChannelFormat の値の順）に、最初に使うときに作り、テクスチャセット・チャンネルの間で使い回す
    std::array<rhi::TextureHandle, core::kChannelFormatCount> m_strokeScratch{};
    /// レイヤーのチャンネルのテクスチャとそのテクスチャセットのマスクの組（塗ったことのあるものだけ）
    std::map<LayerKey, rhi::BindGroupHandle> m_strokeGroups;
    std::vector<StrokeTarget> m_strokeTargets;
    /// ストロークの不透明度
    float m_strokeOpacity = 0.0F;
    /// 表示に重ねるストローク（core::Channel の順）。rgb：色・値（リニア）、a：不透明度（塗らなければ 0）
    std::array<glm::vec4, core::kChannelCount> m_strokeDisplay{};
    /// 途中の合成の読み戻しと、読んでいるテクスチャセットの番号・チャンネル
    rhi::ReadbackHandle m_compositeRead;
    std::size_t m_compositeReadSet = 0;
    core::Channel m_compositeReadChannel = core::Channel::BaseColor;
    /// 途中のレイヤーの読み戻しと、読んでいるレイヤーとチャンネル
    rhi::ReadbackHandle m_layerRead;
    LayerKey m_layerReadKey;
};

} // namespace ppa3d::render
