#pragma once

// 書き出すファイルの名前（#86、ADR-048）

#include <QString>
#include <QStringList>

namespace ppa3d::app {

/// chosen（保存ダイアログで選んだパス）と、テクスチャセットのマテリアルの名前から、書き出すパスを決める。
/// 1 つなら chosen をそのまま使う。複数なら「名前_マテリアル名.png」にする。
/// 拡張子が .png でなければ足す。マテリアル名のうちファイル名に使えない文字は _ にし、
/// 空の名前は「material番号」に、同じ名前（大文字・小文字は区別しない）は後ろに番号を付けて分ける
[[nodiscard]] QStringList exportFilePaths(const QString& chosen, const QStringList& material_names);

} // namespace ppa3d::app
