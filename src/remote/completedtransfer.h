#pragma once

#include <QString>
#include <QTemporaryDir>

#include <functional>
#include <memory>

// Hands over a completed ImportService upload of the given kind, or null.
using TakeCompletedTransfer = std::function<std::unique_ptr<QTemporaryDir>(
    const QString& transferId, const QString& kind)>;
