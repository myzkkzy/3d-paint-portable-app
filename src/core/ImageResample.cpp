#include "core/ImageResample.h"

#include "core/SpanAt.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ppa3d::core {

namespace {

/// 結果の 1 画素に混ぜる元の画素（first から連続する）と、その重み（合計 1）
struct Contribution
{
    std::uint32_t first = 0;
    std::vector<float> weights;
};

/// 1 つの向きについて、結果の画素ごとに混ぜる元の画素を求める
std::vector<Contribution> contributions(std::uint32_t source, std::uint32_t target)
{
    std::vector<Contribution> result(target);
    const double scale = static_cast<double>(source) / target;
    for (std::uint32_t i = 0; i < target; ++i) {
        Contribution& entry = result.at(i);
        if (source > target) {
            // 面積平均：結果の画素が覆う範囲 [begin, end) に、元の画素が入っている割合
            const double begin = i * scale;
            const double end = std::min((i + 1) * scale, static_cast<double>(source));
            entry.first = static_cast<std::uint32_t>(begin);
            for (std::uint32_t j = entry.first; j < source && j < end; ++j) {
                const double covered = std::min(end, j + 1.0)
                                       - std::max(begin, static_cast<double>(j));
                entry.weights.push_back(static_cast<float>(covered / (end - begin)));
            }
        } else {
            // 線形補間：画素の中心どうしを合わせる
            constexpr double kCenter = 0.5;
            const double position = std::clamp(((i + kCenter) * scale) - kCenter,
                                               0.0,
                                               static_cast<double>(source - 1));
            entry.first = static_cast<std::uint32_t>(position);
            const auto fraction = static_cast<float>(position - entry.first);
            entry.weights.push_back(1.0F - fraction);
            if (fraction > 0.0F) {
                entry.weights.push_back(fraction);
            }
        }
    }
    return result;
}

/// 元の画像の行を読み、横の向きだけを結果の幅にする。
/// 拡大では同じ行を続けて使うので、直前の 2 行を覚えておく
class RowSource
{
public:
    RowSource(ImageSize source, std::uint32_t target_width, const ImageRowReader& read_row)
        : m_columns(contributions(source.width, target_width))
        , m_readRow(&read_row)
        , m_sourceRow(source.width)
        , m_current(target_width)
        , m_previous(target_width)
    {}

    std::span<const glm::vec4> row(std::uint32_t source_y)
    {
        if (m_currentY == source_y) {
            return m_current;
        }
        std::swap(m_current, m_previous);
        std::swap(m_currentY, m_previousY);
        if (m_currentY != source_y) {
            (*m_readRow)(source_y, m_sourceRow);
            const std::span<const glm::vec4> pixels(m_sourceRow);
            for (std::size_t column_index = 0; column_index < m_columns.size(); ++column_index) {
                const Contribution& column = m_columns.at(column_index);
                glm::vec4 sum(0.0F);
                std::size_t index = column.first;
                for (const float weight : column.weights) {
                    sum += weight * spanAt(pixels, index);
                    ++index;
                }
                m_current.at(column_index) = sum;
            }
            m_currentY = source_y;
        }
        return m_current;
    }

private:
    std::vector<Contribution> m_columns;
    const ImageRowReader* m_readRow;
    std::vector<glm::vec4> m_sourceRow;
    std::vector<glm::vec4> m_current;
    std::vector<glm::vec4> m_previous;
    /// m_current・m_previous に入っている行（まだ無ければ空）
    std::optional<std::uint32_t> m_currentY;
    std::optional<std::uint32_t> m_previousY;
};

} // namespace

void resampleImage(ImageSize source,
                   ImageSize target,
                   const ImageRowReader& read_row,
                   const ImageRowWriter& write_row)
{
    if (source.width == 0 || source.height == 0 || target.width == 0 || target.height == 0) {
        return;
    }
    RowSource rows(source, target.width, read_row);
    const std::vector<Contribution> lines = contributions(source.height, target.height);
    std::vector<glm::vec4> result(target.width);
    for (std::uint32_t target_y = 0; target_y < target.height; ++target_y) {
        std::ranges::fill(result, glm::vec4(0.0F));
        std::uint32_t source_y = lines.at(target_y).first;
        for (const float weight : lines.at(target_y).weights) {
            const std::span<const glm::vec4> row = rows.row(source_y);
            for (std::size_t column = 0; column < result.size(); ++column) {
                result.at(column) += weight * spanAt(row, column);
            }
            ++source_y;
        }
        write_row(target_y, result);
    }
}

} // namespace ppa3d::core
