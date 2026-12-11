#pragma once

#include <QtQuick3D/QQuick3DGeometry>
#include <QVector3D>
#include <QtQmlIntegration/qqmlintegration.h>

// Custom cylinder geometry with configurable sides
class PipeCylinderGeometry : public QQuick3DGeometry {
    Q_OBJECT
    // Compile-time registration; the module declares DEPENDENCIES QtQuick3D so qmllint can
    // follow the QQuick3DGeometry prototype. Without that dependency this resolves as
    // "used but it is not resolved" and is no better than the runtime call it replaced.
    QML_ELEMENT

    Q_PROPERTY(float radius READ radius WRITE setRadius NOTIFY radiusChanged)
    Q_PROPERTY(float length READ length WRITE setLength NOTIFY lengthChanged)
    Q_PROPERTY(int sides READ sides WRITE setSides NOTIFY sidesChanged)

public:
    explicit PipeCylinderGeometry(QQuick3DObject *parent = nullptr);

    float radius() const { return m_radius; }
    void setRadius(float radius);

    float length() const { return m_length; }
    void setLength(float length);

    int sides() const { return m_sides; }
    void setSides(int sides);

signals:
    void radiusChanged();
    void lengthChanged();
    void sidesChanged();

private:
    void updateGeometry();

    float m_radius = 8.0f;
    float m_length = 60.0f;
    int m_sides = 16;
};

// Custom sphere geometry with configurable resolution
class PipeSphereGeometry : public QQuick3DGeometry {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(float radius READ radius WRITE setRadius NOTIFY radiusChanged)
    Q_PROPERTY(int sides READ sides WRITE setSides NOTIFY sidesChanged)

public:
    explicit PipeSphereGeometry(QQuick3DObject *parent = nullptr);

    float radius() const { return m_radius; }
    void setRadius(float radius);

    int sides() const { return m_sides; }
    void setSides(int sides);

signals:
    void radiusChanged();
    void sidesChanged();

private:
    void updateGeometry();

    float m_radius = 8.0f;
    int m_sides = 16;
};
