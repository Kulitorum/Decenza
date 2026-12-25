#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantMap>

#include "ble/de1device.h"
#include "machine/models/machinemodel.h"

// One feature of the connected machine: what the machine last reported, and what the user asked
// of it. The values are the machine's own, read on connection and after each change; nothing is
// stored here. How a machine does it is in its model (machine/models/), so this names none.
class MachineFeature : public QObject {
    Q_OBJECT

public:
    // Its key in the shared snapshot, and its tag in the log.
    QString name() const { return m_name; }
    virtual bool available() const = 0;
    // Whether to show it. A machine may have to be asked if it can do it.
    virtual bool offered() const { return available(); }
    // Until everything sent has been read back.
    bool saving() const { return !m_expected.isEmpty(); }

    // For the screens and the MCP tools, where the feature has any. Only while offered.
    virtual QVariantMap snapshot() const { return {}; }
    // Empty if it was started, else why not. While saving() then is true, settled() follows.
    virtual QString execute(const QString& operation, const QVariantMap& arguments);
    // execute(), then done(): empty once the machine holds what was asked, else why not.
    void run(const QString& operation, const QVariantMap& arguments,
             std::function<void(const QString& refused)> done);
    // Reads what the machine changes by itself. A card calls this while it is on screen.
    void refresh();

signals:
    void changed();
    // The machine answered for everything sent. False: it holds something else, or did not answer.
    void settled(bool taken);

protected:
    MachineFeature(DE1Device* machine, const QString& name, QObject* parent);

    DE1Device& machine() const { return *m_machine; }
    // Why the user cannot start a procedure now: "asleep", "busy" or "heating". Else empty.
    QString blockedBy() const;
    void readAll();
    // refresh() after a command: what the machine answered before it does not count.
    void refreshAfterCommand();
    void send(const QList<RegisterWrite>& writes);
    void logInfo(const QString& text) const;
    void logWarning(const QString& text) const;
    static QString onOff(std::optional<bool> value);

    virtual QList<uint32_t> registers() const = 0;
    virtual QList<uint32_t> liveRegisters() const = 0;
    // Takes an answer, or no answer, into the state. False if the register is not this feature's.
    virtual bool take(uint32_t address, std::optional<uint32_t> value) = 0;
    virtual void forget() = 0;
    // The whole state in words, for the log.
    virtual QString describe() const = 0;
    // After each answer, for a feature that logs a change the machine made by itself.
    virtual void onTaken(uint32_t address) { Q_UNUSED(address); }
    virtual void onAllRead() {}

private:
    void onMachineChanged();
    void onAnswer(uint32_t address, std::optional<uint32_t> value);

    DE1Device* m_machine;
    QString m_name;
    QSet<uint32_t> m_reading;               // of readAll()
    QMap<uint32_t, uint32_t> m_expected;    // sent, not read back yet
    QSet<uint32_t> m_unanswered;            // firmware without them never answers
    bool m_taken = true;
};

// Feature is the model's interface for it, State the values that interface reads into.
template <class Feature, class State, const Feature* (MachineModel::*Get)() const>
class ReportedMachineFeature : public MachineFeature {
public:
    bool available() const final { return feature() != nullptr; }
    const State& state() const { return m_state; }

protected:
    using MachineFeature::MachineFeature;

    const Feature* feature() const { return (machine().model().*Get)(); }
    QList<uint32_t> registers() const final { return feature()->registers(); }
    QList<uint32_t> liveRegisters() const final { return feature()->liveRegisters(); }
    bool take(uint32_t address, std::optional<uint32_t> value) final {
        return feature()->read(address, value, m_state);
    }
    void forget() override { m_state = {}; }

private:
    State m_state;
};
