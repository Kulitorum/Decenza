#pragma once

#include <QObject>
#include <QBluetoothUuid>
#include <QByteArray>
#include <QList>
#include <QString>

/**
 * Abstract transport interface for DE1 communication: BleTransport
 * (QLowEnergyController) or SerialTransport (QSerialPort, USB-C).
 *
 * Both identify characteristics by QBluetoothUuid; SerialTransport maps them
 * to single-letter codes internally. The binary protocol is identical.
 */
class DE1Transport : public QObject {
    Q_OBJECT

public:
    explicit DE1Transport(QObject* parent = nullptr) : QObject(parent) {}
    ~DE1Transport() override = default;

    /** Implementations may queue writes (BLE) or send immediately (serial). */
    virtual void write(const QBluetoothUuid& uuid, const QByteArray& data) = 0;

    /**
     * Write data ahead of anything else this transport has waiting, for
     * time-critical operations like stop-at-weight (SAW) and ensureChargerOn
     * (app suspend). The BLE transport puts it at the FRONT of the shared
     * GATT queue.
     *
     * Urgency is position, not a bypass: an urgent write still waits for
     * whatever operation is currently outstanding, on this device or any
     * other, since nothing can preempt an in-flight GATT operation.
     * Does not clear the queue; callers that need to (SAW, sleep) do so first.
     */
    virtual void writeUrgent(const QBluetoothUuid& uuid, const QByteArray& data) {
        write(uuid, data);
    }

    /** Result arrives via dataReceived(). */
    virtual void read(const QBluetoothUuid& uuid) = 0;

    /** Value changes arrive via dataReceived(). */
    virtual void subscribe(const QBluetoothUuid& uuid) = 0;

    /** For a stream the machine cannot be used without: failing it ends the connection. */
    virtual void subscribeRequired(const QBluetoothUuid& uuid) { subscribe(uuid); }

    virtual void subscribeAll() = 0;

    /** Emits disconnected() when complete. */
    virtual void disconnect() = 0;

    /**
     * Returns the number dropped. Called before urgent operations (SAW stop,
     * sleep). A connect still being set up
     * keeps its setup. The count lets DE1Device skip invalidating its MMR
     * dedup cache when nothing was dropped (the cache is only at risk when a
     * queued write never reached the wire).
     */
    virtual qsizetype clearQueue() { return 0; }

    /**
     * Discard pending commands targeting any of the given characteristics and
     * return how many were dropped, so a superseded or failed operation can
     * withdraw its OWN remaining writes without touching unrelated work.
     *
     * A write already in flight is not withdrawn: it has landed or is being
     * retried.
     */
    virtual qsizetype discardQueued(const QList<QBluetoothUuid>&) { return 0; }

    virtual bool isConnected() const = 0;

    virtual QString transportName() const = 0;

signals:
    void connected();
    void disconnected();

    /** Notification or read response. */
    void dataReceived(const QBluetoothUuid& uuid, const QByteArray& data);

    /**
     * Carries the payload because only the device layer can decode what was
     * lost, and any device-layer cache recording "the DE1 now holds this value"
     * must be corrected: otherwise the next identical write is elided as
     * unchanged and the loss becomes permanent.
     */
    void writeAbandoned(const QBluetoothUuid& uuid, const QByteArray& data);

    void writeComplete(const QBluetoothUuid& uuid, const QByteArray& data);

    /**
     * Surfaced to the user as a modal (via BLEManager), so only for errors
     * that need user awareness or action.
     * Write-retry exhaustion goes to de1LinkFault instead: it marks a dead link
     * the reconnect ladder handles (#1423). Controller errors are excluded for
     * the same reason — a DE1 switched off, out of range, or dropped by the OS
     * under BLE contention — and "Connection error" tells the user nothing
     * they can act on (#1093, #1658).
     */
    void errorOccurred(const QString& message);

    /** Used at app exit to know when sleep commands have been sent. */
    void queueDrained();

    /**
     * Emitted on a DE1-link transport fault: a write that failed after all
     * retries ("write-failed"), a connection-class controller error on a link
     * that had connected ("controller-error"), the same error on an attempt
     * that never connected ("connect-failed" — also what a switched-off DE1
     * produces), or a connected link delivering no notifications
     * ("zombie-link"). A single transient write retry is not emitted: it is
     * normal on healthy hardware. Scale-agnostic; consumers decide what a
     * kind means.
     */
    void de1LinkFault(const QString& kind);
};
