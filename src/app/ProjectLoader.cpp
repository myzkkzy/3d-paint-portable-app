#include "app/ProjectLoader.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/Log.h"
#include "io/ProjectReader.h"

#include <chrono>
#include <cstddef>
#include <exception>
#include <future>
#include <memory>
#include <utility>

namespace ppa3d::app {

namespace {

/// 画像を読み終わったかを調べる間隔（ミリ秒）
constexpr int kPollIntervalMs = 10;

/// reader の画像を読む関数。std::function は写せるものしか持てないので、shared_ptr で持つ
LayerImageReader readerFunction(std::shared_ptr<io::ProjectReader> reader)
{
    return [reader = std::move(
                reader)](core::LayerId layer, core::Channel channel, core::TextureImage& image) {
        return reader->readImage(layer, channel, image);
    };
}

} // namespace

ProjectLoader::ProjectLoader(std::unique_ptr<io::ProjectReader> reader,
                             LayerUploader uploader,
                             std::vector<LayerImageRef> images,
                             QObject* parent)
    : ProjectLoader(readerFunction(std::move(reader)),
                    std::move(uploader),
                    std::move(images),
                    OnReadError::Stop,
                    parent)
{}

ProjectLoader::ProjectLoader(LayerImageReader reader,
                             LayerUploader uploader,
                             std::vector<LayerImageRef> images,
                             OnReadError on_read_error,
                             QObject* parent)
    : QObject(parent)
    , m_reader(std::move(reader))
    , m_uploader(std::move(uploader))
    , m_images(std::move(images))
    , m_onReadError(on_read_error)
{
    m_timer.setInterval(kPollIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &ProjectLoader::step);
}

ProjectLoader::~ProjectLoader() = default;

void ProjectLoader::start()
{
    m_elapsed.start();
    m_timer.start();
}

void ProjectLoader::cancel()
{
    m_cancelled = true; // 次の step で終わる
}

void ProjectLoader::step()
{
    if (m_done) {
        return;
    }
    if (m_decoding.valid()) {
        if (m_decoding.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            upload();
        }
        return;
    }
    if (m_cancelled) {
        finish(Outcome::Cancelled);
        return;
    }
    if (m_current >= m_images.size()) {
        core::log::info("app",
                        "Loaded {} layer images in {} ms",
                        m_images.size() - m_skipped.size(),
                        m_elapsed.elapsed());
        finish(Outcome::Loaded);
        return;
    }
    const LayerImageRef target = m_images.at(m_current);
    try {
        m_decoding = std::async(std::launch::async, [&reader = m_reader, target] {
            Decoded decoded;
            decoded.error = reader(target.layer, target.channel, decoded.image);
            return decoded;
        });
    } catch (const std::exception& e) {
        // スレッドを作れないなど。Qt のイベント処理から例外を出さない
        core::log::error("app", "Cannot start reading the layer image: {}", e.what());
        m_readError = {.code = io::ProjectReadErrorCode::InvalidImage, .detail = {}};
        finish(Outcome::ReadFailed);
    }
}

void ProjectLoader::upload()
{
    const LayerImageRef target = m_images.at(m_current);
    try {
        const Decoded decoded = m_decoding.get();
        if (!decoded.error.ok()) {
            if (m_onReadError == OnReadError::Skip) {
                core::log::warning("app",
                                   "Skipped a {} image: {}",
                                   core::channelName(target.channel),
                                   decoded.error.detail);
                m_skipped.push_back(target);
                ++m_current;
                emit progressed(m_current);
                return;
            }
            core::log::error("app", "Cannot read the layer image: {}", decoded.error.detail);
            m_readError = decoded.error;
            finish(Outcome::ReadFailed);
            return;
        }
        if (!m_uploader || !m_uploader(target.layer, target.channel, decoded.image)) {
            finish(Outcome::UploadFailed);
            return;
        }
    } catch (const std::exception& e) {
        core::log::error("app", "Cannot load the layer image: {}", e.what());
        finish(Outcome::UploadFailed);
        return;
    }
    ++m_current;
    emit progressed(m_current);
}

void ProjectLoader::finish(Outcome outcome)
{
    m_timer.stop();
    m_done = true;
    emit finished(outcome);
}

} // namespace ppa3d::app
