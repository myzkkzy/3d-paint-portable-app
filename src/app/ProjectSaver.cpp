#include "app/ProjectSaver.h"

#include "core/Log.h"
#include "io/ProjectJson.h"

#include <QDir>

#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <utility>

namespace ppa3d::app {

namespace {

/// GPU とファイルの書き込みが終わったかを調べる間隔（ミリ秒）
constexpr int kPollIntervalMs = 10;

} // namespace

ProjectSaver::ProjectSaver(LayerReader reader,
                           const QString& path,
                           std::string project_json,
                           std::vector<LayerImageRef> images,
                           QObject* parent)
    : QObject(parent)
    , m_reader(std::move(reader))
    , m_path(path)
    , m_projectJson(std::move(project_json))
    , m_images(std::move(images))
    , m_writer(std::make_unique<io::ProjectWriter>(
          std::filesystem::path(QDir::toNativeSeparators(path).toStdWString())))
{
    m_timer.setInterval(kPollIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &ProjectSaver::step);
}

ProjectSaver::~ProjectSaver() = default;

void ProjectSaver::start()
{
    m_elapsed.start();
    m_timer.start();
}

void ProjectSaver::cancel()
{
    m_cancelled = true; // 次の step で終わる
}

void ProjectSaver::step()
{
    if (m_writing.valid()) {
        finishWriting();
        return;
    }
    if (m_cancelled) {
        m_reader.cancel();
        m_writer.reset(); // 一時ファイルを消す
        finish(Outcome::Cancelled);
        return;
    }
    switch (m_stage) {
    case Stage::Open:
        launch([writer = m_writer.get(), json = std::move(m_projectJson)] {
            if (io::ProjectError error = writer->open(); !error.ok()) {
                return error;
            }
            return writer->addEntry(io::kProjectJsonEntry, json);
        });
        return;
    case Stage::Images:
        if (m_current < m_images.size()) {
            readImage();
        } else {
            m_stage = Stage::Commit;
        }
        return;
    case Stage::Commit:
        launch([writer = m_writer.get()] { return writer->commit(); });
        return;
    case Stage::Done:
        core::log::info("app",
                        "Saved the project {} ({} images) in {} ms",
                        QDir::toNativeSeparators(m_path).toStdString(),
                        m_images.size(),
                        m_elapsed.elapsed());
        finish(Outcome::Saved);
        return;
    }
}

void ProjectSaver::readImage()
{
    const LayerImageRef target = m_images.at(m_current);
    try {
        render::LayerRead read = m_reader.poll(target.layer, target.channel);
        if (read.status == rhi::ReadbackStatus::Pending) {
            return;
        }
        if (read.status == rhi::ReadbackStatus::Ready) {
            launch([writer = m_writer.get(),
                    name = io::layerImageEntry(target.layer, target.channel),
                    image = std::move(read.image)] { return writer->addImage(name, image); });
            return;
        }
    } catch (const std::exception& e) {
        // メモリ不足・スレッドを作れないなど。Qt のイベント処理から例外を出さない
        core::log::error("app", "Cannot save the layer image: {}", e.what());
        m_reader.cancel();
    }
    m_writer.reset();
    finish(Outcome::ReadFailed);
}

void ProjectSaver::launch(std::function<io::ProjectError()> task)
{
    try {
        m_writing = std::async(std::launch::async, std::move(task));
    } catch (const std::exception& e) {
        core::log::error("app", "Cannot start saving the project: {}", e.what());
        m_writeError = io::ProjectError{.code = io::ProjectErrorCode::WriteFailed, .detail = {}};
        m_writer.reset();
        finish(Outcome::WriteFailed);
    }
}

void ProjectSaver::finishWriting()
{
    if (m_writing.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    m_writeError = m_writing.get();
    if (!m_writeError.ok()) {
        core::log::error("app",
                         "Cannot save the project {}: {}",
                         QDir::toNativeSeparators(m_path).toStdString(),
                         m_writeError.detail);
        m_writer.reset(); // 一時ファイルを消す。元のファイルは残る
        finish(Outcome::WriteFailed);
        return;
    }
    switch (m_stage) {
    case Stage::Open:
        m_stage = Stage::Images;
        break;
    case Stage::Images:
        ++m_current;
        emit progressed(m_current);
        break;
    case Stage::Commit:
        m_stage = Stage::Done;
        break;
    case Stage::Done:
        break;
    }
}

void ProjectSaver::finish(Outcome outcome)
{
    m_timer.stop();
    m_stage = Stage::Done;
    emit finished(outcome);
}

} // namespace ppa3d::app
