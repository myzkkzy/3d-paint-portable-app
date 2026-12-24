#pragma once

// ペイントのドキュメント（#77、ADR-008、ADR-039）
//   Document → TextureSet（マテリアルごと）→ Layer（下から上へのスタック）→ Channel。
//   core が持つのは構造と設定だけで、塗った画素は GPU のテクスチャだけにある（ADR-039）。
//   render は、レイヤーの ID とチャンネルで GPU のテクスチャを引く。Qt・Vulkan に依存しない。
//
//   ここにあるのはデータ構造と、それを変える基本の操作だけ。
//   利用者の操作（レイヤーの追加・削除など）は、コマンド（#78）から呼び、Undo の履歴に入れる（ADR-010）

#include "core/Channel.h"
#include "core/NewDocument.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::core {

/// レイヤーの ID。ドキュメントの中で一意で、作り直さない限り変わらない。
/// プロジェクトファイルのレイヤーのフォルダ名（layers/<ID>/。ADR-014）にも使う
enum class LayerId : std::uint32_t {};

/// レイヤーの重ね方（#92、F-39、ADR-056）。計算はリニアの値で行う。s は上のレイヤー、d は下の合成結果
enum class BlendMode : std::uint8_t {
    Normal,   ///< 通常（s で覆う）
    Multiply, ///< 乗算（s × d。暗くなる）
    Screen,   ///< スクリーン（1 − (1 − s)(1 − d)。明るくなる）
    Overlay,  ///< オーバーレイ（d < 0.5 なら 2sd、それ以外は 1 − 2(1 − s)(1 − d)）
    Add,      ///< 加算（s + d。1 を超えた分は切り捨てる）
};

/// BlendMode の種類の数（UI の一覧と、範囲の確かめに使う）
inline constexpr std::size_t kBlendModeCount = 5;

/// 1 枚のレイヤー。チャンネルごとに「確保済み」（GPU にテクスチャがある）と「有効」を持つ（ADR-008）
class Layer
{
public:
    Layer(LayerId layer_id, std::string name);

    [[nodiscard]] LayerId id() const noexcept { return m_id; }

    [[nodiscard]] const std::string& name() const noexcept { return m_name; }
    void setName(std::string name) { m_name = std::move(name); }

    /// 不透明度（0〜1）
    [[nodiscard]] float opacity() const noexcept { return m_opacity; }
    /// 0〜1 に収めて設定する（NaN は 1 にする）
    void setOpacity(float opacity) noexcept;

    [[nodiscard]] BlendMode blendMode() const noexcept { return m_blendMode; }
    void setBlendMode(BlendMode mode) noexcept { m_blendMode = mode; }

    /// 表示する（合成に含める）か
    [[nodiscard]] bool isVisible() const noexcept { return m_visible; }
    void setVisible(bool visible) noexcept { m_visible = visible; }

    /// ロック（塗れない）か
    [[nodiscard]] bool isLocked() const noexcept { return m_locked; }
    void setLocked(bool locked) noexcept { m_locked = locked; }

    /// チャンネルのテクスチャを確保済みか（塗ったことがあるか）
    [[nodiscard]] bool isAllocated(Channel channel) const noexcept;
    /// チャンネルのテクスチャを確保済みにする（最初に塗るときに呼ぶ。確保したチャンネルは有効にする）。
    /// 新しく確保したなら true、確保済みなら false
    bool allocate(Channel channel) noexcept;
    /// チャンネルのテクスチャを手放す（チャンネルを消す操作と Undo で使う）
    void release(Channel channel) noexcept;

    /// チャンネルを合成に含めるか。確保していないチャンネルは、有効でも何も足さない
    [[nodiscard]] bool isEnabled(Channel channel) const noexcept;
    void setEnabled(Channel channel, bool enabled) noexcept;

    /// 確保済みのチャンネルの数
    [[nodiscard]] std::size_t allocatedCount() const noexcept;

private:
    LayerId m_id;
    std::string m_name;
    float m_opacity = 1.0F;
    BlendMode m_blendMode = BlendMode::Normal;
    bool m_visible = true;
    bool m_locked = false;
    std::array<bool, kChannelCount> m_allocated{};
    std::array<bool, kChannelCount> m_enabled{};
};

/// 高さから作る法線の強さ（#108、F-24、ADR-074）。テクスチャセットごとに持つ。
///   高さは凹凸として -1〜1（平らが 0。中の値 h は 0〜1 なので 2h − 1）で表す。
///   強さ s のとき、その差 1.0 を、UV の 1 単位（テクスチャの幅）の s × kHeightDepthPerStrength の深さとみなす。
///   UV の単位で決めるので、解像度を変えても凹凸の見え方は変わらない
inline constexpr float kDefaultHeightStrength = 1.0F;
inline constexpr float kMaxHeightStrength = 10.0F;
inline constexpr float kHeightDepthPerStrength = 0.01F;

/// 強さを 0〜kMaxHeightStrength に収める（NaN は既定の値にする）
[[nodiscard]] float clampHeightStrength(float strength) noexcept;

/// マテリアル 1 つ分のテクスチャ一式（F-18）
struct TextureSet
{
    /// Model::materials の番号
    std::uint32_t materialIndex = 0;
    /// マテリアルの名前（モデルに無ければ空。表示の代わりの名前は app で作る）
    std::string name;
    /// どのレイヤーも塗っていない所の値。合成はここから始める（ADR-039）
    ChannelValues baseValues = defaultChannelValues();
    /// レイヤー（先頭が一番下）
    std::vector<Layer> layers;
    /// 塗る対象のレイヤー（ID は 1 から出すので、0 はどのレイヤーでもない）
    LayerId activeLayer{};
    /// 高さから作る法線の強さ（0〜kMaxHeightStrength。clampHeightStrength で収めた値）
    float heightStrength = kDefaultHeightStrength;

