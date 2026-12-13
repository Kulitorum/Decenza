// Regression tests for ShotFileParser::parseVisualizerShot — the JSON->ShotRecord
// path used by "Recover shots from Visualizer".
//
// The crux these lock down: visualizer.coffee's /api/shots/{id}/download
// string-encodes numeric DYE scalars (Tcl-huddle convention: "16.2", "0"), while
// a few (espresso_enjoyment) arrive as bare numbers. A naive QJsonValue::toDouble()
// returns 0 for a *string*, which would silently zero dose weight / TDS / EY on
// every recovered shot. These tests parse the real download-schema fixture
// (tests/data/shots/cremina_clean.json) and assert the scalars survive.

#include <QtTest>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

#include "history/shotfileparser.h"
#include "network/visualizernotes.h"
#include "network/visualizersync.h"

class TstVisualizerShotParse : public QObject
{
    Q_OBJECT

private:
    static QJsonObject loadFixture(const QString& name)
    {
        const QString path = QStringLiteral(TST_VIS_PARSE_SOURCE_DIR)
                             + QStringLiteral("/data/shots/") + name;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        return doc.object();
    }

    // Minimal valid download body: enough to clear parseVisualizerShot's guards
    // (non-empty timeframe + pressure), plus whatever extra fields a test sets.
    static QJsonObject minimalShot(const QJsonObject& extra)
    {
        QJsonArray tf;   tf.append(0.0);  tf.append(0.5);  tf.append(1.0);
        QJsonArray pres; pres.append(1.0); pres.append(6.0); pres.append(9.0);
        QJsonObject data;
        data.insert(QStringLiteral("espresso_pressure"), pres);
        QJsonObject shot = extra;
        shot.insert(QStringLiteral("timeframe"), tf);
        shot.insert(QStringLiteral("data"), data);
        return shot;
    }

private slots:
    void init() { QTest::failOnWarning(); }

    // The download string-encodes scalars — they must NOT come back as 0.
    void scalars_survive_string_encoding()
    {
        const QJsonObject shot = loadFixture(QStringLiteral("cremina_clean.json"));
        QVERIFY2(!shot.isEmpty(), "cremina_clean.json fixture missing/unreadable");

        // Sanity: confirm the fixture really is string-encoded (guards against a
        // future fixture swap silently defeating the regression).
        QVERIFY2(shot.value("bean_weight").isString(),
                 "fixture no longer string-encodes bean_weight — test is moot");

        const ShotFileParser::ParseResult res = ShotFileParser::parseVisualizerShot(
            shot, QString(), QStringLiteral("test-vis-id"), 1751000000);

        QVERIFY2(res.success, qPrintable(res.errorMessage));

        // bean_weight="16.2", drink_weight="34.8" — string-encoded, must parse.
        QVERIFY2(qAbs(res.record.summary.doseWeight - 16.2) < 0.01,
                 qPrintable(QStringLiteral("doseWeight zeroed/wrong: %1")
                            .arg(res.record.summary.doseWeight)));
        QVERIFY2(qAbs(res.record.summary.finalWeight - 34.8) < 0.01,
                 qPrintable(QStringLiteral("finalWeight zeroed/wrong: %1")
                            .arg(res.record.summary.finalWeight)));
        // duration=32.515 (bare number in this fixture) — bidirectional read.
        QVERIFY2(qAbs(res.record.summary.duration - 32.515) < 0.01,
                 qPrintable(QStringLiteral("duration wrong: %1")
                            .arg(res.record.summary.duration)));
        // espresso_enjoyment=69 (bare int) — must not be lost by the string branch.
        QCOMPARE(res.record.summary.enjoyment, 69);

        // Telemetry present and aligned.
        QVERIFY2(!res.record.pressure.isEmpty(), "pressure series empty");
        QVERIFY2(!res.record.flow.isEmpty(), "flow series empty");

        // Water dispensed is scaled x10 (tenths-of-ml on the wire -> real ml in
        // the DB). The fixture's series peaks at raw 8.1685, so the recovered
        // peak must be ~81.7 ml (not 8.2, and not double-scaled).
        double maxWater = 0;
        for (const auto& pt : res.record.waterDispensed)
            if (pt.y() > maxWater) maxWater = pt.y();
        QVERIFY2(qAbs(maxWater - 81.685) < 0.1,
                 qPrintable(QStringLiteral("water-dispensed x10 wrong: %1").arg(maxWater)));

        // Frame detection: a frame-0 boundary at extraction start, then one
        // marker per sign change (the fixture flips sign 4 times) → 5 markers
        // numbered 0..4, each with a non-empty label.
        QCOMPARE(res.record.phases.size(), qsizetype(5));
        // A frameNumber==0 marker MUST lead: ShotAnalysis::detectSkipFirstFrame
        // keys off it, else recovered shots are spuriously badged "skip first
        // frame".
        QCOMPARE(res.record.phases.first().frameNumber, 0);
        for (qsizetype i = 0; i < res.record.phases.size(); ++i) {
            QCOMPARE(res.record.phases[i].frameNumber, int(i));
            // shot_phases.label is NOT NULL — a null/empty label would make the
            // phase INSERT fail and silently drop every frame line.
            QVERIFY2(!res.record.phases[i].label.isEmpty(),
                     qPrintable(QStringLiteral("phase %1 has empty label").arg(i)));
        }
        // The leading 0.0 samples must not spawn a spurious extra boundary: every
        // transition marker (after frame 0) advances well past t≈0.
        for (qsizetype i = 1; i < res.record.phases.size(); ++i)
            QVERIFY2(res.record.phases[i].time > 0.1,
                     qPrintable(QStringLiteral("transition marker %1 at t=%2")
                                .arg(i).arg(res.record.phases[i].time)));
    }

