#include "app/ExportNames.h"

#include <QChar>
#include <QSet>
#include <QString>
#include <QStringList>

namespace ppa3d::app {

namespace {

/// Windows のファイル名に使えない文字を _ にする
QString fileNamePart(const QString& name)
{
    const QString forbidden = QStringLiteral("<>:\"/\\|?*");
    QString part = name.trimmed();
    for (QChar& character : part) {
        if (forbidden.contains(character) || character.category() == QChar::Other_Control) {
            character = u'_';
        }
    }
    return part;
}

} // namespace

QStringList exportFilePaths(const QString& chosen, const QStringList& material_names)
{
    const QString extension = QStringLiteral(".png");
    const bool has_extension = chosen.endsWith(extension, Qt::CaseInsensitive);
    const QString stem = has_extension ? chosen.chopped(extension.size()) : chosen;
    if (material_names.size() == 1) {
        return {has_extension ? chosen : chosen + extension};
    }

    QStringList paths;
    QSet<QString> used;
    for (qsizetype i = 0; i < material_names.size(); ++i) {
        QString part = fileNamePart(material_names.at(i));
        if (part.isEmpty()) {
            part = QStringLiteral("material%1").arg(i + 1);
        }
        QString unique = part;
        for (int number = 2; used.contains(unique.toCaseFolded()); ++number) {
            unique = QStringLiteral("%1_%2").arg(part).arg(number);
        }
        used.insert(unique.toCaseFolded());
        paths << stem + u'_' + unique + extension;
    }
    return paths;
}

} // namespace ppa3d::app
