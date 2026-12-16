#include <QtTest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimeZone>

#include "network/visualizeruploader.h"
#include "history/shotprojection.h"
#include "network/visualizernotes.h"
#include "network/visualizersync.h"

// Guards the mix temperature goal in the shot JSON uploaded to Visualizer.
//
// The load-bearing rule: interpolateGoalData() returns an array of ZEROS when
// handed an empty goal vector. Emitting `mix_goal` unconditionally would upload
// a flat 0 °C goal line for every shot recorded before this series existed, and
// for every shot imported from a de1app .shot file (de1app has no
// espresso_temperature_mix_goal vector at all). Visualizer treats a MISSING
// mix_goal as legacy data and draws nothing — so absent must mean absent.
class tst_VisualizerMixGoal : public QObject {
    Q_OBJECT

private:
    static QVariantList series(const QVector<QPointF>& pts) {
        QVariantList out;
        for (const auto& p : pts) {
            QVariantMap m;
            m["x"] = p.x();
            m["y"] = p.y();
            out.append(m);
        }
        return out;
    }

    // A minimal projection with a 3-sample timeline. Pressure is the master
    // timeline every other series interpolates onto.
    static ShotProjection baseProjection() {
        ShotProjection p;
        p.pressure = series({{0.0, 6.0}, {1.0, 9.0}, {2.0, 9.0}});
        p.flow = series({{0.0, 1.0}, {1.0, 2.0}, {2.0, 2.2}});
        p.temperature = series({{0.0, 92.0}, {1.0, 92.1}, {2.0, 92.2}});
        p.temperatureGoal = series({{0.0, 92.0}, {1.0, 92.0}, {2.0, 92.0}});
        return p;
    }

    static QJsonObject temperatureOf(const ShotProjection& p) {
        QByteArray json = VisualizerUploader::buildHistoryShotJson(p);
        return QJsonDocument::fromJson(json).object()["temperature"].toObject();
    }

private slots:
    void init() { QTest::failOnWarning(); }

    void historyUploadIncludesMixGoalWhenPresent() {
        ShotProjection p = baseProjection();
        p.temperatureMixGoal = series({{0.0, 94.0}, {1.0, 94.0}, {2.0, 94.0}});

        QJsonObject temp = temperatureOf(p);

        QVERIFY(temp.contains("mix_goal"));
        QJsonArray mixGoal = temp["mix_goal"].toArray();
        // Must line up with the elapsed timeline, which comes from pressure.
        QCOMPARE(mixGoal.size(), 3);
        QVERIFY(qAbs(mixGoal[0].toDouble() - 94.0) < 0.01);
    }

    void historyUploadOmitsMixGoalWhenAbsent() {
        ShotProjection p = baseProjection();  // no temperatureMixGoal

        QJsonObject temp = temperatureOf(p);

        // Absent, NOT a zero-filled array — see the class comment.
        QVERIFY(!temp.contains("mix_goal"));
    }

    void historyUploadStillCarriesBasketGoal() {
        ShotProjection p = baseProjection();
        p.temperatureMixGoal = series({{0.0, 94.0}, {1.0, 94.0}, {2.0, 94.0}});

        QJsonObject temp = temperatureOf(p);

        // temperature.goal is SetHeadTemp and must not be displaced by mix_goal:
        // Visualizer labels it "Basket Temperature Goal".
        QVERIFY(temp.contains("goal"));
        QVERIFY(qAbs(temp["goal"].toArray()[0].toDouble() - 92.0) < 0.01);
    }

    // A missing `mix` key silently drops the measured mix line from the upload.
    void historyUploadIncludesMeasuredMixWhenPresent() {
        ShotProjection p = baseProjection();
        p.temperatureMix = series({{0.0, 90.0}, {1.0, 90.5}, {2.0, 90.7}});

        QJsonObject temp = temperatureOf(p);

        QVERIFY(temp.contains("mix"));
        QCOMPARE(temp["mix"].toArray().size(), 3);
    }

    void historyUploadOmitsMeasuredMixWhenAbsent() {
        ShotProjection p = baseProjection();

        QJsonObject temp = temperatureOf(p);

        QVERIFY(!temp.contains("mix"));
    }

    // Visualizer's upload parser reads the barista from settings.my_name only
    // (Parsers::Base#build_shot). Notes stay as typed here: this builder also
    // writes local exports, so the Markdown escaping happens at upload.
    void historyUploadSendsBaristaAsMyName() {
        ShotProjection p = baseProjection();
        p.barista = QStringLiteral("Jeff");
        p.espressoNotes = QStringLiteral("*very* sour");
        const QJsonObject root = QJsonDocument::fromJson(VisualizerUploader::buildHistoryShotJson(p)).object();
        const QJsonObject settings = root["app"].toObject()["data"].toObject()["settings"].toObject();
        QCOMPARE(settings["my_name"].toString(), QStringLiteral("Jeff"));
        QCOMPARE(settings["espresso_notes"].toString(), QStringLiteral("*very* sour"));
        QCOMPARE(VisualizerNotes::escapeMarkdown(p.espressoNotes), QStringLiteral("\\*very\\* sour"));
    }

