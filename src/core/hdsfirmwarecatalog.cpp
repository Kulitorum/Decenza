#include "hdsfirmwarecatalog.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <cstdint>

namespace {

// True for exactly "-preview.<digits>" or "-rc.<digits>" — the two suffixes
// pull_ota_version.h's pullOtaVersionIsRelease() recognizes as a release build
// short of stable (an arbitrary suffix like "-dev" does not count, matching
// it exactly). Used to mirror pullOtaBuildSelectableReleases()
// (pull_ota.h:500-511): when the INSTALLED version is itself a preview/rc
// build, the firmware's own selectable-release list also includes an
// equal-numbered stable release, specifically so a preview tester can move
// onto the shipped stable once it exists. newestEligibleRelease() below
// grants that same one exception; an ordinary stable-to-stable comparison is
// unaffected and still requires a strictly newer release.
//
// That firmware-side allowance is itself a mid-cycle addition (openscale
// commit d5860bf, 2026-09-09), so Decenza cannot tell from the version string
// alone whether a GIVEN preview build's firmware is new enough — a deliberate,
// accepted risk. What "the firmware rejects it" can mean varies, and only PART
// of it is now visible: a build that recognizes the request but predates
// d5860bf answers with an async, display-only refusal (pull_ota.h's
// pullOtaFail — never crosses BLE/WiFi/USB, so HdsFirmwareUpdateController
// cannot see it, confirmed against real hardware: PR Kulitorum/Decenza#1952). A build that
// predates wifi_update() entirely (openscale commit bf425cf — earlier still)
// answers with a synchronous "unknown_command" instead, which DOES cross the
// wire and IS now surfaced via ScaleDevice::firmwareUpdateRejected /
// HdsFirmwareUpdateController::updateError.
bool isPreviewOrRcVersion(const QString& version)
{
    QString text = version.trimmed();
    if (text.startsWith(QLatin1Char('v')) || text.startsWith(QLatin1Char('V')))
        text = text.mid(1);
    const qsizetype dashIndex = text.indexOf(QLatin1Char('-'));
    if (dashIndex < 0)
        return false;
    static const QRegularExpression re(QStringLiteral(R"(^-(?:preview|rc)\.\d+$)"));
    return re.match(text.mid(dashIndex)).hasMatch();
}

// A release the app may OFFER, which is stricter than a version it can compare.
// parseVersion ignores a prerelease suffix so an installed "3.1.14-preview.1"
// orders correctly; a catalog entry carrying one is a different matter — it is
// not a published stable release, and openscale's own manifest generator refuses
// to emit one (tools/generate_release_manifest.py, clean_version). Offering it
// would put a build in front of a user that the publisher did not ship.
//
// Returned canonically, so a stored version is the exact string a transport puts
// on the wire and the exact string the dialog shows.
QString stableCanonicalVersion(const QString& raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.contains(QLatin1Char('-')))
        return {};
    const auto parsed = HdsFirmwareCatalog::parseVersion(trimmed);
    return parsed ? HdsFirmwareCatalog::canonicalVersion(*parsed) : QString();
}

HdsFirmwareRelease releaseFromObject(const QJsonObject& object)
{
    HdsFirmwareRelease release;
    release.version = stableCanonicalVersion(object.value(QStringLiteral("version")).toString());
    release.minFromVersion = stableCanonicalVersion(object.value(QStringLiteral("min_from")).toString());
    release.model = object.value(QStringLiteral("model")).toString();
    release.releaseNotesUrl = object.value(QStringLiteral("release_notes_url")).toString();
    release.pcb = object.value(QStringLiteral("pcb")).toString();
    return release;
}

} // namespace

std::optional<HdsFirmwareCatalog> HdsFirmwareCatalog::fromJson(const QByteArray& data, QString* error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (!document.isObject()) {
        if (error) {
            *error = parseError.error == QJsonParseError::NoError
                ? QStringLiteral("HDS manifest root is not an object")
                : parseError.errorString();
        }
        return std::nullopt;
    }

    const QJsonObject root = document.object();
    HdsFirmwareCatalog catalog;

    const QJsonValue releasesValue = root.value(QStringLiteral("releases"));
    if (!releasesValue.isUndefined() && !releasesValue.isNull()) {
        if (!releasesValue.isArray()) {
            if (error)
                *error = QStringLiteral("HDS manifest releases is not an array");
            return std::nullopt;
        }
        for (const QJsonValue& value : releasesValue.toArray()) {
            if (!value.isObject())
                continue;
            const HdsFirmwareRelease release = releaseFromObject(value.toObject());
            if (!release.version.isEmpty() && !release.model.isEmpty())
                catalog.m_releases.append(release);
        }
    } else {
        const HdsFirmwareRelease release = releaseFromObject(root);
        if (!release.version.isEmpty() && !release.model.isEmpty())
            catalog.m_releases.append(release);
    }

    if (catalog.m_releases.isEmpty()) {
        if (error)
            *error = QStringLiteral("HDS manifest contains no valid releases");
        return std::nullopt;
    }

    return catalog;
}

std::optional<HdsFirmwareRelease> HdsFirmwareCatalog::newestEligibleRelease(
    const QString& installedVersion, const QString& model) const
{
    if (!HdsFirmwareCatalog::parseVersion(installedVersion))
        return std::nullopt;

    // See isPreviewOrRcVersion()'s doc comment: a preview/rc install may take
    // an equal-numbered stable release too, never a strictly older one.
    const bool allowEqual = isPreviewOrRcVersion(installedVersion);

    std::optional<HdsFirmwareRelease> newest;
    for (const HdsFirmwareRelease& release : m_releases) {
        const int cmp = compareVersions(release.version, installedVersion);
        if (release.model.compare(model, Qt::CaseInsensitive) != 0
            || cmp < 0 || (cmp == 0 && !allowEqual)) {
            continue;
        }
        if (!release.minFromVersion.isEmpty()
            && (!HdsFirmwareCatalog::parseVersion(release.minFromVersion)
                || compareVersions(installedVersion, release.minFromVersion) < 0)) {
            continue;
        }
        if (!newest || compareVersions(release.version, newest->version) > 0)
            newest = release;
    }
    return newest;
}

QString HdsFirmwareCatalog::resolveLedPackedVersion(const QString& decoded) const
{
    // The firmware's arithmetic, including its truncation to a byte.
    const auto pack = [](const QString& version) -> std::optional<std::array<uint8_t, 2>> {
        const auto c = parseVersion(version);
        if (!c)
            return std::nullopt;
        return std::array<uint8_t, 2>{uint8_t(((c->at(0) / 10) << 4) | (c->at(0) % 10)),
                                      uint8_t((c->at(1) << 4) | c->at(2))};
    };
    const auto reported = pack(decoded);
    if (!reported)
        return decoded;
    QString resolved = decoded;
    for (const HdsFirmwareRelease& release : m_releases) {
        if (pack(release.version) == reported && compareVersions(release.version, resolved) > 0)
            resolved = release.version;
    }
    return resolved;
}

int HdsFirmwareCatalog::compareVersions(const QString& left, const QString& right)
{
    const auto leftParts = HdsFirmwareCatalog::parseVersion(left);
    const auto rightParts = HdsFirmwareCatalog::parseVersion(right);
    if (!leftParts || !rightParts)
        return 0;

    // Fixed-width components, so a plain lexicographic compare is the whole rule.
    if (*leftParts < *rightParts)
        return -1;
    if (*leftParts > *rightParts)
        return 1;
    return 0;
}
