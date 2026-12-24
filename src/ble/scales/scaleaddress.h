#pragma once

#include "scaletypeids.h"

#include <QString>

// What a saved scale address says about how its scale is reached. A Bluetooth address is the
// bare MAC or UUID; every other kind carries a prefix.
namespace ScaleAddress {

enum class Kind { None, Bluetooth, Wifi, Usb, Machine, Simulated };

// One fixed address each, so the scale can stay the selected one while it is away.
inline const QString kUsb = QStringLiteral("usb:decent");
inline const QString kMachine = QStringLiteral("machine:scale");
inline const QString kSimulated = QStringLiteral("sim:00:00:00:00:00:00");

inline const QString kWifiPrefix = QStringLiteral("wifi:");

inline Kind kind(const QString& address)
{
    if (address.isEmpty()) return Kind::None;
    if (address.startsWith(kWifiPrefix, Qt::CaseInsensitive)) return Kind::Wifi;
    if (address.startsWith(QLatin1String("usb:"), Qt::CaseInsensitive)) return Kind::Usb;
    if (address.startsWith(QLatin1String("machine:"), Qt::CaseInsensitive)) return Kind::Machine;
    if (address.startsWith(QLatin1String("sim:"), Qt::CaseInsensitive)) return Kind::Simulated;
    return Kind::Bluetooth;
}

inline bool isWifi(const QString& address) { return kind(address) == Kind::Wifi; }

// Whether there is anything to dial. A USB scale and a machine's own arrive by themselves,
// and the simulator's is not a device.
inline bool isDialable(const QString& address)
{
    const Kind k = kind(address);
    return k == Kind::Bluetooth || k == Kind::Wifi;
}

inline QString forWifiHost(const QString& hostname) { return kWifiPrefix + hostname; }

// Empty for any other kind.
inline QString wifiHost(const QString& address)
{
    return isWifi(address) ? address.mid(kWifiPrefix.size()) : QString();
}

}  // namespace ScaleAddress
