#pragma once

#include "scaletypeids.h"  // enum class ScaleType + ScaleTypeIds helpers
#include "../refractometers/refractometermodel.h"

#include <QObject>
#include <QBluetoothDeviceInfo>
#include <memory>

class ScaleDevice;

class ScaleFactory {
public:
    // Detect scale type from BLE device info
    static ScaleType detectScaleType(const QBluetoothDeviceInfo& device);

    // Create appropriate scale instance (auto-detect type from device name)
    static std::unique_ptr<ScaleDevice> createScale(const QBluetoothDeviceInfo& device, QObject* parent = nullptr);

    // Create scale with explicit type (for direct connect without device name)
    static std::unique_ptr<ScaleDevice> createScale(const QBluetoothDeviceInfo& device, const QString& typeName, QObject* parent = nullptr);

    // Check if a device is a known scale
    static bool isKnownScale(const QBluetoothDeviceInfo& device);

    // Get human-readable name for scale type
    static QString scaleTypeName(ScaleType type);

    // Canonical type-id for a scale type (mirrors ScaleDevice::type(), e.g. "decent").
    static QString scaleTypeId(ScaleType type);

    // Normalize any legacy display-name or id string to the canonical type-id.
    static QString normalizeScaleTypeId(const QString& typeOrName);

    // Resolve any type string (type() lowercase or scaleTypeName() display name) to ScaleType enum
    static ScaleType resolveScaleType(const QString& name);

    // Inline and public so a test can assert the refractometer exclusions without
    // linking ScaleFactory and every scale driver. Callers lowercase `name` first.
    static bool isDifluidScale(const QString& name) {
        // DiFluid refractometers advertise "difluid" too.
        if (isRefractometerName(name))
            return false;
        // "mb ti" is a short form the Microbalance Ti may advertise under, carrying
        // neither "difluid" nor "microbalance". Beanconqueror's DifluidMicrobalanceTi
        // matches "microbalance ti" and "mb ti", which is where this string comes from
        // — neither DiFluid's docs nor ours records the Ti's actual advertised name, so
        // it is unconfirmed against hardware. A Ti advertising the long form already
        // matched via "microbalance"; this only adds the short one.
        return name.contains(QLatin1String("difluid")) ||
               name.contains(QLatin1String("microbalance")) ||
               name.contains(QLatin1String("mb ti"));
    }

private:
    // Device name patterns for detection
    static bool isDecentScale(const QString& name);
    static bool isAcaiaScale(const QString& name);
    static bool isAcaiaPyxis(const QString& name);
    static bool isFelicitaScale(const QString& name);
    static bool isSkaleScale(const QString& name);
    static bool isHiroiaJimmy(const QString& name);
    static bool isBookooScale(const QString& name);
    static bool isSmartChefScale(const QString& name);
    static bool isEurekaPrecisa(const QString& name);
    static bool isSoloBarista(const QString& name);
    static bool isAtomheartEclair(const QString& name);
    static bool isVariaAku(const QString& name);
    static bool isTimemoreScale(const QString& name);
};