    /// layer_id のレイヤーの位置。無ければ layers.size()
    [[nodiscard]] std::size_t indexOf(LayerId layer_id) const noexcept;
};

/// ドキュメントから外したレイヤー（Document::removeLayer。Undo で同じ ID のまま戻す）
struct RemovedLayer
{
    /// あったテクスチャセットの番号
    std::size_t textureSet = 0;
    /// テクスチャセットの中の位置（先頭が一番下）
    std::size_t position = 0;
    Layer layer;
};

/// ペイントのドキュメント
class Document
{
public:
    /// plan（#76、ADR-038）からドキュメントを作る。テクスチャセットごとに、どのチャンネルも確保していない
    /// 空のレイヤーを 1 枚作り、塗る対象にする。ベースカラーの既定値はマテリアルの基本色にする。
    /// モデルのテクスチャを読み込むチャンネル（importedChannels）があれば、それらを確保済みにしたレイヤーを
    /// その下に作る（画素は、描画に渡した後に app が送る。#110、ADR-076）。
    /// first_layer_name は最初のレイヤーの名前（翻訳した文字列を app から渡す。ADR-011）
    [[nodiscard]] static Document create(const NewDocumentPlan& plan,
                                         std::string_view first_layer_name);

    /// 保存した構造からドキュメントを作り直す（プロジェクトを開く。#97、ADR-057）。
    /// 次のときは nullopt：テクスチャセットが無い・マテリアルの番号が重なっている・
    /// レイヤーの ID が 0 か重なっている（テクスチャセットをまたいでも）・next_layer_id が ID 以下・
    /// 塗る対象（activeLayer）がそのテクスチャセットに無い（0 は「無し」として受け付ける）
    [[nodiscard]] static std::optional<Document> restore(TextureResolution resolution,
                                                         std::vector<TextureSet> texture_sets,
                                                         std::uint32_t next_layer_id);

    /// すべてのテクスチャに共通の解像度
    [[nodiscard]] TextureResolution resolution() const noexcept { return m_resolution; }

    [[nodiscard]] const std::vector<TextureSet>& textureSets() const noexcept
    {
        return m_textureSets;
    }
    /// 設定（不透明度など）を変えるために使う。レイヤーを足すときは addLayer を使う（ID を一意に保つため）
    [[nodiscard]] std::vector<TextureSet>& textureSets() noexcept { return m_textureSets; }

    /// texture_set 番目のテクスチャセットの position 番目（先頭が一番下）にレイヤーを足す。
    /// position が大きすぎれば一番上に置く。足したレイヤーを塗る対象にし、その ID を返す
    LayerId addLayer(std::size_t texture_set, std::string name, std::size_t position);

    /// layer_id のレイヤーを外して返す。無ければ空。
    /// 外したのが塗る対象なら、すぐ下のレイヤー（無ければすぐ上。どちらも無ければ 0）を塗る対象にする
    std::optional<RemovedLayer> removeLayer(LayerId layer_id);

    /// removeLayer で外したレイヤーを、texture_set 番目のテクスチャセットの position 番目に同じ ID のまま戻す
    /// （Undo・Redo 用）。position が大きすぎれば一番上に置く。塗る対象は変えない。
    /// このドキュメントが出した ID でない・同じ ID のレイヤーがある・テクスチャセットが無ければ false で何もしない
    bool insertLayer(std::size_t texture_set, Layer layer, std::size_t position);

    /// layer_id のレイヤーを、同じテクスチャセットの position 番目（先頭が一番下）に動かす。
    /// position が大きすぎれば一番上にする。塗る対象は変えない。レイヤーが無い・位置が変わらなければ false
    bool moveLayer(LayerId layer_id, std::size_t position);

    /// layer_id のレイヤーがあるテクスチャセットの番号。無ければ空
    [[nodiscard]] std::optional<std::size_t> textureSetOf(LayerId layer_id) const noexcept;

    /// layer_id のレイヤー。無ければ nullptr
    [[nodiscard]] Layer* findLayer(LayerId layer_id) noexcept;
    [[nodiscard]] const Layer* findLayer(LayerId layer_id) const noexcept;

    /// 塗る対象のテクスチャセットの番号（#94、F-18、ADR-065）。ストロークはこのテクスチャセットの
    /// 塗る対象のレイヤーにだけ塗る。作った直後・開いた直後は 0（保存した値があればそれ）
    [[nodiscard]] std::size_t activeTextureSet() const noexcept { return m_activeTextureSet; }
    /// 塗る対象のテクスチャセットを変える。範囲外なら false で何もしない
    bool setActiveTextureSet(std::size_t texture_set) noexcept;

    /// 次に出すレイヤーの ID（プロジェクトファイルに保存し、ID を使い回さないようにする。ADR-057）
    [[nodiscard]] std::uint32_t nextLayerId() const noexcept { return m_nextLayerId; }

    /// 確保済みのチャンネルのテクスチャの大きさの合計（バイト。表示用の合成のテクスチャは含まない）
    [[nodiscard]] std::uint64_t allocatedTextureBytes() const noexcept;

private:
    explicit Document(TextureResolution resolution) noexcept;

    /// 新しいレイヤーの ID を出す（ドキュメントの中で使い回さない）
    [[nodiscard]] LayerId issueLayerId() noexcept;

    TextureResolution m_resolution;
    std::vector<TextureSet> m_textureSets;
    std::uint32_t m_nextLayerId = 1;
    std::size_t m_activeTextureSet = 0;
};

} // namespace ppa3d::core
