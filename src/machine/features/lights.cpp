#include "lights.h"

#include <algorithm>
#include <utility>

#include <QColor>

namespace {

struct Light {
    const char* name;
    std::optional<uint32_t> LightsState::*colour;
    bool asleep;
};

constexpr Light kLights[] = {
    {"frontAwake", &LightsState::frontAwake, false},
    {"rearAwake", &LightsState::rearAwake, false},
    {"frontAsleep", &LightsState::frontAsleep, true},
    {"rearAsleep", &LightsState::rearAsleep, true},
};

QString colourName(const std::optional<uint32_t>& colour)
{
    return colour ? QColor::fromRgb(*colour).name() : QStringLiteral("unknown");
}

} // namespace

Lights::Lights(DE1Device* machine, QObject* parent)
    : ReportedMachineFeature(machine, QStringLiteral("lights"), parent), m_wasAsleep(asleep())
{
    connect(machine, &DE1Device::stateChanged, this, [this] {
        // The machine then shows that state's saved pair by itself.
        if (std::exchange(m_wasAsleep, asleep()) != asleep()) m_previewed.reset();
    });
}

bool Lights::known() const
{
    for (const Light& light : kLights)
        if (!(state().*light.colour)) return false;
    return true;
}

Lights::Pair Lights::pairOf(const LightsState& colours, bool asleep)
{
    return asleep ? Pair{*colours.frontAsleep, *colours.rearAsleep}
                  : Pair{*colours.frontAwake, *colours.rearAwake};
}

QVariantMap Lights::snapshot() const
{
    QVariantMap map{{QStringLiteral("known"), known()}};
    for (const Light& light : kLights)
        if (state().*light.colour)
            map.insert(QLatin1String(light.name), colourName(state().*light.colour));
    return map;
}

QString Lights::execute(const QString& operation, const QVariantMap& arguments)
{
    if (!available()) return QStringLiteral("unavailable");

    if (operation == QLatin1String("read")) {
        readAll();
        return {};
    }
    if (operation == QLatin1String("endPreview")) {
        if (!m_previewed) return {};
        m_endingPreview = true;
        readAll();
        return {};
    }

    const bool save = operation == QLatin1String("save");
    if (!save && operation != QLatin1String("preview")) return QStringLiteral("unsupportedOperation");
    if (!known()) return QStringLiteral("unknownColours");

    const QString name = arguments.value(QStringLiteral("light")).toString();
    const QColor colour(arguments.value(QStringLiteral("color")).toString());
    const auto light = std::find_if(std::begin(kLights), std::end(kLights), [&name](const Light& candidate) {
        return name == QLatin1String(candidate.name);
    });
    if (light == std::end(kLights) || !colour.isValid()) return QStringLiteral("invalidArguments");

    // The others are not sent: another device may just have changed one.
    LightsState wanted = save ? LightsState() : state();
    wanted.*light->colour = colour.rgb() & 0xFFFFFF;
    if (save) {
        logInfo(QStringLiteral("Saving %1 as %2").arg(name, colour.name()));
        send(feature()->save(wanted));
    } else {
        show(pairOf(wanted, light->asleep));
    }
    return {};
}

void Lights::show(const Pair& pair)
{
    if (m_previewed == pair) return;
    m_previewed = pair;
    send(feature()->show(pair.front, pair.rear));
}

void Lights::onAllRead()
{
    if (!std::exchange(m_endingPreview, false) || !m_previewed) return;
    if (known())
        show(pairOf(state(), asleep()));
    else
        logWarning(QStringLiteral("The saved colours could not be read, so the preview stays until "
                                  "the machine next sleeps or wakes"));
    m_previewed.reset();
}

void Lights::forget()
{
    ReportedMachineFeature::forget();
    m_previewed.reset();
    m_endingPreview = false;
}

QString Lights::describe() const
{
    QStringList parts;
    for (const Light& light : kLights)
        parts << QStringLiteral("%1 %2").arg(QLatin1String(light.name), colourName(state().*light.colour));
    return parts.join(QStringLiteral(", "));
}
