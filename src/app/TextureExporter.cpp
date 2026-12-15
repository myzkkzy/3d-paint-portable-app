#include "app/TextureExporter.h"

#include "core/Log.h"

#include <QDir>

#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <future>
#include <string>
#include <utility>

namespace ppa3d::app {

namespace {

/// GPU とファイルの書き込みが終わったかを調べる間隔（ミリ秒）
constexpr int kPollIntervalMs = 10;

} // namespace

TextureExporter::TextureExporter(TextureReader reader, QStringList paths, QObject* parent)
    : QObject(parent)
    , m_reader(std::move(reader))
    , m_paths(std::move(paths))
{
    m_timer.setInterval(kPollIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &TextureExporter::step);
}

TextureExporter::~TextureExporter() = default;

void TextureExporter::start()
{
    m_timer.start();
}

void TextureExporter::cancel()
{
    m_cancelled = true; // 次の step で終わる
}

void TextureExporter::step()
{
    if (m_writing.valid()) {
        finishWriting();
    } else if (m_cancelled) {
        m_reader.cancel();
        finish(Outcome::Cancelled);
    } else if (m_current >= m_paths.size()) {
        finish(Outcome::Saved);
    } else {
        readTexture();
    }
}

void TextureExporter::readTexture()
{
    try {
        render::CompositeRead read = m_reader.poll(static_cast<std::size_t>(m_current));
        if (read.status == rhi::ReadbackStatus::Pending) {
            return;
        }
        if (read.status == rhi::ReadbackStatus::Ready) {
            std::filesystem::path path(
                QDir::toNativeSeparators(m_paths.at(m_current)).toStdWString());
            m_writing = std::async(std::launch::async,
                                   [path = std::move(path), image = std::move(read.image)] {
                                       return io::writePng(path, image);
                                   });
            return;
        }
    } catch (const std::exception& e) {
        // メモリ不足・スレッドを作れないなど。Qt のイベント処理から例外を出さない
        core::log::error("app", "Cannot export the texture: {}", e.what());
        m_reader.cancel();
    }
    finish(Outcome::ReadFailed);
}

void TextureExporter::finishWriting()
{
    if (m_writing.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const std::string path = QDir::toNativeSeparators(currentPath()).toStdString();
    m_writeError = m_writing.get();
    if (!m_writeError.ok()) {
        core::log::error("app", "Cannot export {}: {}", path, m_writeError.detail);
        finish(Outcome::WriteFailed);
        return;
    }
    core::log::info("app", "Exported {}", path);
    ++m_current;
    emit progressed(m_current);
}

void TextureExporter::finish(Outcome outcome)
{
    m_timer.stop();
    emit finished(outcome);
}

} // namespace ppa3d::app