    // Taste taps round-trip: the uploader maps tasteBalance/tasteBody to the CVA
    // attributes acidity/bitterness/mouthfeel; recovery must map them back so a
    // device-swap recovery keeps the shot's taste dial-in.
    void taste_axes_round_trip_from_cva()
    {
        // sour = (acidity 12, bitterness 4); heavy = (mouthfeel 12) — the values
        // the uploader writes for those taps.
        const QJsonObject sour = minimalShot({
            {QStringLiteral("acidity"), 12},
            {QStringLiteral("bitterness"), 4},
            {QStringLiteral("mouthfeel"), 12},
        });
        const ShotFileParser::ParseResult r1 = ShotFileParser::parseVisualizerShot(
            sour, QString(), QStringLiteral("t-sour"), 1751000000);
        QVERIFY2(r1.success, qPrintable(r1.errorMessage));
        QCOMPARE(r1.record.tasteBalance, QStringLiteral("sour"));
        QCOMPARE(r1.record.tasteBody, QStringLiteral("heavy"));

        // bitter = (acidity 4, bitterness 12); thin = (mouthfeel 4).
        const QJsonObject bitter = minimalShot({
            {QStringLiteral("acidity"), 4},
            {QStringLiteral("bitterness"), 12},
            {QStringLiteral("mouthfeel"), 4},
        });
        const ShotFileParser::ParseResult r2 = ShotFileParser::parseVisualizerShot(
            bitter, QString(), QStringLiteral("t-bitter"), 1751000000);
        QCOMPARE(r2.record.tasteBalance, QStringLiteral("bitter"));
        QCOMPARE(r2.record.tasteBody, QStringLiteral("thin"));
    }

    // An untapped / hand-unscored shot (all CVA attrs 0, or absent) must NOT
    // invent a taste value — the taps stay empty so upload doesn't clobber a
    // Visualizer-scored assessment.
    void taste_axes_unset_when_cva_absent()
    {
        const ShotFileParser::ParseResult r = ShotFileParser::parseVisualizerShot(
            minimalShot({}), QString(), QStringLiteral("t-none"), 1751000000);
        QVERIFY2(r.success, qPrintable(r.errorMessage));
        QVERIFY2(r.record.tasteBalance.isEmpty(),
                 qPrintable(QStringLiteral("tasteBalance invented: %1").arg(r.record.tasteBalance)));
        QVERIFY2(r.record.tasteBody.isEmpty(),
                 qPrintable(QStringLiteral("tasteBody invented: %1").arg(r.record.tasteBody)));
    }

