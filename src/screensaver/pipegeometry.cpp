#include "pipegeometry.h"
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// --- PipeCylinderGeometry ---

PipeCylinderGeometry::PipeCylinderGeometry(QQuick3DObject *parent)
    : QQuick3DGeometry(parent)
{
    updateGeometry();
}

void PipeCylinderGeometry::setRadius(float radius)
{
    if (qFuzzyCompare(m_radius, radius))
        return;
    m_radius = radius;
    updateGeometry();
    emit radiusChanged();
}

void PipeCylinderGeometry::setLength(float length)
{
    if (qFuzzyCompare(m_length, length))
        return;
    m_length = length;
    updateGeometry();
    emit lengthChanged();
}

void PipeCylinderGeometry::setSides(int sides)
{
    if (m_sides == sides || sides < 3)
        return;
    m_sides = sides;
    updateGeometry();
    emit sidesChanged();
}

void PipeCylinderGeometry::updateGeometry()
{
    clear();

    const int vertexCount = m_sides * 2;
    const int indexCount = m_sides * 6;  // 2 triangles per quad

    // position (3 floats) + normal (3 floats)
    const int stride = 6 * sizeof(float);

    QByteArray vertexData;
    vertexData.resize(vertexCount * stride);
    float *vp = reinterpret_cast<float *>(vertexData.data());

    QByteArray indexData;
    indexData.resize(indexCount * sizeof(quint16));
    quint16 *ip = reinterpret_cast<quint16 *>(indexData.data());

    const float halfLength = m_length / 2.0f;

    for (int j = 0; j < m_sides; ++j) {
        float phi = (float(j) / m_sides) * 2.0f * M_PI;
        float cosPhi = std::cos(phi);
        float sinPhi = std::sin(phi);

        // Bottom vertex
        int idx = j * 6;
        vp[idx + 0] = m_radius * cosPhi;   // x
        vp[idx + 1] = -halfLength;          // y
        vp[idx + 2] = m_radius * sinPhi;   // z
        vp[idx + 3] = cosPhi;               // nx
        vp[idx + 4] = 0.0f;                 // ny
        vp[idx + 5] = sinPhi;               // nz

        // Top vertex
        idx = (m_sides + j) * 6;
        vp[idx + 0] = m_radius * cosPhi;
        vp[idx + 1] = halfLength;
        vp[idx + 2] = m_radius * sinPhi;
        vp[idx + 3] = cosPhi;
        vp[idx + 4] = 0.0f;
        vp[idx + 5] = sinPhi;
    }

    int ti = 0;
    for (int j = 0; j < m_sides; ++j) {
        int bottom = j;
        int bottomNext = (j + 1) % m_sides;
        int top = m_sides + j;
        int topNext = m_sides + (j + 1) % m_sides;

        ip[ti++] = bottom;
        ip[ti++] = top;
        ip[ti++] = bottomNext;

        ip[ti++] = bottomNext;
        ip[ti++] = top;
        ip[ti++] = topNext;
    }

    setVertexData(vertexData);
    setIndexData(indexData);
    setStride(stride);
    setBounds(QVector3D(-m_radius, -halfLength, -m_radius),
              QVector3D(m_radius, halfLength, m_radius));
    setPrimitiveType(QQuick3DGeometry::PrimitiveType::Triangles);

    addAttribute(QQuick3DGeometry::Attribute::PositionSemantic,
                 0, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::NormalSemantic,
                 3 * sizeof(float), QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::IndexSemantic,
                 0, QQuick3DGeometry::Attribute::U16Type);

    update();
}

// --- PipeSphereGeometry ---

PipeSphereGeometry::PipeSphereGeometry(QQuick3DObject *parent)
    : QQuick3DGeometry(parent)
{
    updateGeometry();
}

void PipeSphereGeometry::setRadius(float radius)
{
    if (qFuzzyCompare(m_radius, radius))
        return;
    m_radius = radius;
    updateGeometry();
    emit radiusChanged();
}

void PipeSphereGeometry::setSides(int sides)
{
    if (m_sides == sides || sides < 4)
        return;
    m_sides = sides;
    updateGeometry();
    emit sidesChanged();
}

void PipeSphereGeometry::updateGeometry()
{
    clear();

    const int latSegments = m_sides / 2;
    const int lonSegments = m_sides;

    const int vertexCount = (latSegments + 1) * (lonSegments + 1);
    const int indexCount = latSegments * lonSegments * 6;

    const int stride = 6 * sizeof(float);

    QByteArray vertexData;
    vertexData.resize(vertexCount * stride);
    float *vp = reinterpret_cast<float *>(vertexData.data());

    QByteArray indexData;
    indexData.resize(indexCount * sizeof(quint16));
    quint16 *ip = reinterpret_cast<quint16 *>(indexData.data());

    int vi = 0;
    for (int lat = 0; lat <= latSegments; ++lat) {
        float theta = (float(lat) / latSegments) * M_PI;  // 0 to PI (pole to pole)
        float sinTheta = std::sin(theta);
        float cosTheta = std::cos(theta);

        for (int lon = 0; lon <= lonSegments; ++lon) {
            float phi = (float(lon) / lonSegments) * 2.0f * M_PI;  // 0 to 2PI
            float sinPhi = std::sin(phi);
            float cosPhi = std::cos(phi);

            float x = m_radius * sinTheta * cosPhi;
            float y = m_radius * cosTheta;
            float z = m_radius * sinTheta * sinPhi;

            float nx = sinTheta * cosPhi;
            float ny = cosTheta;
            float nz = sinTheta * sinPhi;

            int idx = vi * 6;
            vp[idx + 0] = x;
            vp[idx + 1] = y;
            vp[idx + 2] = z;
            vp[idx + 3] = nx;
            vp[idx + 4] = ny;
            vp[idx + 5] = nz;

            vi++;
        }
    }

    // Winding chosen for outward-facing normals
    int ti = 0;
    for (int lat = 0; lat < latSegments; ++lat) {
        for (int lon = 0; lon < lonSegments; ++lon) {
            int curr = lat * (lonSegments + 1) + lon;
            int next = curr + 1;
            int below = (lat + 1) * (lonSegments + 1) + lon;
            int belowNext = below + 1;

            ip[ti++] = curr;
            ip[ti++] = next;
            ip[ti++] = below;

            ip[ti++] = next;
            ip[ti++] = belowNext;
            ip[ti++] = below;
        }
    }

    setVertexData(vertexData);
    setIndexData(indexData);
    setStride(stride);
    setBounds(QVector3D(-m_radius, -m_radius, -m_radius),
              QVector3D(m_radius, m_radius, m_radius));
    setPrimitiveType(QQuick3DGeometry::PrimitiveType::Triangles);

    addAttribute(QQuick3DGeometry::Attribute::PositionSemantic,
                 0, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::NormalSemantic,
                 3 * sizeof(float), QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::IndexSemantic,
                 0, QQuick3DGeometry::Attribute::U16Type);

    update();
}
