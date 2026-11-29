#pragma once

#include <QString>

// Which DiFluid refractometer an advertised (or saved) name belongs to. The one
// classifier: the driver factory, BLE discovery, scale detection and the UI all ask
// it, so a new model is one edit here.
enum class RefractometerModel { None, R1, R2, RS };

inline RefractometerModel refractometerModelForName(const QString& name) {
    if (name.startsWith(QLatin1String("DFT_TDJ"), Qt::CaseInsensitive)) return RefractometerModel::R1;
    if (name.startsWith(QLatin1String("DiFluid RS"), Qt::CaseInsensitive)) return RefractometerModel::RS;
    // "R2 Extract", "DiFluid R2". Plain "difluid" is the Microbalance scale.
    const QString lower = name.toLower();
    if (lower.contains(QLatin1String("r2 extract")) || lower.contains(QLatin1String("r2extract"))
        || (lower.contains(QLatin1String("difluid")) && lower.contains(QLatin1String("r2"))))
        return RefractometerModel::R2;
    return RefractometerModel::None;
}

inline bool isRefractometerName(const QString& name) {
    return refractometerModelForName(name) != RefractometerModel::None;
}

// The form QML compares against: "r1", "r2", "rs", or empty.
inline QString refractometerModelId(RefractometerModel model) {
    switch (model) {
    case RefractometerModel::R1: return QStringLiteral("r1");
    case RefractometerModel::R2: return QStringLiteral("r2");
    case RefractometerModel::RS: return QStringLiteral("rs");
    case RefractometerModel::None: break;
    }
    return {};
}