    // An automatic update sends only the fields edited here, so an edit made on
    // visualizer.coffee to any other field survives it; a field it does send
    // carries a local clear as null, and notes go as HTML.
    void updateBodyCarriesOnlyTheGivenFields() {
        ShotProjection p = baseProjection();
        p.beanBrand = QStringLiteral("Sweet Bloom");
        p.enjoyment0to100 = 0;
        p.espressoNotes = QStringLiteral("sour\ntry finer");
        const QJsonObject body = VisualizerUploader::buildShotUpdateBody(
            p, VisualizerSync::Enjoyment | VisualizerSync::EspressoNotes);
        QCOMPARE(body.keys(), (QStringList{"espresso_enjoyment", "espresso_notes"}));
        QVERIFY(body["espresso_enjoyment"].isNull());
        QCOMPARE(body["espresso_notes"].toString(), QStringLiteral("<p>sour<br>try finer</p>"));
        QVERIFY(VisualizerUploader::buildShotUpdateBody(p, VisualizerSync::kAllFields).contains("bean_brand"));
    }

    // A re-pointed shot follows its bag's Visualizer bag, or is unlinked, always
    // with its own bean and canonical id: an account without Coffee Management
    // (or one not yet known to have it) drops coffee_bag_id and keeps the bean.
    void repointedShotLinksOrUnlinks() {
        namespace VS = VisualizerSync;
        ShotProjection p = baseProjection();
        p.beanBrand = QStringLiteral("Onyx");
        p.beanType = QStringLiteral("Geometry");
        const QJsonObject relink = VisualizerUploader::buildShotUpdateBody(p, VS::CoffeeBag, "viz-b");
        QCOMPARE(relink["coffee_bag_id"].toString(), QStringLiteral("viz-b"));
        QCOMPARE(relink["bean_brand"].toString(), QStringLiteral("Onyx"));
        QVERIFY(relink.contains("canonical_coffee_bag_id") && relink["canonical_coffee_bag_id"].isNull());
        QVERIFY(!VisualizerUploader::buildShotUpdateBody(p, VS::kAllFields, "viz-b").contains("coffee_bag_id"));

        const QJsonObject unlink = VisualizerUploader::buildShotUpdateBody(p, VS::CoffeeBag, QString());
        QVERIFY(unlink.contains("coffee_bag_id") && unlink["coffee_bag_id"].isNull());
        QCOMPARE(unlink["bean_brand"].toString(), QStringLiteral("Onyx"));
        QCOMPARE(unlink["bean_type"].toString(), QStringLiteral("Geometry"));
        QVERIFY(unlink.contains("canonical_coffee_bag_id") && unlink["canonical_coffee_bag_id"].isNull());

        p.beanBaseJson = QStringLiteral(R"({"visualizerCanonicalId":"canon-1","roasterName":"Onyx","roastName":"Geometry"})");
        QCOMPARE(VisualizerUploader::buildShotUpdateBody(p, VS::CoffeeBag, "viz-b")["canonical_coffee_bag_id"].toString(),
                 QStringLiteral("canon-1"));

        // A cleared bean is sent cleared.
        ShotProjection cleared = baseProjection();
        const QJsonObject none = VisualizerUploader::buildShotUpdateBody(cleared, VS::CoffeeBag, QString());
        QVERIFY(none["coffee_bag_id"].isNull() && none["bean_brand"].isNull() && none["canonical_coffee_bag_id"].isNull());
    }

    // The upload read-back keeps a bag's one Visualizer bag: a shot Visualizer
    // filed elsewhere follows the bag, and a first link must match the bag's
    // current values the way Visualizer matches (case, spacing, the same day).
    void readBackKeepsTheBagsLink() {
        using RB = VisualizerUploader::ReadBack;
        const QVariantMap beforeRename{{"beanBrand", "Onyx"}, {"beanType", "Peru Honey"}, {"roastDate", "2026-07-04"}};
        QVariantMap bag{{"roasterName", "Onyx"}, {"coffeeName", "Peru Honey V2"}, {"roastDate", "2026-07-04"},
                        {"visualizerBagId", "viz-a"}};
        QCOMPARE(VisualizerUploader::decideReadBack(bag, "viz-a", beforeRename), RB::Enrich);
        QCOMPARE(VisualizerUploader::decideReadBack(bag, "viz-old", beforeRename), RB::RelinkShotToOwnBag);
        bag["visualizerBagId"] = QString();
        QCOMPARE(VisualizerUploader::decideReadBack(bag, "viz-old", beforeRename), RB::FindOrCreateMatching);
        const QVariantMap current{{"beanBrand", " onyx"}, {"beanType", "peru  HONEY v2"}, {"roastDate", "2026-07-04"}};
        QCOMPARE(VisualizerUploader::decideReadBack(bag, "viz-new", current), RB::LinkBagToServerBag);
        // de1app's "--" is no roast date to Visualizer too (date_parseable.rb).
        QVariantMap undated = bag;
        undated["roastDate"] = QStringLiteral("--");
        QCOMPARE(VisualizerUploader::decideReadBack(undated, "viz-new", QVariantMap{{"beanBrand", "Onyx"},
                                                    {"beanType", "Peru Honey V2"}, {"roastDate", ""}}),
                 RB::LinkBagToServerBag);
    }