    // A shot with a timeframe but no pressure telemetry must FAIL, not import a
    // hollow record that would still be counted as "imported".
    void missing_pressure_fails_not_hollow()
    {
        QJsonObject shot;
        QJsonArray tf; tf.append(QStringLiteral("0.0")); tf.append(QStringLiteral("0.5"));
        shot.insert(QStringLiteral("timeframe"), tf);
        shot.insert(QStringLiteral("data"), QJsonObject{});  // no espresso_pressure
        shot.insert(QStringLiteral("profile_title"), QStringLiteral("X"));

        const ShotFileParser::ParseResult res = ShotFileParser::parseVisualizerShot(
            shot, QString(), QStringLiteral("test-empty"), 1751000000);

        QVERIFY2(!res.success, "hollow shot (no pressure) was accepted");
        QVERIFY(res.errorMessage.contains(QStringLiteral("pressure"), Qt::CaseInsensitive));
    }

    // Visualizer returns notes as rich-text HTML since 2026-08-02; recovery must
    // store the text, not the markup.
    void recovered_notes_are_plain_text()
    {
        QJsonObject extra;
        extra.insert(QStringLiteral("espresso_notes"),
                     QStringLiteral("<p>Sour<br>try finer</p><p>Beans &amp; water &lt;3</p>"));
        const ShotFileParser::ParseResult r = ShotFileParser::parseVisualizerShot(
            minimalShot(extra), QString(), QStringLiteral("t-notes"), 1751000000);
        QVERIFY2(r.success, qPrintable(r.errorMessage));
        QCOMPARE(r.record.espressoNotes, QStringLiteral("Sour\ntry finer\n\nBeans & water <3"));
    }

    // What a PATCH sends must read back as what was typed, or every pull would
    // see a difference and rewrite the local note.
    void notes_round_trip_through_visualizer_html()
    {
        const QString typed = QStringLiteral("a <b> & c\nd\n\ne");
        QCOMPARE(VisualizerNotes::plainToHtml(typed), QStringLiteral("<p>a &lt;b&gt; &amp; c<br>d</p><p>e</p>"));
        QCOMPARE(VisualizerNotes::htmlToPlain(VisualizerNotes::plainToHtml(typed)), typed);
        QCOMPARE(VisualizerNotes::htmlToPlain(QStringLiteral("plain, pre-rich-text")),
                 QStringLiteral("plain, pre-rich-text"));
        // Indentation does not survive the upload's Markdown rendering.
        QVERIFY(VisualizerNotes::sameNotes(QStringLiteral("    indented"), QStringLiteral("<pre>indented</pre>")));
    }

    // A pull writes what changed there, keeps a field edited here and not yet
    // sent, and never clears a local value from a field Visualizer lacks.
    void shot_pull_keeps_local_edits_and_never_clears()
    {
        QJsonObject remote;
        remote.insert("grinder_setting", "2.6 1500rpm");
        remote.insert("espresso_enjoyment", 80);
        remote.insert("espresso_notes", "<p>sour<br>try finer</p>");
        remote.insert("bean_weight", "18.0");
        remote.insert("barista", QJsonValue(QJsonValue::Null));
        // Visualizer rewrites a linked shot's bean fields from its bag
        // (Shot#refresh_coffee_bag_fields), so they are never pulled.
        remote.insert("bean_brand", "Roaster");
        remote.insert("roast_date", "05.10.2026");
        const QVariantMap values = VisualizerSync::remoteShotValues(remote);
        QVERIFY(!values.contains("beanBrand"));
        QVERIFY(!values.contains("roastDate"));
        QCOMPARE(values.value("grinderSetting").toString(), QStringLiteral("2.6"));
        QCOMPARE(values.value("rpm").toLongLong(), qint64(1500));

        QVariantMap local;
        local.insert("grinderSetting", "2.4");
        local.insert("rpm", 1500);
        local.insert("enjoyment", 70);
        local.insert("espressoNotes", "sour\ntry finer");
        local.insert("doseWeight", 18.0);
        local.insert("barista", "Jeff");
        const QVariantMap changes = VisualizerSync::shotPullChanges(values, local, VisualizerSync::Enjoyment);
        QCOMPARE(changes.keys(), QStringList{QStringLiteral("grinderSetting")});
        QCOMPARE(changes.value("grinderSetting").toString(), QStringLiteral("2.6"));
    }

