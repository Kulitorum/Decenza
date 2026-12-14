#pragma once

// QBluetoothAddress explicitly: qbluetoothdeviceinfo.h only forward-declares it.
#include <QBluetoothAddress>
#include <QBluetoothDeviceInfo>
#include <QString>

// Canonical identity for a discovered BLE device — the string persisted as a
// saved scale / DE1 / refractometer address. Do not hand-copy the expression.
//
// The check is at RUNTIME, on whether the backend gave us a MAC — not
// `#ifdef Q_OS_IOS`: macOS is CoreBluetooth too, which never exposes MAC
// addresses, so `address()` is the null "00:00:00:00:00:00" for every device.
inline QString getDeviceIdentifier(const QBluetoothDeviceInfo& device) {
    return device.address().isNull() ? device.deviceUuid().toString()
                                     : device.address().toString();
}

// Must derive the device's side through getDeviceIdentifier so the two stay in
// lockstep. A null-address identifier persisted by an older macOS build is
// deliberately NOT special-cased: it matches no device, so the user re-scans.
inline bool deviceIdentifiersMatch(const QBluetoothDeviceInfo& device, const QString& identifier) {
    if (identifier.isEmpty()) return false;
    return getDeviceIdentifier(device).compare(identifier, Qt::CaseInsensitive) == 0;
}
