#pragma once

#include <QPointF>
#include <QtGlobal>
#include <QVector>

#include <cmath>

// Bounds and numeric rules for SteamDataModel's replacement and append paths.
namespace SteamGraphValidation {
constexpr qsizetype MaximumSamples = 6000;
constexpr qsizetype MaximumGoalPoints = 16;
constexpr qint64 MaximumExactJsonInteger = 9007199254740991LL;

inline bool curve(const QVector<QPointF>& points, qsizetype maximum)
{
    if (points.size() > maximum)
        return false;
    double previousX = -1.0;
    for (const QPointF& point : points) {
        if (!std::isfinite(point.x()) || !std::isfinite(point.y())
            || point.x() < 0.0 || point.x() < previousX)
            return false;
        previousX = point.x();
    }
    return true;
}

inline bool samples(double rawTime, const QVector<QPointF>& pressure,
                    const QVector<QPointF>& flow, const QVector<QPointF>& temperature)
{
    if (!std::isfinite(rawTime) || rawTime < 0.0)
        return false;
    if (pressure.size() != flow.size() || pressure.size() != temperature.size())
        return false;
    for (qsizetype i = 0; i < pressure.size(); ++i) {
        if (pressure.at(i).x() != flow.at(i).x()
            || pressure.at(i).x() != temperature.at(i).x())
            return false;
    }
    return pressure.isEmpty() || rawTime >= pressure.constLast().x();
}
} // namespace SteamGraphValidation