    // Archive state syncs both ways off the archived_at Visualizer was last known
    // to hold: a change there carries over once, and a push goes out only when
    // the two sides disagree — so neither side's newer state is undone by the
    // other's stale one.
    void bag_archive_syncs_on_disagreement_only()
    {
        const QString at = QStringLiteral("2026-10-01T09:00:00.000Z");
        auto bag = [](bool inInventory, const QVariant& seen) {
            QJsonObject o;
            if (seen.isValid())
                o.insert("archived_at", seen.toString());
            return QVariantMap{{"inInventory", inInventory},
                               {"visualizerSeen", QString::fromUtf8(QJsonDocument(o).toJson())}};
        };
        const QVariant neverSeen;
        const QVariant active = QString();

        VisualizerSync::BagPull c = VisualizerSync::bagArchivePullChanges(at, bag(true, active));
        QCOMPARE(c.fields.value("inInventory"), QVariant(false));
        QCOMPARE(c.seen.value("archived_at").toString(), at);
        QVERIFY(VisualizerSync::bagArchivePullChanges(at, bag(true, at)).isEmpty());   // restocked here, not yet pushed
        QCOMPARE(VisualizerSync::bagArchivePullChanges(QString(), bag(false, at)).fields.value("inInventory"), QVariant(true));
        QVERIFY(VisualizerSync::bagArchivePullChanges(QString(), bag(false, active)).isEmpty());  // finished here
        // First sight: a difference that predates sync is recorded, not acted on.
        c = VisualizerSync::bagArchivePullChanges(at, bag(true, neverSeen));
        QVERIFY(c.fields.isEmpty());
        QCOMPARE(c.seen.value("archived_at").toString(), at);

        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-10-05T08:30:00Z"), Qt::ISODate);
        QJsonValue sent;
        QVERIFY(VisualizerSync::bagArchiveForPush(bag(false, QString()), now, &sent));
        QCOMPARE(sent.toString(), QStringLiteral("2026-10-05T08:30:00Z"));
        QVERIFY(VisualizerSync::bagArchiveForPush(bag(true, at), now, &sent));
        QVERIFY(sent.isNull());
        QVERIFY(!VisualizerSync::bagArchiveForPush(bag(true, QString()), now, &sent));
        QVERIFY(!VisualizerSync::bagArchiveForPush(bag(false, at), now, &sent));
        QVERIFY(!VisualizerSync::bagArchiveForPush(bag(true, neverSeen), now, &sent));
    }

    void bag_pull_preserves_detail_invariants()
    {
        const QJsonObject remote{{"url", "https://example.org/new"}};
        QVariantMap bag{{"beanBaseData", R"({"link":"old","linkDead":true,"region":"South"})"},
                        {"visualizerSeen", R"({"url":"old"})"}};
        auto pull = VisualizerSync::bagFieldPullChanges(remote, bag);
        auto blob = QJsonDocument::fromJson(pull.fields.value("beanBaseData").toByteArray()).object();
        QCOMPARE(blob.value("link"), remote.value("url"));
        QCOMPARE(blob.value("region").toString(), QString("South"));
        QVERIFY(!blob.contains("linkDead"));
        bag["beanBaseData"] = "{bad";
        bag.remove("visualizerSeen");
        pull = VisualizerSync::bagFieldPullChanges(remote, bag);
        QVERIFY(!pull.fields.contains("beanBaseData"));
        QVERIFY(!pull.seen.contains("url"));
    }

