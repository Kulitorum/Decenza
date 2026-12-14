#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

// Lets shared saved-shot graphs use ShotDataModel's PORTAL validation without
// importing the native live-capture singleton.
class PortalSampleTools : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(double ecAxisPadding READ ecAxisPadding CONSTANT FINAL)

public:
    explicit PortalSampleTools(QObject* parent = nullptr) : QObject(parent) {}

    double ecAxisPadding() const;
    Q_INVOKABLE QVariantList ecBounds(const QVariantList& samples) const;
};
