#pragma once

// 起動オプション（#101、ADR-062）
//   3DPPA.exe [--gpu <番号>] [--measure-strokes] [--gpu-memory-limit <MiB>] [ファイル...]
//   オプションとファイルの順は問わない。exe のアイコンにファイルをドロップすると、
//   エクスプローラーがそのパスを引数にして起動する（ファイルの関連付けはしない。F-67）

#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

namespace ppa3d::app {

struct StartupOptions
{
    /// --gpu <番号>：使う GPU。番号はログに出す GPU の一覧の番号
    std::optional<std::uint32_t> gpuIndex;
    /// --measure-strokes：ストロークの遅延とフレームの時間を測り、ログに出す（#87、ADR-049）
    bool measureStrokes = false;
    /// --gpu-memory-limit <MiB>：GPU 側のメモリをこの大きさまでしか使わない（GPU メモリが少ないときの
    /// 動きを確かめるためのもの。#102、ADR-066）。0 や数でない値は無視する
    std::optional<std::uint64_t> gpuMemoryLimitMiB;
    /// 開くファイル（絶対パス。渡された順）。開くのは最初の 1 つだけ
    QStringList files;
};

/// arguments（先頭は exe。QCoreApplication::arguments()）を読む。
/// 相対パスのファイルは working_folder（起動したときのフォルダ）からのパスとする。
/// 読めないオプション・値はログに書いて無視する
[[nodiscard]] StartupOptions parseStartupOptions(const QStringList& arguments,
                                                 const QString& working_folder);

} // namespace ppa3d::app
