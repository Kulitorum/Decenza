#pragma once

#include <QPointF>
#include <QVector>

// The earlier shot the live graph draws behind the running one: the last one, or the one to
// reproduce (ShotMerit).
enum class PriorShot { Previous, Best };

struct PriorShotCurves {
    QVector<QPointF> pressure;
    QVector<QPointF> flow;
    QVector<QPointF> weight;
};
