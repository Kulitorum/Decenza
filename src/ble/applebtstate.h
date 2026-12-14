#pragma once

#include <QObject>

// Backs BLEManager::isBluetoothAvailable() on both Apple platforms. iOS has no
// QBluetoothLocalDevice (QTBUG-152204), so CBCentralManager is the only source there, and using
// it on macOS too gives one path that also reports a denied Bluetooth permission.
// (Qt 6.12's macOS hostMode() does read the controller's power state,
// qtconnectivity/src/bluetooth/qbluetoothlocaldevice_macos.mm:435-447.)
//
// This header compiles on every platform; applebtstate.mm is built only on
// APPLE targets (CMakeLists.txt), and blemanager.h guards its forward
// declaration to match.
class AppleBtState : public QObject {
    Q_OBJECT
public:
    explicit AppleBtState(QObject* parent = nullptr);
    ~AppleBtState() override;

    // True for PoweredOff, Unauthorized or Unsupported. False while Unknown,
    // so the banner does not flash before the delegate first fires.
    bool isUnavailable() const;

signals:
    void stateChanged();

private:
    void* m_observer = nullptr;  // DecenzaBtStateObserver* (Obj-C, type-erased)
};