    void bag_nameAndDateRoundTrip()
    {
        using namespace VisualizerSync;
        const QString original = "Original";
        const QString shared = "Both";
        const QString day = "2026-07-01";
        const QString editedDay = "2026-07-02";
        const QList<QJsonValue> names{QJsonValue::Undefined, QJsonValue::Null, " ", original, shared};
        for (const auto& localName : {original, shared, QString("Local")}) {
            for (const auto& name : names) {
                for (bool localDate : {false, true}) {
                    for (bool remoteDate : {false, true}) {
                        QVariantMap seen{{"name", original}, {"roast_date", day}};
                        QVariantMap bag{{"coffeeName", localName}, {"roastDate", localDate ? editedDay : day}};
                        auto saveSeen = [&] {
                            bag["visualizerSeen"] = QString::fromUtf8(
                                QJsonDocument(QJsonObject::fromVariantMap(seen)).toJson(QJsonDocument::Compact));
                        };
                        saveSeen();
                        QJsonObject remote{{"name", name}, {"roast_date", remoteDate ? editedDay : day}};
                        const auto pull = bagFieldPullChanges(remote, bag);
                        bag.insert(pull.fields);
                        seen.insert(pull.seen);
                        saveSeen();
                        const bool renamed = name.toString() == shared;
                        QCOMPARE(bag.value("coffeeName").toString(), localName == original && renamed ? shared : localName);
                        QCOMPARE(bag.value("roastDate").toString(), localDate || remoteDate ? editedDay : day);
                        QVariantMap sent;
                        const auto push = bagPushBody(bag, &sent);
                        const bool pushName = localName != original && !(renamed && localName == shared);
                        QCOMPARE(push.contains("name"), pushName);
                        if (pushName) QCOMPARE(push.value("name").toString(), localName);
                        QCOMPARE(push.contains("roast_date"), localDate && !remoteDate);
                        // After a successful PATCH, another round trip must be quiet.
                        for (auto it = push.begin(); it != push.end(); ++it)
                            remote.insert(it.key(), it.value());
                        seen.insert(sent);
                        saveSeen();
                        QVERIFY(bagFieldPullChanges(remote, bag).isEmpty());
                        QVERIFY(bagPushBody(bag, &sent).isEmpty());
                    }
                }
            }
        }
    }

    void bag_identity_from_account_detail()
    {
        using namespace VisualizerSync;
        const QString bagId = "aa000000-0000-4000-8000-000000000001";
        const QString roasterId = "bb000000-0000-4000-8000-000000000002";
        QJsonObject shot{{"coffee_bag_id", bagId}, {"bean_type", "Recipe title"}};
        QCOMPARE(remoteId(shot.value("coffee_bag_id")), bagId);
        QVERIFY(!remoteShotValues(shot).contains("beanType"));
        QVERIFY(remoteId(shot.value("missing")).isEmpty());
        QVERIFY(remoteId(QJsonValue::Null).isEmpty());
        QVERIFY(remoteId(bagId + "/other").isEmpty());
        QJsonObject detail{{"id", bagId}, {"roaster_id", roasterId}, {"name", "Original"},
                           {"archived_at", QJsonValue::Null}, {"roast_date", "2026-07-02"}};
        QJsonObject brand{{"id", roasterId}, {"name", "Roaster"}};
        QVERIFY(importedBag(detail, detail).isEmpty());
        const auto bag = importedBag(detail, brand);
        QVERIFY(bag.value("inInventory").toBool());
        QCOMPARE(bag.value("roasterName").toString(), QString("Roaster"));
        QCOMPARE(bagSeen(bag).value("name").toString(), QString("Original"));
        QVERIFY(bagFieldPullChanges(detail, bag).isEmpty());
        detail["name"] = " ";
        QVERIFY(bagFieldPullChanges(detail, bag).isEmpty());
        QVERIFY(importedBag(detail, brand).isEmpty());
        detail["name"] = "Original";
        detail.remove("archived_at");
        QVERIFY(importedBag(detail, brand).isEmpty());
    }

    // Bag fields sync off what Visualizer was last seen to hold: a change there
    // is taken when the field is unchanged here, a local edit (a clear included)
    // is never undone by Visualizer's older value, and a field never seen only
    // fills a local blank.
    void bag_pull_takes_only_changes_made_there()
    {
        auto seenJson = [](const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson()); };
        QJsonObject remote;
        remote.insert("frozen_date", "2026-10-02");
        remote.insert("defrosted_date", QJsonValue(QJsonValue::Null));   // Freeze clears it
        remote.insert("country", "Colombia");
        remote.insert("region", "Huila");
        remote.insert("notes", "<p>washed</p>");
        QVariantMap local{{"frozenDate", "2026-07-26"}, {"defrostDate", "2026-07-30"}, {"notes", QString()},
                          {"beanBaseData", QStringLiteral(R"({"region":"Nariño"})")}};

