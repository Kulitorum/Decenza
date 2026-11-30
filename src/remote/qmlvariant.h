#pragma once

#include <QJSValue>
#include <QVariant>

// A JS object or array that QML passes to a QVariant parameter can arrive as a QJSValue
// rather than a QVariantMap/QVariantList: every grind change from the status bar did on
// Qt 6.12.1 (#2253), and the host's exact type checks refused it as invalidPreference.
// Facades unwrap here, before the value crosses QtRO.
namespace QmlVariant {

inline QVariant unwrap(const QVariant& value)
{
    if (value.metaType() == QMetaType::fromType<QJSValue>())
        return value.value<QJSValue>().toVariant();
    return value;
}

} // namespace QmlVariant