    // A verified first link must preserve local fields on the first pull.
    void firstLinkKeepsUnseenDetails() {
        namespace VS = VisualizerSync;
        QVariantMap bag{{"id", 7}, {"roasterName", "Onyx"}, {"coffeeName", "Peru Honey V2"},
                        {"roastDate", "2026-07-04"}, {"roastLevel", "Light"}, {"visualizerBagId", "viz-gone"},
                        {"visualizerSeen", R"({"roast_level":"Light"})"}};
        QVariantMap relinked = bag;
        relinked.insert(VisualizerUploader::firstLinkFields(bag, "viz-new", "roaster-1"));
        QCOMPARE(relinked.value("visualizerBagId").toString(), QStringLiteral("viz-new"));
        QVERIFY(!VS::bagFieldPullChanges(QJsonObject{{"roast_level", "Dark"}}, relinked).fields.contains("roastLevel"));
        // The name matched Visualizer's way, so it is not pushed as a rename.
        QVariantMap sent;
        QVERIFY(!VS::bagPushBody(relinked, &sent).contains("name"));

        const QVariantMap older{{"beanBrand", "Onyx"}, {"beanType", "Peru Honey"}, {"roastDate", "2026-07-04"}};
        relinked["visualizerBagId"] = QString();
        QCOMPARE(VisualizerUploader::decideReadBack(relinked, "viz-old", older),
                 VisualizerUploader::ReadBack::FindOrCreateMatching);
    }

    // Creating and adopting a bag's Visualizer bag: the roast day as Visualizer
    // reads it, a finished bag archived, and a name matched Visualizer's way
    // never pushed as a rename.
    void bagCreateAndAdopt() {
        namespace VS = VisualizerSync;
        const QDateTime now(QDate(2026, 12, 1), QTime(17, 0), QTimeZone::UTC);
        QVariantMap bag{{"roasterName", "Onyx"}, {"coffeeName", "Peru Honey V2"}, {"roastDate", "12.15.2025"},
                        {"inInventory", true}, {"visualizerSeen", R"({"archived_at":"2026-01-01T00:00:00Z"})"}};
        QJsonObject body = VisualizerUploader::buildBagCreateBody(bag, "roaster-1", now);
        QCOMPARE(body["roast_date"].toString(), QStringLiteral("2025-12-15"));
        QVERIFY(!body.contains("archived_at"));
        bag["roastDate"] = QStringLiteral("--");
        bag["inInventory"] = false;
        body = VisualizerUploader::buildBagCreateBody(bag, "roaster-1", now);
        QVERIFY(!body.contains("roast_date"));
        QCOMPARE(body["archived_at"].toString(), QStringLiteral("2026-12-01T17:00:00Z"));

        const QJsonObject found{{"name", "peru  honey v2"}, {"roast_date", QJsonValue::Null}};
        bag["visualizerSeen"] = QString::fromUtf8(
            QJsonDocument(QJsonObject::fromVariantMap(VisualizerUploader::adoptedBagSeen(found, bag))).toJson());
        QVariantMap sent;
        QVERIFY(!VS::bagPushBody(bag, &sent).contains("name"));

        // Only values both sides hold are seen: a value set only there is not
        // cleared, one set here and differing is sent, and notes that read the
        // same are not rewritten.
        QVariantMap adopting{{"roasterName", "Onyx"}, {"coffeeName", "Peru Honey V2"}, {"frozenDate", "2026-11-16"},
                             {"notes", "Fruity roaster"}, {"inInventory", false}};
        const QJsonObject there{{"name", "Peru Honey V2"}, {"roast_level", "Light"}, {"frozen_date", "2026-11-01"},
                                {"notes", "<p>Fruity roaster</p>"}, {"archived_at", QJsonValue::Null}};
        adopting["visualizerSeen"] = QString::fromUtf8(
            QJsonDocument(QJsonObject::fromVariantMap(VisualizerUploader::adoptedBagSeen(there, adopting))).toJson());
        const QJsonObject push = VS::bagPushBody(adopting, &sent);
        QCOMPARE(push.keys(), QStringList{"frozen_date"});
        QJsonValue archive;
        QVERIFY(VS::bagArchiveForPush(adopting, now, &archive));

        // A legacy display date naming the day Visualizer holds is no edit; sent
        // raw, Visualizer would cast it to nil and clear every linked shot's date.
        bag["roastDate"] = QStringLiteral("12.15.2025");
        bag["visualizerSeen"] = QStringLiteral(R"({"roast_date":"2025-12-15"})");
        QVERIFY(!VS::bagPushBody(bag, &sent).contains("roast_date"));
    }
};

QTEST_MAIN(tst_VisualizerMixGoal)
#include "tst_visualizermixgoal.moc"
