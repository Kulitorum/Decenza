#include "cupwarmer.h"

#include <utility>

namespace {

QString faultName(CupWarmerState::Fault fault)
{
    switch (fault) {
    case CupWarmerState::Fault::None: return QStringLiteral("none");
    case CupWarmerState::Fault::Sensor: return QStringLiteral("sensor");
    case CupWarmerState::Fault::Overheating: return QStringLiteral("overheating");
    case CupWarmerState::Fault::Unknown: break;
    }
    return QStringLiteral("unknown");
}

} // namespace

CupWarmer::CupWarmer(DE1Device* machine, QObject* parent)
    : ReportedMachineFeature(machine, QStringLiteral("cupWarmer"), parent)
{
}

int CupWarmer::targetC() const
{
    const int held = state().targetC.value_or(0);
    return held > 0 ? held : kProposedC;
}

std::optional<qint64> CupWarmer::plateReadSecondsAgo() const
{
    if (!m_plateReadAt.isValid()) return std::nullopt;
    return m_plateReadAt.secsTo(QDateTime::currentDateTimeUtc());
}

QVariantMap CupWarmer::snapshot() const
{
    QVariantMap map{
        {QStringLiteral("targetC"), targetC()},
        {QStringLiteral("minC"), kMinC},
        {QStringLiteral("maxC"), kMaxC},
        {QStringLiteral("maxLeadMinutes"), kMaxLeadMinutes},
        {QStringLiteral("leadMinutes"), state().warmAheadMinutes.value_or(0)},
    };
    if (state().on) map.insert(QStringLiteral("on"), *state().on);
    if (state().plateC) map.insert(QStringLiteral("plateC"), *state().plateC);
    if (state().fault) map.insert(QStringLiteral("fault"), faultName(*state().fault));
    if (state().warmAhead) map.insert(QStringLiteral("warmAhead"), *state().warmAhead);
    if (state().warmingAhead) map.insert(QStringLiteral("warmingAhead"), *state().warmingAhead);
    return map;
}

QString CupWarmer::execute(const QString& operation, const QVariantMap& arguments)
{
    if (!available()) return QStringLiteral("unavailable");

    if (operation == QLatin1String("switch")) {
        const bool on = arguments.value(QStringLiteral("on")).toBool();
        logInfo(on ? QStringLiteral("Switching on at %1 C").arg(targetC())
                   : QStringLiteral("Switching off"));
        // Never on without a target the user has seen.
        if (on) send({feature()->target(targetC()), feature()->switchTo(true)});
        else send({feature()->switchTo(false)});
        return {};
    }
    if (operation == QLatin1String("target")) {
        const int celsius = qBound(kMinC, qRound(arguments.value(QStringLiteral("celsius")).toDouble()), kMaxC);
        logInfo(QStringLiteral("Setting the temperature to %1 C").arg(celsius));
        send({feature()->target(celsius)});
        return {};
    }
    if (operation == QLatin1String("warmAhead")) {
        const bool on = arguments.value(QStringLiteral("on")).toBool();
        const int minutes = qBound(0, arguments.value(QStringLiteral("minutes")).toInt(), kMaxLeadMinutes);
        logInfo(on ? QStringLiteral("Warming cups to %1 C, %2 min before a scheduled wake")
                         .arg(targetC()).arg(minutes)
                   : QStringLiteral("Not warming cups before a scheduled wake"));
        QList<RegisterWrite> writes = feature()->warmAhead(on, minutes);
        // Without a target the machine does not heat, and the card shows the proposed one as held.
        if (on) writes.prepend(feature()->target(targetC()));
        send(writes);
        return {};
    }
    return QStringLiteral("unsupportedOperation");
}

void CupWarmer::onTaken(uint32_t address)
{
    if (feature()->liveRegisters().contains(address)) m_plateReadAt = QDateTime::currentDateTimeUtc();

    const auto fault = state().fault;
    if (!fault || std::exchange(m_loggedFault, *fault) == *fault) return;
    if (*fault == CupWarmerState::Fault::None)
        logInfo(QStringLiteral("The fault is gone"));
    else
        logWarning(QStringLiteral("The machine reports a fault: %1").arg(faultName(*fault)));
}

void CupWarmer::forget()
{
    ReportedMachineFeature::forget();
    m_loggedFault = CupWarmerState::Fault::None;
    m_plateReadAt = {};
}

QString CupWarmer::describe() const
{
    const QString unknown = QStringLiteral("unknown");
    return QStringLiteral("%1, target %2, plate %3, fault %4, warm ahead %5, lead %6")
        .arg(onOff(state().on),
             state().targetC ? QStringLiteral("%1 C").arg(*state().targetC) : unknown,
             state().plateC ? QStringLiteral("%1 C").arg(*state().plateC, 0, 'f', 1) : unknown,
             state().fault ? faultName(*state().fault) : unknown,
             onOff(state().warmAhead),
             state().warmAheadMinutes ? QStringLiteral("%1 min").arg(*state().warmAheadMinutes)
                                      : unknown);
}
