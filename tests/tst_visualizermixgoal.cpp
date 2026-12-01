#include <QtTest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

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

    // A re-pointed shot follows its bag's Visualizer bag, or is unlinked with its
    // own bean and canonical id; coffee_bag_id goes only with Coffee Management on.
    void repointedShotLinksOrUnlinks() {
        namespace VS = VisualizerSync;
        ShotProjection p = baseProjection();
        p.beanBrand = QStringLiteral("Onyx");
        p.beanType = QStringLiteral("Geometry");
        const QJsonObject relink = VisualizerUploader::buildShotUpdateBody(p, VS::CoffeeBag, true, "viz-b");
        QCOMPARE(relink["coffee_bag_id"].toString(), QStringLiteral("viz-b"));
        QVERIFY(!VisualizerUploader::buildShotUpdateBody(p, VS::kAllFields, true, "viz-b").contains("coffee_bag_id"));

        const QJsonObject unlink = VisualizerUploader::buildShotUpdateBody(p, VS::CoffeeBag, true, QString());
        QVERIFY(unlink.contains("coffee_bag_id") && unlink["coffee_bag_id"].isNull());
        QCOMPARE(unlink["bean_brand"].toString(), QStringLiteral("Onyx"));
        QCOMPARE(unlink["bean_type"].toString(), QStringLiteral("Geometry"));
        QVERIFY(unlink.contains("canonical_coffee_bag_id") && unlink["canonical_coffee_bag_id"].isNull());

        p.beanBaseJson = QStringLiteral(R"({"visualizerCanonicalId":"canon-1","roasterName":"Onyx","roastName":"Geometry"})");
        const QJsonObject cmOff = VisualizerUploader::buildShotUpdateBody(p, VS::CoffeeBag, false, "viz-b");
        QVERIFY(!cmOff.contains("coffee_bag_id"));
        QCOMPARE(cmOff["canonical_coffee_bag_id"].toString(), QStringLiteral("canon-1"));
        QCOMPARE(cmOff["bean_brand"].toString(), QStringLiteral("Onyx"));

        // A cleared bean is sent cleared.
        ShotProjection cleared = baseProjection();
        const QJsonObject none = VisualizerUploader::buildShotUpdateBody(cleared, VS::CoffeeBag, true, QString());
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
    }
};

QTEST_MAIN(tst_VisualizerMixGoal)
#include "tst_visualizermixgoal.moc"
