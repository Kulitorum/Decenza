#pragma once

#include "ble/de1transport.h"
#include "ble/protocol/de1characteristics.h"
#include <QBluetoothUuid>
#include <QByteArray>
#include <QList>
#include <QPair>
#include <QtEndian>

// Mock transport that captures BLE writes instead of sending them. Shared
// across the BLE-facing test suite: tst_shotsettings (wire format),
// tst_profileupload (frame-ACK verification), tst_profilemanager (upload
// retry state machine), tst_mcptools_* (MCP tool integration). Tests that
// need to simulate ACKs can either call ackAllWritesInOrder() or emit
// writeComplete() directly.

class MockTransport : public DE1Transport {
    Q_OBJECT
public:
    explicit MockTransport(QObject* parent = nullptr) : DE1Transport(parent) {}

    // Captured writes; urgent ones also land in urgentWrites.
    QList<QPair<QBluetoothUuid, QByteArray>> writes;
    QList<QPair<QBluetoothUuid, QByteArray>> urgentWrites;
    // Captured reads, in submission order.
    QList<QBluetoothUuid> reads;

    // Captured subscribe() calls. Firmware update uses on-demand A009
    // subscription (not always-on) — tests verify subscribe/unsubscribe
    // timing by looking at this list.
    QList<QBluetoothUuid> subscribes;
    QList<QBluetoothUuid> requiredSubscribes;

    // Simulated connection state. Default true so tests that never touch it
    // behave as if the transport is always up (existing behaviour). Tests
    // that exercise disconnect/reconnect flip it via setConnectedSim(), which
    // also emits the matching DE1Transport::connected/disconnected signal.
    bool m_connected = true;

    // Simulated queue depth for clearQueue() accounting. Tests that
    // exercise the "queue drop → MMR cache invalidated" path bump this
    // before calling clearCommandQueue(); the default of 0 models an
    // idle transport where clearQueue is a no-op drop.
    qsizetype pendingQueueSize = 0;

    // DE1Transport interface
    void write(const QBluetoothUuid& uuid, const QByteArray& data) override {
        writes.append({uuid, data});
    }
    void writeUrgent(const QBluetoothUuid& uuid, const QByteArray& data) override {
        urgentWrites.append({uuid, data});
        write(uuid, data);
    }
    // Recorded, not answered: a read on the real transport queues behind the
    // write and comes back as dataReceived() later, which tests drive by hand.
    void read(const QBluetoothUuid& uuid) override { reads.append(uuid); }
    void subscribe(const QBluetoothUuid& uuid) override { subscribes.append(uuid); }
    void subscribeRequired(const QBluetoothUuid& uuid) override { requiredSubscribes.append(uuid); }
    void subscribeAll() override {}
    void disconnect() override {
        if (m_connected) {
            m_connected = false;
            emit disconnected();
        }
    }
    qsizetype clearQueue() override {
        const qsizetype dropped = pendingQueueSize;
        pendingQueueSize = 0;
        return dropped;
    }

    // Simulated pending-queue CONTENTS, for discardQueued() — the selective
    // counterpart to pendingQueueSize above. Tests seed it with the
    // characteristics they want to model as still queued; discardQueued()
    // removes the matching entries and reports how many went, which is what
    // BleTransport does with its real queue.
    QList<QBluetoothUuid> pendingQueued;

    // Every discardQueued() call's argument, in order, so a test can assert
    // that a caller asked for the right characteristics even when nothing was
    // queued to drop.
    QList<QList<QBluetoothUuid>> discardQueuedCalls;

    // `writes` and `pendingQueued` are independent by construction, so a test
    // asserting only the latter is blind to WHEN the discard happened. Recording
    // the write count at each discard makes an ordering claim assertable.
    QList<qsizetype> writeCountAtDiscard;

    qsizetype discardQueued(const QList<QBluetoothUuid>& uuids) override {
        discardQueuedCalls.append(uuids);
        writeCountAtDiscard.append(writes.size());
        qsizetype dropped = 0;
        for (qsizetype i = pendingQueued.size() - 1; i >= 0; --i) {
            if (uuids.contains(pendingQueued.at(i))) {
                pendingQueued.removeAt(i);
                ++dropped;
            }
        }
        return dropped;
    }
    bool isConnected() const override { return m_connected; }
    QString transportName() const override { return QStringLiteral("Mock"); }

    // Test helpers
    QByteArray lastWriteData() const { return writes.isEmpty() ? QByteArray() : writes.last().second; }
    void clearWrites() { writes.clear(); urgentWrites.clear(); }

    // Flip simulated connection state and emit the matching transport signal.
    // Used by tests that verify behaviour across a disconnect/reconnect cycle.
    void setConnectedSim(bool newState) {
        if (m_connected == newState) return;
        if (newState) {
            emitConnectedSim();
        } else {
            m_connected = false;
            emit disconnected();
        }
    }

    // Announce the connect on a link that is ALREADY carrying writes. The DE1's
    // characteristics register before its ready marker fires, so isConnected()
    // is true for the last stretch of a connect; setConnectedSim() cannot reach
    // that window because it returns early when the state is unchanged.
    void emitConnectedSim() {
        m_connected = true;
        emit connected();
    }

    // Payloads written to one characteristic, in order. Tests assert on the
    // whole sequence because a duplicated or suppressed write is the defect
    // they exist for, and only the sequence shows it.
    QList<QByteArray> writesFor(const QBluetoothUuid& uuid) const {
        QList<QByteArray> payloads;
        for (const auto& w : writes)
            if (w.first == uuid) payloads.append(w.second);
        return payloads;
    }

    // Address and value of every register write, in order.
    QList<std::pair<uint32_t, uint32_t>> registerWrites() const {
        QList<std::pair<uint32_t, uint32_t>> out;
        for (const QByteArray& data : writesFor(DE1::Characteristic::WRITE_TO_MMR))
            out.append({qFromBigEndian<uint32_t>(data.constData()) & 0xFFFFFF,
                        qFromLittleEndian<uint32_t>(data.constData() + 4)});
        return out;
    }
    // The values written to one register since the last call. Clears every captured write.
    QList<uint32_t> takeRegisterValues(uint32_t address) {
        QList<uint32_t> values;
        for (const auto& [target, value] : registerWrites())
            if (target == address) values.append(value);
        clearWrites();
        return values;
    }

    // The machine's answer to a register read: length, big-endian address, little-endian value.
    static QByteArray registerReply(uint32_t address, uint32_t value) {
        QByteArray reply(20, 0);
        reply[1] = static_cast<char>(address >> 16);
        reply[2] = static_cast<char>(address >> 8);
        reply[3] = static_cast<char>(address);
        qToLittleEndian(value, reply.data() + 4);
        return reply;
    }
    void answerRegister(uint32_t address, uint32_t value) {
        emit dataReceived(DE1::Characteristic::READ_FROM_MMR, registerReply(address, value));
    }

    // Simulate the BLE stack ACKing every captured write in order, mirroring
    // what BleTransport::onCharacteristicWritten does on the real device.
    // Tests that need to simulate dropped, reordered, or partial ACKs should
    // emit writeComplete() directly instead.
    void ackAllWritesInOrder() {
        for (const auto& w : writes) {
            emit writeComplete(w.first, w.second);
        }
    }
};
