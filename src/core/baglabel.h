#pragma once
#include <QByteArray>
#include <QStringList>
#include <QVariantMap>

struct BagLabel {
    QList<QByteArray> photos;
    QVariantMap codes;
    static BagLabel read(const QStringList& files);
};
