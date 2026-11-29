#pragma once

#include "ble/transport/scalebletransport.h"

#include <QByteArray>
#include <QList>

// A connected ScaleBleTransport that records what a driver writes, so tests assert
// the transmitted bytes rather than re-deriving them.
class MockScaleBleTransport : public ScaleBleTransport {
public:
    void connectToDevice(const QString&, const QString&) override {}
    void disconnectFromDevice() override { ++m_disconnects; }
    void discoverServices() override {}
    void discoverCharacteristics(const QBluetoothUuid&) override {}
    void enableNotifications(const QBluetoothUuid&, const QBluetoothUuid&) override {}
    void writeCharacteristic(const QBluetoothUuid&, const QBluetoothUuid&,
                             const QByteArray& value, WriteType = WriteType::WithResponse) override {
        m_writes.append(value);
    }
    void readCharacteristic(const QBluetoothUuid&, const QBluetoothUuid&) override {}
    bool isConnected() const override { return true; }

    QList<QByteArray> m_writes;
    int m_disconnects = 0;
};
