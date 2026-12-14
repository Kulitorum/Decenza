#pragma once

#include "scaletypeids.h"  // enum class ScaleType + ScaleTypeIds helpers
#include "../refractometers/refractometermodel.h"
#include "../protocol/de1characteristics.h"

#include <QObject>
#include <QBluetoothDeviceInfo>
#include <memory>

class ScaleDevice;

class ScaleFactory {
public:
    static ScaleType detectScaleType(const QBluetoothDeviceInfo& device);

    static std::unique_ptr<ScaleDevice> createScale(const QBluetoothDeviceInfo& device, QObject* parent = nullptr);

    // Create scale with explicit type (for direct connect without device name)
    static std::unique_ptr<ScaleDevice> createScale(const QBluetoothDeviceInfo& device, const QString& typeName, QObject* parent = nullptr);

    static bool isKnownScale(const QBluetoothDeviceInfo& device);

    static QString scaleTypeName(ScaleType type);

    // Mirrors ScaleDevice::type(), e.g. "decent".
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
        // neither "difluid" nor "microbalance". It comes from Beanconqueror's
        // DifluidMicrobalanceTi ("microbalance ti", "mb ti") and is unconfirmed
        // against hardware: no doc records the Ti's actual advertised name.
        return name.contains(QLatin1String("difluid")) ||
               name.contains(QLatin1String("microbalance")) ||
               name.contains(QLatin1String("mb ti"));
    }

    // A Dot whose name lacks "timemore". "dot" alone is too loose to claim a
    // device, so it must also advertise the service; the pair is the match rule
    // Sofronio/decaid-timemore-dot verified on hardware.
    static bool isTimemoreDot(const QString& name, const QList<QBluetoothUuid>& advertisedServices) {
        return name.contains(QLatin1String("dot")) &&
               advertisedServices.contains(Scale::Generic::SERVICE);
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
