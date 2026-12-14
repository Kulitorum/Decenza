#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>

// Source-independent command validation for ShotUploadService; all effects go
// through the host controllers.
namespace ShotUploadCommandPolicy {

struct Command {
    QString operation;
    QVariantMap arguments;
};

bool decode(const QString& operation, const QVariantMap& arguments,
            Command* command, QString* reason = nullptr);

} // namespace ShotUploadCommandPolicy
