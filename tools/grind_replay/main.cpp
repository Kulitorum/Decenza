// grind_replay: replays a shots.db in time order through the app's own
// DialingBlocks::grindSuggestionFor (Genius Grind) and scores each suggestion
// against where the user settled on that bag and profile.
//
// The database is copied and migrated by ShotHistoryStorage, its shots moved to a
// side table, then put back one at a time: before each shot goes back, Genius Grind
// is asked what it would have suggested for that shot's bag and profile.
//
// Variants change the side table, never the code:
//   --no-on-target   clear each shot's target weight (the dialed-in gate then
//                    counts an unrated, untested shot only by a rating or TDS)
//   --grind-badge F  set the grind badge on the shot ids listed in F (one per line,
//                    or shot_eval --json rows), e.g. the limiter-pinned shots
//   --min-rating N   rate 49 every shot rated 1..N-1: the app's bar of 50 raised to N
//
// "Settled" for a (package, bag, profile) group is always read from the original
// data: its top-rated 50+ shot, newest on a tie, else the median of its last three.

#include "history/shothistorystorage.h"
#include "history/bagjoin.h"
#include "ai/dialing_blocks.h"
#include "ai/shotsummarizer.h"
#include "ai/profileshapeindex.h"
#include "profile/profile.h"
#include "core/grinderaliases.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace {

struct Shot {
    qint64 id = 0;
    qint64 ts = 0;
    qint64 pkg = 0;
    QString kb;
    QString profileName;
    QString settingStr;
    std::optional<double> setting;
    int enjoyment = 0;
    QString brand, type, roast;
    QString grinder;
    bool espresso = false;
    QString bagKey;    // pkg + bean identity + roast
    QString groupKey;  // bagKey + kb
};

std::optional<double> parseSetting(const QString& grinder, const QString& s)
{
    const GrinderAliases::GrinderEntry* e = GrinderAliases::findEntryByAlias(grinder);
    return GrinderAliases::parseGrinderSetting(e ? *e : GrinderAliases::GrinderEntry{}, s.trimmed());
}

bool exec(QSqlDatabase& db, const QString& sql)
{
    QSqlQuery q(db);
    if (q.exec(sql))
        return true;
    QTextStream(stderr) << "SQL failed: " << q.lastError().text() << "\n  " << sql << "\n";
    return false;
}

std::optional<QSet<qint64>> readIds(const QString& path)
{
    QSet<qint64> ids;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QByteArray data = f.readAll();
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    if (doc.isArray()) {
        for (QJsonValue v : doc.array()) {
            if (v.isObject())
                v = v.toObject().value(QStringLiteral("id"));
            ids.insert(v.isString() ? v.toString().toLongLong() : v.toInteger());
        }
    } else {
        for (const QByteArray& line : data.split('\n'))
            if (const qint64 id = line.trimmed().toLongLong(); id > 0)
                ids.insert(id);
    }
    ids.remove(0);
    return ids;
}

