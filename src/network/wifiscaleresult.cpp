#include "wifiscaleresult.h"

#include <QRegularExpression>
#include <QSet>

namespace WifiScaleResultUtil {

QString normalizeFirmwareVersion(const QString& raw)
{
    QString value = raw.trimmed();
    if (value.isEmpty())
        return {};

    // "FW: 3.1.12" -> "3.1.12", as observed on shipping firmware.
    static const QRegularExpression prefix(QStringLiteral("^fw\\s*:\\s*"),
                                           QRegularExpression::CaseInsensitiveOption);
    value.remove(prefix);
    return value.trimmed();
}

WifiScaleResult fromBrowseTxt(const QString& instanceName,
                              const QString& hostname,
                              const QString& address,
                              quint16 port,
                              const QMap<QString, QString>& txt)
{
    WifiScaleResult r;
    r.foundBy = WifiScaleResult::Source::Browse;
    r.instanceName = instanceName;
    r.hostname = hostname;
    r.address = address;

    // Port comes from SRV only; the firmware publishes no TXT port key. 80 is
    // the firmware default and the fallback when SRV gave us nothing.
    r.port = port != 0 ? port : quint16(80);

    if (txt.contains(QStringLiteral("name")))
        r.mdnsName = txt.value(QStringLiteral("name"));
    if (txt.contains(QStringLiteral("path"))) {
        const QString p = txt.value(QStringLiteral("path")).trimmed();
        if (!p.isEmpty())
            r.path = p.startsWith(QLatin1Char('/')) ? p : QLatin1Char('/') + p;
    }
    if (txt.contains(QStringLiteral("fw")))
        r.firmwareVersion = normalizeFirmwareVersion(txt.value(QStringLiteral("fw")));

    return r;
}

QString normalizeHostname(const QString& hostname)
{
    QString h = hostname.trimmed().toLower();
    while (h.endsWith(QLatin1Char('.')))
        h.chop(1);
    return h;
}

QString shortHostname(const QString& hostname)
{
    // Strip the ".local" suffix: the user named the scale "hdstest", and the
    // domain part is the same for every scale so it carries no information.
    QString host = normalizeHostname(hostname);
    const qsizetype dot = host.indexOf(QLatin1Char('.'));
    if (dot > 0)
        host = host.left(dot);
    return host;
}

QString wifiScaleLabel(const QString& hostname)
{
    const QString host = shortHostname(hostname);
    if (host.isEmpty())
        return QStringLiteral("Half Decent Scale");
    return QStringLiteral("Half Decent Scale (%1)").arg(host);
}

QString wifiScaleDisplayName(const QString& hostname)
{
    return QStringLiteral("%1 (WiFi)").arg(wifiScaleLabel(hostname));
}

namespace {
// Field-by-field equality. Written out rather than a defaulted operator==
// because that is C++20 and this project builds as C++17.
bool sameResult(const WifiScaleResult& a, const WifiScaleResult& b)
{
    return a.instanceName == b.instanceName
        && a.mdnsName == b.mdnsName
        && a.hostname == b.hostname
        && a.address == b.address
        && a.port == b.port
        && a.path == b.path
        && a.firmwareVersion == b.firmwareVersion
        && a.foundBy == b.foundBy;
}
}  // namespace

bool upsertByHostname(QVector<WifiScaleResult>& set, const WifiScaleResult& incoming)
{
    // Identity is the hostname (see the header), which is also what
    // "wifi:<hostname>" persists. Both paths agree on it: the browse reports the
    // SRV target ("hds.local") and the fallback the name it queried. Only case
    // and a trailing dot can differ, hence the normalization.
    const QString key = normalizeHostname(incoming.hostname);
    if (key.isEmpty())
        return false;
    if (incoming.address.isEmpty())
        return false;

    for (WifiScaleResult& seen : set) {
        if (normalizeHostname(seen.hostname) != key)
            continue;

        if (incoming.foundBy == WifiScaleResult::Source::Browse) {
            // mDNS re-announces the same record periodically, so an identical
            // re-delivery must not report a change.
            if (sameResult(seen, incoming))
                return false;
            seen = incoming;
            return true;
        }
        // A fallback hit for a scale we already know contributes only a fresh
        // address — which is exactly the DHCP case worth keeping current.
        if (seen.address != incoming.address) {
            seen.address = incoming.address;
            return true;
        }
        return false;
    }

    set.append(incoming);
    return true;
}

namespace {

// Strip a DNS-SD collision suffix: "Half Decent Scale-2" -> "Half Decent Scale".
//
// ONLY valid for a browse label. DNS-SD generates that suffix; a fallback hit's
// label is a bare hostname, where a trailing "-2" is something the USER typed —
// and this project's own fallback list probes hds/hds-2/hds-3, so stripping
// there would collapse two genuinely different scales onto one label and mark
// every multi-scale fallback discovery ambiguous.
QString baseLabel(const QString& instanceName)
{
    static const QRegularExpression suffix(QStringLiteral("-\\d+$"));
    QString s = instanceName;
    s.remove(suffix);
    return s.trimmed();
}

QString rawLabel(const WifiScaleResult& result)
{
    if (!result.instanceName.isEmpty())
        return result.instanceName;
    if (!result.mdnsName.isEmpty())
        return result.mdnsName;
    // Fallback-only hit: all we have is the hostname. Composed through the same
    // helper as the connected scale's name, so both read the same.
    return wifiScaleLabel(result.hostname);
}

}  // namespace

QString displayName(const WifiScaleResult& result, bool ambiguous)
{
    QString label = rawLabel(result);
    if (label.isEmpty())
        label = result.address;

    // The hostname goes in unconditionally: openscale embeds the scale's name in
    // its DNS-SD instance label only when the user has renamed it, so a default
    // scale's bare "Half Decent Scale" would otherwise be unidentifiable. It is
    // also what wifiScaleDisplayName() uses once connected. Skipped when the
    // label already carries it, so a renamed scale does not become
    // "Half Decent Scale (hdstest) (hdstest)".
    const QString host = shortHostname(result.hostname);
    if (!host.isEmpty() && !label.contains(host, Qt::CaseInsensitive))
        label += QStringLiteral(" (%1)").arg(host);

    if (ambiguous && !result.address.isEmpty())
        label += QStringLiteral(" (%1)").arg(result.address);
    return label;
}

bool labelsCollide(const WifiScaleResult& a, const WifiScaleResult& b)
{
    // Suffix-strip only what DNS-SD could have suffixed (see baseLabel).
    const auto norm = [](const WifiScaleResult& r) {
        const QString raw = rawLabel(r);
        return r.foundBy == WifiScaleResult::Source::Browse ? baseLabel(raw) : raw;
    };
    return norm(a).compare(norm(b), Qt::CaseInsensitive) == 0;
}

QHash<QString, QString> labelsByHostname(const QVector<WifiScaleResult>& set)
{
    QHash<QString, QString> out;
    for (const WifiScaleResult& r : set) {
        const QString key = normalizeHostname(r.hostname);
        if (key.isEmpty())
            continue;
        bool ambiguous = false;
        for (const WifiScaleResult& other : set) {
            if (normalizeHostname(other.hostname) == key)
                continue;
            if (labelsCollide(r, other)) { ambiguous = true; break; }
        }
        out.insert(key, displayName(r, ambiguous));
    }
    return out;
}

}  // namespace WifiScaleResultUtil
