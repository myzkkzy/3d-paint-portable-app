#include "app/StartupOptions.h"

#include "core/Log.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>

namespace ppa3d::app {

StartupOptions parseStartupOptions(const QStringList& arguments, const QString& working_folder)
{
    StartupOptions options;
    QCommandLineParser parser;
    const QCommandLineOption
        gpu_option(QStringLiteral("gpu"),
                   QCoreApplication::translate("Startup",
                                               "Index of the GPU to use (listed in the log)."),
                   QStringLiteral("index"));
    parser.addOption(gpu_option);
    const QCommandLineOption measure_option(
        QStringLiteral("measure-strokes"),
        QCoreApplication::translate("Startup",
                                    "Measure the latency of brush strokes and write it to the "
                                    "log."));
    parser.addOption(measure_option);
    const QCommandLineOption memory_option(
        QStringLiteral("gpu-memory-limit"),
        QCoreApplication::translate("Startup",
                                    "Use at most this much GPU memory, in MiB (for testing)."),
        QStringLiteral("MiB"));
    parser.addOption(memory_option);
    parser.addPositionalArgument(QStringLiteral("file"),
                                 QCoreApplication::translate("Startup",
                                                             "Model or project file to open."),
                                 QStringLiteral("[file]"));
    if (!parser.parse(arguments)) {
        // 読めないところだけを無視し、読めたオプションとファイルは使う
        core::log::warning("app", "Ignoring command line: {}", parser.errorText().toStdString());
    }

    const QDir folder(working_folder);
    for (const QString& file : parser.positionalArguments()) {
        if (!file.isEmpty()) {
            // エクスプローラーは Windows の区切り（\）で渡す
            options.files.append(
                QDir::cleanPath(folder.absoluteFilePath(QDir::fromNativeSeparators(file))));
        }
    }
    options.measureStrokes = parser.isSet(measure_option);
    if (parser.isSet(memory_option)) {
        bool is_number = false;
        const qulonglong mebibytes = parser.value(memory_option).toULongLong(&is_number);
        if (is_number && mebibytes > 0) {
            options.gpuMemoryLimitMiB = mebibytes;
        } else {
            core::log::warning("app",
                               "Ignoring --gpu-memory-limit {}: not a size in MiB",
                               parser.value(memory_option).toStdString());
        }
    }
    if (!parser.isSet(gpu_option)) {
        return options;
    }
    bool is_number = false;
    const uint index = parser.value(gpu_option).toUInt(&is_number);
    if (!is_number) {
        core::log::warning("app",
                           "Ignoring --gpu {}: not a GPU index",
                           parser.value(gpu_option).toStdString());
        return options;
    }
    options.gpuIndex = static_cast<std::uint32_t>(index);
    return options;
}

} // namespace ppa3d::app