double median(QList<double> v)
{
    std::sort(v.begin(), v.end());
    const qsizetype n = v.size();
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral("Replay Genius Grind over a shots.db in time order."));
    p.addHelpOption();
    p.addOption({QStringLiteral("db"), QStringLiteral("shots.db to replay (read, never written)."), QStringLiteral("path")});
    p.addOption({QStringLiteral("json"), QStringLiteral("Write one row per scored shot here."), QStringLiteral("path")});
    p.addOption({QStringLiteral("no-on-target"), QStringLiteral("Clear target weights (no onTarget dialed-in path).")});
    p.addOption({QStringLiteral("grind-badge"), QStringLiteral("Set the grind badge on these shot ids."), QStringLiteral("path")});
    p.addOption({QStringLiteral("min-rating"), QStringLiteral("Treat ratings under N as bad shots (the app's bar is 50)."), QStringLiteral("N")});
    p.process(app);

    QTextStream out(stdout);
    QTextStream err(stderr);
    if (!p.isSet(QStringLiteral("db"))) {
        err << "--db is required\n";
        return 2;
    }

    QTemporaryDir tmp;
    const QString work = tmp.path() + QStringLiteral("/replay.db");
    // A snapshot, not a file copy: a database the app has open keeps recent
    // writes in its WAL file.
    if (ShotHistoryStorage::createBackupStatic(p.value(QStringLiteral("db")), work).isEmpty()) {
        err << "cannot snapshot " << p.value(QStringLiteral("db")) << "\n";
        return 1;
    }
    {
        ShotHistoryStorage storage;
        if (!storage.initialize(work)) {
            err << "ShotHistoryStorage could not open or migrate the database\n";
            return 1;
        }
        storage.close();
    }

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("replay"));
    db.setDatabaseName(work);
    if (!db.open()) {
        err << "open failed: " << db.lastError().text() << "\n";
        return 1;
    }
    exec(db, QStringLiteral("PRAGMA foreign_keys = OFF"));
    exec(db, QStringLiteral("PRAGMA synchronous = OFF"));
    exec(db, QStringLiteral("PRAGMA journal_mode = MEMORY"));

    // Every shot, original values, oldest first.
    QList<Shot> shots;
    QHash<QString, std::pair<qint64, int>> undatedBag;  // pkg|bean -> last shot time, bag number
    {
        QSqlQuery q(db);
        const QString sql = QStringLiteral(
            "SELECT s.id, s.timestamp, COALESCE(s.equipment_id,0), COALESCE(s.profile_json,''), "
            "       COALESCE(s.profile_name,''), COALESCE(s.grinder_setting,''), COALESCE(s.enjoyment,0), "
            "       %1, %2, %3, LOWER(COALESCE(s.beverage_type,'')), COALESCE(eg.model,'') "
            "FROM shots s %4 LEFT JOIN equipment_items eg ON eg.package_id = s.equipment_id AND eg.kind = 'grinder' "
            "ORDER BY s.timestamp, s.id")
            .arg(BagJoin::col(BagJoin::Field::Roaster), BagJoin::col(BagJoin::Field::Coffee),
                 BagJoin::col(BagJoin::Field::RoastDate), BagJoin::joins());
        if (!q.exec(sql)) {
            err << "shot read failed: " << q.lastError().text() << "\n";
            return 1;
        }
        while (q.next()) {
            Shot s;
            s.id = q.value(0).toLongLong();
            s.ts = q.value(1).toLongLong();
            s.pkg = q.value(2).toLongLong();
            s.profileName = q.value(4).toString();
            s.settingStr = q.value(5).toString();
            s.enjoyment = q.value(6).toInt();
            s.brand = q.value(7).toString();
            s.type = q.value(8).toString();
            s.roast = q.value(9).toString().trimmed();
            const QString bev = q.value(10).toString();
            s.espresso = bev.isEmpty() || bev == QLatin1String("espresso");
            s.grinder = q.value(11).toString();
            // The app asks with the active profile's catalog id
            // (ProfileManager::kbIdForTitle): its own resolution by title, editor
            // type and shape, one id or none. The shot's saved profile stands in.
            const Profile profile = Profile::fromJson(QJsonDocument::fromJson(q.value(3).toByteArray()));
            if (!profile.steps().isEmpty()) {
                const QStringList ids = resolveProfileKb(profile).ids;
                s.kb = ids.size() == 1 ? ids.first() : QString();
            } else {
                s.kb = ShotSummarizer::computeProfileKbId(s.profileName);
            }
            s.setting = parseSetting(s.grinder, s.settingStr);
            const QString beanKey = QString::number(s.pkg) + QLatin1Char('|') + BagJoin::identityKey(s.brand, s.type);
            QString roastKey = s.roast;
            if (s.roast.isEmpty() || s.roast == QLatin1String("--")) {
                // Undated: a new bag after the same gap the app's calibration uses.
                auto bag = undatedBag.find(beanKey);
                if (bag == undatedBag.end())
                    bag = undatedBag.insert(beanKey, {s.ts, 0});
                else if (s.ts - std::exchange(bag->first, s.ts) > DialingBlocks::kUndatedBatchGapDays * 24 * 3600)
                    ++bag->second;
                roastKey = QStringLiteral("~undated#") + QString::number(bag->second);
            }
            s.bagKey = beanKey + QLatin1Char('|') + roastKey;
            s.groupKey = s.bagKey + QLatin1Char('|') + s.kb;
            shots.append(s);
        }
    }

    const auto scorable = [](const Shot& s) {
        return s.espresso && s.pkg > 0 && !s.grinder.isEmpty() && s.setting
            && !(s.brand.trimmed().isEmpty() && s.type.trimmed().isEmpty())
            && !s.kb.isEmpty() && !std::isnan(ShotSummarizer::ugsForKbId(s.kb));
    };

    // Where the user settled, per group, from the original data.
    QHash<QString, double> settled;
    QHash<QString, int> settledRating;  // the endpoint's rating; absent when unrated
    {
        QHash<QString, QList<const Shot*>> groups;
        for (const Shot& s : shots)
            if (scorable(s))
                groups[s.groupKey].append(&s);
        for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
            const Shot* best = nullptr;
            for (const Shot* s : it.value())
                if (s->enjoyment >= 50 && (!best || s->enjoyment >= best->enjoyment))
                    best = s;  // oldest-first, so >= keeps the newest on a tie
            if (best) {
                settled.insert(it.key(), *best->setting);
                settledRating.insert(it.key(), best->enjoyment);
                continue;
            }
            QList<double> last;
            for (qsizetype i = std::max<qsizetype>(0, it.value().size() - 3); i < it.value().size(); ++i)
                last.append(*it.value()[i]->setting);
            settled.insert(it.key(), median(last));
        }
    }

    // Move the shots aside, apply the variant there, and empty the live table.
    QHash<qint64, QString> anchorSide;
    {
        QSqlQuery q(db);
        q.exec(QStringLiteral("SELECT id, calib_fine_shot_id, calib_coarse_shot_id FROM equipment_packages"));
        while (q.next()) {
            if (const qint64 f = q.value(1).toLongLong(); f > 0) anchorSide.insert(f, QStringLiteral("calib_fine_shot_id"));
            if (const qint64 c = q.value(2).toLongLong(); c > 0) anchorSide.insert(c, QStringLiteral("calib_coarse_shot_id"));
        }
    }
    if (!exec(db, QStringLiteral("CREATE TABLE replay_src AS SELECT * FROM shots")))
        return 1;
    QStringList variant;
    if (p.isSet(QStringLiteral("no-on-target"))) {
        exec(db, QStringLiteral("UPDATE replay_src SET yield_override = NULL, profile_json = "
                                "CASE WHEN json_valid(profile_json) "
                                "THEN json_remove(profile_json, '$.target_weight') ELSE profile_json END"));
        variant << QStringLiteral("noOnTarget");
    }
    if (p.isSet(QStringLiteral("grind-badge"))) {
        const std::optional<QSet<qint64>> read = readIds(p.value(QStringLiteral("grind-badge")));
        if (!read || read->isEmpty()) {
            err << "--grind-badge: no shot ids read from " << p.value(QStringLiteral("grind-badge")) << "\n";
            return 2;
        }
        const QSet<qint64>& ids = *read;
        QStringList list;
        for (qint64 id : ids) list << QString::number(id);
        if (!list.isEmpty())
            exec(db, QStringLiteral("UPDATE replay_src SET grind_issue_detected = 1 WHERE id IN (%1)")
                         .arg(list.join(QLatin1Char(','))));
        variant << QStringLiteral("grindBadge:%1").arg(ids.size());
    }
    if (p.isSet(QStringLiteral("min-rating"))) {
        const int bar = p.value(QStringLiteral("min-rating")).toInt();
        exec(db, QStringLiteral("UPDATE replay_src SET enjoyment = 49 WHERE enjoyment > 0 AND enjoyment < %1").arg(bar));
        variant << QStringLiteral("minRating:%1").arg(bar);
    }
    if (variant.isEmpty())
        variant << QStringLiteral("baseline");
    exec(db, QStringLiteral("DELETE FROM shots"));
    exec(db, QStringLiteral("UPDATE equipment_packages SET calib_fine_shot_id = NULL, calib_coarse_shot_id = NULL"));

    QSqlQuery put(db);
    put.prepare(QStringLiteral("INSERT INTO shots SELECT * FROM replay_src WHERE id = :id"));

    QJsonArray rows;
    QHash<QString, int> seenInGroup;
    QHash<QString, double> lastOnBag;
    int scored = 0;
    for (qsizetype i = 0; i < shots.size(); ++i) {
        const Shot& s = shots[i];
        if (scorable(s) && settled.contains(s.groupKey)) {
            const QVariantMap sug = DialingBlocks::grindSuggestionFor(db, s.pkg, s.brand, s.type, s.roast, s.kb);
            QJsonObject r;
            r[QStringLiteral("id")] = s.id;
            r[QStringLiteral("ts")] = s.ts;
            r[QStringLiteral("grinder")] = s.grinder;
            r[QStringLiteral("kb")] = s.kb;
            r[QStringLiteral("bag")] = s.bagKey;
            r[QStringLiteral("firstOnProfile")] = !seenInGroup.contains(s.groupKey);
            r[QStringLiteral("actual")] = *s.setting;
            r[QStringLiteral("settled")] = settled.value(s.groupKey);
            if (settledRating.contains(s.groupKey))
                r[QStringLiteral("settledRating")] = settledRating.value(s.groupKey);
            if (lastOnBag.contains(s.bagKey))
                r[QStringLiteral("lastOnBag")] = lastOnBag.value(s.bagKey);
            const QString source = sug.value(QStringLiteral("source")).toString();
            if (!source.isEmpty()) {
                r[QStringLiteral("source")] = source;
                r[QStringLiteral("startShotId")] = sug.value(QStringLiteral("startShotId")).toLongLong();
                if (const auto v = parseSetting(s.grinder, sug.value(QStringLiteral("setting")).toString()))
                    r[QStringLiteral("suggested")] = *v;
            } else {
                r[QStringLiteral("reason")] = sug.value(QStringLiteral("reason")).toString();
            }
            rows.append(r);
            ++scored;
        }
        put.bindValue(QStringLiteral(":id"), s.id);
        if (!put.exec()) {
            err << "re-insert of shot " << s.id << " failed: " << put.lastError().text() << "\n";
            return 1;
        }
        if (const auto a = anchorSide.constFind(s.id); a != anchorSide.cend())
            exec(db, QStringLiteral("UPDATE equipment_packages SET %1 = %2 WHERE id = %3")
                         .arg(a.value()).arg(s.id).arg(s.pkg));
        if (scorable(s)) {
            seenInGroup[s.groupKey]++;
            lastOnBag.insert(s.bagKey, *s.setting);
        }
        if ((i + 1) % 500 == 0)
            err << "  " << (i + 1) << "/" << shots.size() << "\n";
    }

    // Summary per grinder: coverage, and error to the settled setting.
    struct Agg { int n = 0, numbered = 0, history = 0; QList<double> errs, histErrs, lastErrs; };
    QMap<QString, Agg> byGrinder;
    for (const QJsonValue& v : rows) {
        const QJsonObject r = v.toObject();
        Agg& a = byGrinder[r.value(QStringLiteral("grinder")).toString()];
        ++a.n;
        const double target = r.value(QStringLiteral("settled")).toDouble();
        if (r.contains(QStringLiteral("suggested"))) {
            ++a.numbered;
            const double e = std::abs(r.value(QStringLiteral("suggested")).toDouble() - target);
            a.errs.append(e);
            if (r.value(QStringLiteral("source")).toString() == QLatin1String("history")) {
                ++a.history;
                a.histErrs.append(e);
            }
            if (r.contains(QStringLiteral("lastOnBag")))
                a.lastErrs.append(std::abs(r.value(QStringLiteral("lastOnBag")).toDouble() - target));
        }
    }
    const auto mean = [](const QList<double>& v) {
        double t = 0; for (double x : v) t += x; return v.isEmpty() ? 0.0 : t / v.size();
    };
    out << "variant: " << variant.join(QLatin1Char('+')) << "  shots: " << shots.size() << "  scored: " << scored << "\n";
    for (auto it = byGrinder.cbegin(); it != byGrinder.cend(); ++it) {
        const Agg& a = it.value();
        out << QStringLiteral("%1: scored %2, numbered %3 (history %4); mean err %5, median %6; history mean %7; last-on-bag mean %8\n")
                   .arg(it.key().isEmpty() ? QStringLiteral("(none)") : it.key())
                   .arg(a.n).arg(a.numbered).arg(a.history)
                   .arg(mean(a.errs), 0, 'f', 3)
                   .arg(a.errs.isEmpty() ? 0.0 : median(a.errs), 0, 'f', 3)
                   .arg(mean(a.histErrs), 0, 'f', 3)
                   .arg(mean(a.lastErrs), 0, 'f', 3);
    }

    if (p.isSet(QStringLiteral("json"))) {
        QFile f(p.value(QStringLiteral("json")));
        if (!f.open(QIODevice::WriteOnly)) {
            err << "cannot write " << f.fileName() << "\n";
            return 1;
        }
        QJsonObject doc;
        doc[QStringLiteral("variant")] = variant.join(QLatin1Char('+'));
        doc[QStringLiteral("rows")] = rows;
        f.write(QJsonDocument(doc).toJson(QJsonDocument::Compact));
    }
    db.close();
    return 0;
}
