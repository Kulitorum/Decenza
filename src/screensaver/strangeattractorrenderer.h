#pragma once

#include <QQuickPaintedItem>
#include <QImage>
#include <QTimer>
#include <QVector>
#include <QColor>
#include <QRandomGenerator>
#include <QMutex>
#include <QtQmlIntegration/qqmlintegration.h>

enum class AttractorType {
    Lorenz,
    Thomas,
    Aizawa,
    Halvorsen,
    Dadras,
    Chen,
    Rossler,
    Sprott,
    NumTypes
};

enum class ColormapType {
    Inferno,
    Viridis,
    Magma,
    Plasma,
    NumTypes
};

class StrangeAttractorRenderer : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    Q_PROPERTY(int pointsPerFrame READ pointsPerFrame WRITE setPointsPerFrame NOTIFY pointsPerFrameChanged)
    Q_PROPERTY(QString attractorName READ attractorName NOTIFY attractorNameChanged)

public:
    explicit StrangeAttractorRenderer(QQuickItem* parent = nullptr);
    ~StrangeAttractorRenderer() override;

    void paint(QPainter* painter) override;

    bool running() const { return m_running; }
    void setRunning(bool running);

    int pointsPerFrame() const { return m_pointsPerFrame; }
    void setPointsPerFrame(int points);

    QString attractorName() const;

    Q_INVOKABLE void reset();
    Q_INVOKABLE void randomize();

signals:
    void runningChanged();
    void pointsPerFrameChanged();
    void attractorNameChanged();

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private slots:
    void onRenderTick();

private:
    void initializeAttractor();
    void initializeColormap();
    void resizeBuffer();
    void updateImage();

    void stepLorenz(double& x, double& y, double& z, double dt);
    void stepThomas(double& x, double& y, double& z, double dt);
    void stepAizawa(double& x, double& y, double& z, double dt);
    void stepHalvorsen(double& x, double& y, double& z, double dt);
    void stepDadras(double& x, double& y, double& z, double dt);
    void stepChen(double& x, double& y, double& z, double dt);
    void stepRossler(double& x, double& y, double& z, double dt);
    void stepSprott(double& x, double& y, double& z, double dt);

private:
    bool m_running = false;
    int m_pointsPerFrame = 500;

    // Attractor state
    AttractorType m_attractorType = AttractorType::Lorenz;
    ColormapType m_colormapType = ColormapType::Inferno;
    double m_x = 0.1, m_y = 0.0, m_z = 0.0;
    double m_dt = 0.005;

    // Projection parameters (fixed camera)
    double m_scale = 1.0;
    double m_rotateX = 0.0;  // radians
    double m_rotateY = 0.0;  // radians

    // Density buffer
    int m_bufferWidth = 0;
    int m_bufferHeight = 0;
    QVector<float> m_density;
    float m_maxDensity = 0.0f;

    QVector<QRgb> m_colormap;

    // Double-buffered output images (prevents race between render thread and main thread)
    QImage m_frontBuffer;  // Read by paint() on render thread
    QImage m_backBuffer;   // Written by updateImage() on main thread
    mutable QMutex m_imageMutex;  // Protects buffer swap

    QTimer* m_timer = nullptr;
    int m_frameCount = 0;
    int m_updateImageEvery = 5;

    QRandomGenerator m_rng;

    // Warmup phase finds the bounding box for centering
    bool m_warmupPhase = true;
    int m_warmupPoints = 0;
    static constexpr int WARMUP_COUNT = 5000;
    double m_boundsMinX = 0.0, m_boundsMaxX = 0.0;
    double m_boundsMinY = 0.0, m_boundsMaxY = 0.0;
    double m_centerX = 0.0, m_centerY = 0.0;

    // Smoothed max density for gradual color scaling transitions
    float m_displayMaxDensity = 0.0f;
};
