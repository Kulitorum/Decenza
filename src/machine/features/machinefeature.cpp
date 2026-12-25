#include "machinefeature.h"

#include <utility>

#include "ble/de1logging.h"

MachineFeature::MachineFeature(DE1Device* machine, const QString& name, QObject* parent)
    : QObject(parent), m_machine(machine), m_name(name)
{
    // The model is forgotten on disconnect, so this covers the machine leaving as well.
    connect(machine, &DE1Device::machineModelChanged, this, &MachineFeature::onMachineChanged);
    connect(machine, &DE1Device::machineReady, this, &MachineFeature::readAll);
    connect(machine, &DE1Device::registerRead, this,
            [this](uint32_t address, uint32_t value) { onAnswer(address, value); });
    connect(machine, &DE1Device::registerReadFailed, this,
            [this](uint32_t address) { onAnswer(address, std::nullopt); });
    // For blockedBy().
    connect(machine, &DE1Device::stateChanged, this, &MachineFeature::changed);
    connect(machine, &DE1Device::subStateChanged, this, &MachineFeature::changed);
}

void MachineFeature::logInfo(const QString& text) const { DE1_INFO_STDERR_DYN(m_name, text); }
void MachineFeature::logWarning(const QString& text) const { DE1_WARN_STDERR_DYN(m_name, text); }

QString MachineFeature::onOff(std::optional<bool> value)
{
    if (!value) return QStringLiteral("unknown");
    return *value ? QStringLiteral("on") : QStringLiteral("off");
}

QString MachineFeature::execute(const QString&, const QVariantMap&)
{
    return QStringLiteral("unsupportedOperation");
}

void MachineFeature::run(const QString& operation, const QVariantMap& arguments,
                         std::function<void(const QString& refused)> done)
{
    const QString refused = execute(operation, arguments);
    if (!refused.isEmpty())
        logWarning(QStringLiteral("The app did not do \"%1\": %2").arg(operation, refused));
    if (!refused.isEmpty() || !saving()) {
        done(refused);
        return;
    }
    connect(this, &MachineFeature::settled, this, [finish = std::move(done)](bool taken) {
        finish(taken ? QString() : QStringLiteral("notTaken"));
    }, Qt::SingleShotConnection);
}

QString MachineFeature::blockedBy() const
{
    switch (m_machine->state()) {
    case DE1::State::Sleep:
    case DE1::State::GoingToSleep: return QStringLiteral("asleep");
    case DE1::State::Idle:
    case DE1::State::SchedIdle: break;
    default: return QStringLiteral("busy");
    }
    const DE1::SubState subState = m_machine->subState();
    return subState == DE1::SubState::Heating || subState == DE1::SubState::FinalHeating
        ? QStringLiteral("heating") : QString();
}

void MachineFeature::readAll()
{
    if (!available()) return;
    m_unanswered.clear();
    const QList<uint32_t> addresses = registers();
    m_reading = QSet<uint32_t>(addresses.cbegin(), addresses.cend());
    for (uint32_t address : addresses) m_machine->readRegister(address, m_name);
}

void MachineFeature::refresh()
{
    if (!available()) return;
    const QList<uint32_t> addresses = liveRegisters();
    for (uint32_t address : addresses)
        if (!m_unanswered.contains(address)) m_machine->readRegister(address, m_name);
}

void MachineFeature::refreshAfterCommand()
{
    const QList<uint32_t> addresses = liveRegisters();
    for (uint32_t address : addresses) m_machine->readRegisterAgain(address, m_name);
}

void MachineFeature::send(const QList<RegisterWrite>& writes)
{
    for (const RegisterWrite& write : writes) {
        if (write.kind == RegisterWrite::Kept) m_expected.insert(write.address, write.value);
        m_machine->writeRegister(write, m_name);
    }
    emit changed();
}

void MachineFeature::onMachineChanged()
{
    m_reading.clear();
    m_unanswered.clear();
    m_taken = true;
    const bool wasSaving = saving();
    m_expected.clear();
    forget();
    emit changed();
    if (wasSaving) emit settled(false);
}

void MachineFeature::onAnswer(uint32_t address, std::optional<uint32_t> value)
{
    if (!available() || !take(address, value)) return;
    onTaken(address);

    // The device has already logged the failed read, or the value that was not taken.
    const bool first = m_reading.remove(address);
    if (first && !value) m_unanswered.insert(address);
    const bool lastRead = first && m_reading.isEmpty();
    bool lastSaved = false;
    if (const auto expected = m_expected.constFind(address); expected != m_expected.constEnd()) {
        if (value != *expected) m_taken = false;
        m_expected.erase(expected);
        lastSaved = m_expected.isEmpty();
    }

    if (lastRead || lastSaved)
        logInfo(QStringLiteral("The machine holds: %1").arg(describe()));
    emit changed();
    if (lastRead) onAllRead();
    if (lastSaved) emit settled(std::exchange(m_taken, true));
}
