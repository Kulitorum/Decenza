#include "temperaturedisplay.h"

#include <QtGlobal>
#include <cmath>

namespace {

// 88 → "88", 88.5 → "88.5".
QString num(double v) {
    QString s = QString::number(std::round(v * 10.0) / 10.0, 'f', 1);
    if (s.endsWith(QLatin1String(".0")))
        s.chop(2);
    return s;
}

QString deltaTag(double delta) {
    const QString sign = delta < 0 ? QStringLiteral("-") : QStringLiteral("+");
    return sign + num(std::fabs(delta)) + QStringLiteral("°");
}

const QString kListSep = QStringLiteral(" · ");   // SPACED: a comma reads as a decimal point, a tight "·" or slash as a decimal or fraction
const QString kEllip   = QStringLiteral("…");

} // namespace

namespace TemperatureDisplay {

double cToDisplay(double celsius, bool fahrenheit) {
    return fahrenheit ? (celsius * 9.0 / 5.0 + 32.0) : celsius;
}

double displayToC(double display, bool fahrenheit) {
    return fahrenheit ? ((display - 32.0) * 5.0 / 9.0) : display;
}

double cDeltaToDisplay(double deltaCelsius, bool fahrenheit) {
    return fahrenheit ? (deltaCelsius * 9.0 / 5.0) : deltaCelsius;
}

double displayToCDelta(double deltaDisplay, bool fahrenheit) {
    return fahrenheit ? (deltaDisplay * 5.0 / 9.0) : deltaDisplay;
}

QString unitSuffix(bool fahrenheit) {
    return fahrenheit ? QStringLiteral("°F") : QStringLiteral("°C");
}

QString format(const QVector<double>& stepTemps, double anchorTemp,
               bool hasOverride, double overrideTemp, bool fahrenheit,
               double baselineShiftC) {
    const auto disp = [fahrenheit](double c) { return cToDisplay(c, fahrenheit); };
    // anchorTemp is NOT shifted: it is already the baseline value.
    const auto dispBase = [fahrenheit, baselineShiftC](double c) { return cToDisplay(c + baselineShiftC, fahrenheit); };
    const auto dispDelta = [fahrenheit](double d) { return cDeltaToDisplay(d, fahrenheit); };
    const QString suffix = unitSuffix(fahrenheit);

    const double delta = hasOverride ? (overrideTemp - anchorTemp) : 0.0;
    const QString tag = (hasOverride && std::fabs(delta) >= 0.05)
        ? QStringLiteral(" ") + deltaTag(dispDelta(delta)) : QString();

    if (stepTemps.isEmpty())
        return num(disp(anchorTemp)) + suffix + tag;

    QVector<double> distinct;
    for (double t : stepTemps) {
        bool found = false;
        for (double s : distinct) {
            if (std::fabs(s - t) < 0.05) { found = true; break; }
        }
        if (!found)
            distinct.append(t);
    }

    QString base;
    if (distinct.size() <= 1)
        base = num(dispBase(stepTemps.first())) + suffix;
    else if (distinct.size() == 2)
        base = num(dispBase(distinct[0])) + kListSep + num(dispBase(distinct[1])) + suffix;
    else
        base = num(dispBase(stepTemps.first())) + kEllip + num(dispBase(stepTemps.last())) + suffix;
    return base + tag;
}

QString formatForSteps(const QVariantList& stepTemps, double anchorTemp,
                       bool hasOverride, double overrideTemp, bool fahrenheit,
                       double baselineShiftC) {
    QVector<double> positiveTemps;
    positiveTemps.reserve(stepTemps.size());
    for (const QVariant& value : stepTemps) {
        const double temperature = value.toDouble();
        if (std::isfinite(temperature) && temperature > 0.0)
            positiveTemps.append(temperature);
    }
    return format(positiveTemps, anchorTemp, hasOverride, overrideTemp,
                  fahrenheit, baselineShiftC);
}

} // namespace TemperatureDisplay

double TemperatureDisplayBridge::cToDisplay(double celsius, bool fahrenheit) const {
    return TemperatureDisplay::cToDisplay(celsius, fahrenheit);
}

double TemperatureDisplayBridge::displayToC(double display, bool fahrenheit) const {
    return TemperatureDisplay::displayToC(display, fahrenheit);
}

double TemperatureDisplayBridge::cDeltaToDisplay(double deltaCelsius, bool fahrenheit) const {
    return TemperatureDisplay::cDeltaToDisplay(deltaCelsius, fahrenheit);
}

double TemperatureDisplayBridge::displayToCDelta(double deltaDisplay, bool fahrenheit) const {
    return TemperatureDisplay::displayToCDelta(deltaDisplay, fahrenheit);
}

QString TemperatureDisplayBridge::unitSuffix(bool fahrenheit) const {
    return TemperatureDisplay::unitSuffix(fahrenheit);
}

QString TemperatureDisplayBridge::formatForSteps(const QVariantList& stepTemps, double anchorTemp,
    bool hasOverride, double overrideTemp, bool fahrenheit, double baselineShiftC) const
{
    return TemperatureDisplay::formatForSteps(stepTemps, anchorTemp, hasOverride,
        overrideTemp, fahrenheit, baselineShiftC);
}