        // Never seen: blanks fill, set values stay, everything is recorded.
        VisualizerSync::BagPull c = VisualizerSync::bagFieldPullChanges(remote, local);
        QCOMPARE(c.fields.value("notes").toString(), QStringLiteral("washed"));
        QVERIFY(!c.fields.contains("frozenDate"));
        QJsonObject blob = QJsonDocument::fromJson(c.fields.value("beanBaseData").toString().toUtf8()).object();
        QCOMPARE(blob.value("origin").toString(), QStringLiteral("Colombia"));
        QCOMPARE(blob.value("region").toString(), QStringLiteral("Nariño"));
        QCOMPARE(c.seen.value("frozen_date").toString(), QStringLiteral("2026-10-02"));
        QVERIFY(!c.seen.contains("farm"));   // absent from the response: unknown, not recorded

        // Seen as it still is there: a local clear of the notes stays cleared.
        QJsonObject seen{{"frozen_date", "2026-10-02"}, {"defrosted_date", ""}, {"country", "Colombia"},
                         {"region", "Huila"}, {"notes", "washed"}};
        local.insert("visualizerSeen", seenJson(seen));
        c = VisualizerSync::bagFieldPullChanges(remote, local);
        QVERIFY(c.isEmpty());

        // Frozen there since: taken, with the defrost date it cleared.
        seen.insert("frozen_date", "2026-07-26");
        seen.insert("defrosted_date", "2026-07-30");
        local.insert("visualizerSeen", seenJson(seen));
        c = VisualizerSync::bagFieldPullChanges(remote, local);
        QCOMPARE(c.fields.value("frozenDate").toString(), QStringLiteral("2026-10-02"));
        QVERIFY(c.fields.contains("defrostDate"));
        QCOMPARE(c.fields.value("defrostDate").toString(), QString());

        // Region cleared there, unchanged here: removed from the blob.
        QJsonObject cleared = remote;
        cleared.insert("region", QJsonValue(QJsonValue::Null));
        QVariantMap seenLocal = local;
        seenLocal.insert("beanBaseData", QStringLiteral(R"({"origin":"Colombia","region":"Huila"})"));
        seenLocal.insert("visualizerSeen", seenJson(seen));
        c = VisualizerSync::bagFieldPullChanges(cleared, seenLocal);
        blob = QJsonDocument::fromJson(c.fields.value("beanBaseData").toString().toUtf8()).object();
        QVERIFY(!blob.contains("region"));
        QCOMPARE(blob.value("origin").toString(), QStringLiteral("Colombia"));

        // Changed on both sides: the local edit stays, and goes out on the next push.
        local.insert("defrostDate", "2026-08-15");
        c = VisualizerSync::bagFieldPullChanges(remote, local);
        QVERIFY(!c.fields.contains("defrostDate"));
        QCOMPARE(c.seen.value("defrosted_date").toString(), QString());
    }

    // A note uploaded before uploads escaped Markdown came back rendered; that
    // is the same note, not an edit made on Visualizer.
    void legacy_markdown_notes_are_not_an_edit()
    {
        QVERIFY(VisualizerNotes::sameNotes(QStringLiteral("1. finer\n*very* sour"),
                                           QStringLiteral("<ol><li>finer<br><em>very</em> sour</li></ol>")));
        QVERIFY(!VisualizerNotes::sameNotes(QStringLiteral("finer"), QStringLiteral("<p>coarser</p>")));
        // Near misses: words, not markup, differ.
        QVERIFY(!VisualizerNotes::sameNotes(QStringLiteral("1. finer"), QStringLiteral("<ol><li>coarser</li></ol>")));
        QVERIFY(!VisualizerNotes::sameNotes(QStringLiteral("a b"), QStringLiteral("<p>ab</p>")));
        // "<3" is text, not a tag.
        QCOMPARE(VisualizerNotes::htmlToPlain(QStringLiteral("<3 this")), QStringLiteral("<3 this"));
    }
};

QTEST_GUILESS_MAIN(TstVisualizerShotParse)
#include "tst_visualizershotparse.moc"
