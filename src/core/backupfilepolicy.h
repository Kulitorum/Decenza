#pragma once

#include <QDate>
#include <QDir>
#include <QSet>
#include <QRegularExpression>
#include <QString>

namespace BackupFilePolicy {

// ProfileManager resolves root files externally first, but reads the
// legacy subfolders from internal storage. Keep each relative name once.
template<class Add>
bool forEachProfile(const QStringList& roots, Add add)
{
    QSet<QString> seen;
    for (const QString& prefix : {QString(), QStringLiteral("user/"), QStringLiteral("downloaded/")}) {
        for (qsizetype i = 0; i < roots.size(); ++i) {
            const auto& root = roots.at(prefix.isEmpty() ? i : roots.size() - 1 - i);
            const QString path = QDir::cleanPath(QDir(root).filePath(prefix));
            if (!prefix.isEmpty() && !QFileInfo::exists(path)) continue;
            const QDir dir(path);
            if (!dir.exists() || !dir.isReadable()) return false;
            const auto files = dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files);
            for (const QFileInfo& file : files) {
                const QString key = prefix + file.fileName();
                if ((prefix.isEmpty() && file.fileName().startsWith('_')) || seen.contains(key)) continue;
                if (file.isSymLink() || !add(key, file)) return false;
                seen.insert(key);
            }
        }
    }
    return true;
}

inline QString catalogFilter()
{
    return QStringLiteral("shots_backup_*.zip");
}

inline bool safeBackupFilename(const QString& filename)
{
    static const QRegularExpression pattern(QStringLiteral("^shots_backup_([0-9]{8})\\.zip$"));
    const auto match = pattern.match(filename);
    return match.hasMatch() && QDate::fromString(match.captured(1), QStringLiteral("yyyyMMdd")).isValid();
}

inline QString filenameFromCatalogRow(const QString& row)
{
    const qsizetype separator = row.lastIndexOf(QLatin1Char('|'));
    if (separator <= 0) return {};
    const QString filename = row.mid(separator + 1);
    return safeBackupFilename(filename) ? filename : QString();
}

} // namespace BackupFilePolicy
