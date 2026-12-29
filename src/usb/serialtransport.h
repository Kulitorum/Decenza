#pragma once

#include "ble/de1transport.h"
#include "usb/serialstall.h"

#include <QElapsedTimer>
#include <QSet>
#include <QTimer>

#ifndef Q_OS_ANDROID
#include <QSerialPort>
#endif

/**
 * On Android, I/O goes through androidUsbSerial, because QSerialPort cannot
 * access USB serial devices there.
 *
 * Protocol summary (from Decaid firmware analysis):
 *   Host  -> DE1:  <LETTER>hexdata\n     (write)
 *   DE1   -> Host: [LETTER]hexdata\n     (notification/response)
 *   Subscribe:     <+LETTER>\n
 *   Unsubscribe:   <-LETTER>\n
 *
 * Endpoint mapping:
 *   UUID 0000A001 -> 'A', 0000A002 -> 'B', ..., 0000A013 -> 'S'
 *   Formula: letter = 'A' + (shortUuid - 0xA001)
 *
 * Serial config: 115200 baud, 8N1, no flow control, DTR=false, RTS=false.
 */
class SerialTransport : public DE1Transport {
    Q_OBJECT

public:
    explicit SerialTransport(const QString& portName, QObject* parent = nullptr);
    ~SerialTransport() override;

    void write(const QBluetoothUuid& uuid, const QByteArray& data) override;
    void read(const QBluetoothUuid& uuid) override;
    void subscribe(const QBluetoothUuid& uuid) override;
    void subscribeAll() override;
    void disconnect() override;
    bool isConnected() const override;
    QString transportName() const override { return QStringLiteral("USB-C"); }

    /** e.g. "COM3", "/dev/ttyACM0", or "android-usb". */
    QString portName() const;

    /** Set by USBManager after identification. */
    QString serialNumber() const;
    void setSerialNumber(const QString& sn);

    /** On Android the JNI connection must already be open (USBManager's probe opens it). */
    void open();

private slots:
#ifdef Q_OS_ANDROID
    void onAndroidReadTimer();
#else
    void onReadyRead();
    void onErrorOccurred(QSerialPort::SerialPortError error);
#endif

private:
    void processLine(const QString& line);
    void processBuffer();
    [[nodiscard]] bool sendCommand(const QString& command);
    virtual qint64 writeRaw(const QByteArray& data);

    static char uuidToLetter(const QBluetoothUuid& uuid);
    static QBluetoothUuid letterToUuid(char letter);
    static QByteArray hexStringToBytes(const QString& hex);
    static QString bytesToHexString(const QByteArray& data);

    QString m_portName;
    QString m_serialNumber;
    QByteArray m_buffer;
    bool m_connected = false;
    QSet<char> m_subscribed;

    // Stall detection for a port that is OPEN but silent: otherwise nothing logs,
    // because "Disconnected:" never fires while the port is open.
    //
    // Checked on WRITE, not on a timer. The write that keeps it fed is
    // BatteryManager's 60 s forced setUsbChargerOn (gated on transport-level
    // isConnected(), so it fires even if the DE1 never notifies); DE1Device has no
    // periodic write of its own once connected. If BatteryManager's cadence or gate
    // ever changes, re-check that this detector still gets fed.
    //
    // Diagnostic only, so a false positive costs one log line, where BleTransport's
    // zombie-link check costs a reconnect.
    //
    // The threshold is PROVISIONAL, double BleTransport's 30 s: the DE1's minimum
    // push cadence is unmeasured across machine phases (harden-de1-ble-reliability
    // tasks 5.2 / 8.5), and if the firmware stops pushing water level while asleep
    // a tighter threshold would warn on every sleep.
    static constexpr int INBOUND_STALE_MS = 60000;
    SerialStall::Detector m_stall{INBOUND_STALE_MS};
    QElapsedTimer m_clock;

#ifdef Q_OS_ANDROID
    QTimer m_readTimer;
#else
    QSerialPort* m_port = nullptr;
#endif
};
