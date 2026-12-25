#include <QtQuickTest/quicktest.h>
#include <QAccessible>
#include <QAbstractItemModel>
#include <QDirIterator>
#include <QFile>
#include <QFontDatabase>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <algorithm>
#include <memory>


static QString qmlBlock(const QString& source, const QString& marker)
{
    const qsizetype start = source.indexOf(marker);
    if (start < 0) return {};
    int depth = 0;
    for (qsizetype i = source.indexOf('{', start); i >= 0 && i < source.size(); ++i) {
        if (source[i] == '{') ++depth;
        else if (source[i] == '}' && --depth == 0) return source.mid(start, i - start + 1);
    }
    return {};
}

class NumericAccessibilityRegression : public QObject
{
    Q_OBJECT
private slots:
    void init() { QTest::failOnWarning(); }
    void hostEchoesAndCommittedSteps();
    void boxTextsFollowTheShownNumber();
    void stringBrowserRefreshRetainsRowsAndAcceptsDeferredChanges();
    void stringBrowserEditingRowSurvivesScrollingOffscreen();
    void aStopDoesNotWaitForAStart();
};

void NumericAccessibilityRegression::aStopDoesNotWaitForAStart()
{
    QFile file(QFINDTESTDATA("../qml/components/MachineFeatureWrite.qml"));
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    QString write = qmlBlock(QString::fromUtf8(file.readAll()), QStringLiteral("QtObject {"));
    write.replace(QStringLiteral("MachineFeaturesService"), QStringLiteral("root.service"));
    write.replace(QStringLiteral("TranslationManager"), QStringLiteral("root"));
    const QString fixture = QStringLiteral(R"(
import QtQml
QtObject {
    id: root
    property var sent: []
    property int failures: 0
    function translate(key, fallback) { return fallback }
    property QtObject service: QtObject {
        property bool ready: true
        property var snapshot: ({})
        signal operationCompleted(string requestId, string operation, bool success, var result, string reason)
        function execute(feature, operation, args) { root.sent.push(operation); return "" + root.sent.length }
    }
    property QtObject write: %1
    function run() {
        write.feature = "scaleCalibration"
        write.failed.connect(() => ++failures)
        write.submit("start", {})
        write.submit("start", {})
        write.submitNow("cancel", {})
        service.operationCompleted("1", "start", false, null, "notTaken")
        const waiting = write.busy
        service.operationCompleted("2", "cancel", true, null, "")
        return [sent.join(), failures, waiting, write.busy].join(" ")
    }
})").arg(write.replace(QStringLiteral("required property string feature"),
                       QStringLiteral("property string feature")));
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(fixture.toUtf8(), QUrl());
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    QVariant result;
    QVERIFY(QMetaObject::invokeMethod(object.get(), "run", Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toString(), QStringLiteral("start,cancel 0 true false"));
}

void NumericAccessibilityRegression::hostEchoesAndCommittedSteps()
{
    QFile file(QFINDTESTDATA("../qml/components/ValueInput.qml"));
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString source = QString::fromUtf8(file.readAll());
    const qsizetype headerStart = source.indexOf(QStringLiteral("    property real value: 0"));
    const qsizetype headerEnd = source.indexOf(QStringLiteral("    activeFocusOnTab: true"), headerStart);
    const qsizetype semanticsStart = source.indexOf(QStringLiteral("    Accessible.role: Accessible.Slider"));
    const qsizetype semanticsEnd = source.indexOf(QStringLiteral("    Keys.onUpPressed:"), semanticsStart);
    const qsizetype popupStart = source.lastIndexOf(QStringLiteral("                            Item {"),
        source.indexOf(QStringLiteral("id: popupValueContainer")));
    const qsizetype popupEnd = source.indexOf(QStringLiteral("Keys.onEscapePressed: scrubberPopup.close()"), popupStart);
    QVERIFY(headerStart >= 0 && headerEnd > headerStart);
    QVERIFY(semanticsStart >= 0 && semanticsEnd > semanticsStart);
    QVERIFY(popupStart >= 0 && popupEnd > popupStart);

    // Run the shipping state/handlers and both slider interfaces. Only the
    // unrelated visual tree, translation and Theme tokens are fixture inputs.
    QString header = source.mid(headerStart, headerEnd - headerStart);
    header.replace(QStringLiteral("property real value: 0"), QStringLiteral("property real value: hostValue"));
    header.replace(QStringLiteral("property bool saving: false"), QStringLiteral("property bool saving: hostSaving"));
    QString semantics = source.mid(semanticsStart, semanticsEnd - semanticsStart);
    QString popup = source.mid(popupStart, popupEnd - popupStart);
    QString editor = qmlBlock(source, QStringLiteral("function commitText("));
    editor.replace(QStringLiteral("Keyboard.commit()"), QStringLiteral("root.flushInput()"));
    popup += QStringLiteral("TextInput { objectName: 'numericEditor'\n") + editor + QStringLiteral("\n}\n}");
    QString functions;
    for (const QString& name : {QStringLiteral("gearToStep"), QStringLiteral("adjustValue"),
                                QStringLiteral("adjustValueWithStep")})
        functions += qmlBlock(source, QStringLiteral("function %1(").arg(name)) + QLatin1Char('\n');
    for (QString* block : {&header, &semantics, &popup, &functions}) {
        block->replace(QStringLiteral("TranslationManager"), QStringLiteral("root.translator"));
        block->replace(QStringLiteral("Theme."), QStringLiteral("root.themeMock."));
        block->replace(QStringLiteral("AccessibilityManager"), QStringLiteral("root.accessibilityMock"));
    }

    struct NumericEvent {
        QPointer<QObject> object;
        QVariant value;
        QAccessible::Id id;
        int child;
        QPointer<QObject> resolvedObject;
    };
    static QList<NumericEvent> events;
    events.clear();
    const bool wasActive = QAccessible::isActive();
    QAccessible::setActive(true);
    const auto oldHandler = QAccessible::installUpdateHandler([](QAccessibleEvent* event) {
        if (event->type() == QAccessible::ValueChanged) {
            // Cocoa resolves uniqueId(), not just accessibleInterface()
            // (qtbase/src/plugins/platforms/cocoa/qcocoaaccessibility.mm:29–35).
            // The interface event constructor could pass the old recorder but
            // fail this resolution by interpreting its ID as a child index.
            const auto id = event->uniqueId();
            auto* resolved = QAccessible::accessibleInterface(id);
            events.append({event->object(), static_cast<QAccessibleValueChangeEvent*>(event)->value(),
                           id, event->child(), resolved ? resolved->object() : nullptr});
        }
    });
    const auto restoreAccessibility = qScopeGuard([oldHandler, wasActive] {
        QAccessible::installUpdateHandler(oldHandler);
        QAccessible::setActive(wasActive);
        events.clear();
    });

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(QStringLiteral(R"QML(
        import QtQuick
        import QtQuick.Layouts
        Item {
            id: root
            function flushInput() {}
            property real hostValue: 200
            property bool echo: false
            property bool hostSaving: false
            property bool slowSave: false
            property real saved: -1
            property int modifications: 0
            property int commits: 0
            property real requested: -1
            property QtObject themeMock: QtObject {
                property color textColor: "black"
                property color primaryColor: "blue"
                function scaled(value) { return value }
                function scaledBase(value) { return value }
            }
            property QtObject translator: QtObject {
                function translate(key, fallback) { return fallback }
            }
            property QtObject accessibilityMock: QtObject { property bool enabled: false }
            %1
            %2
            onValueModified: function(next) {
                ++modifications
                requested = next
                if (echo) hostValue = next
            }
            onValueCommitted: function(next) {
                ++commits
                requested = saved = next
                if (slowSave) hostSaving = true
            }
            Item {
                id: popupContent
                property int currentGear: 0
                property bool editMode: false
                function adjust(steps) { root.adjustValueWithStep(steps, root.gearToStep(currentGear)) }
                %3
            }
            %4
        }
    )QML").arg(header, semantics, popup, functions).toUtf8(), QUrl());
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("to"), 1000.0}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto* popupItem = object->findChild<QQuickItem*>();
    QVERIFY(popupItem);
    // The first child is popupContent; its child is the shipping slider body.
    popupItem = popupItem->findChild<QQuickItem*>();
    QVERIFY(popupItem);
    auto* iface = QAccessible::queryAccessibleInterface(object.get());
    auto* popupIface = QAccessible::queryAccessibleInterface(popupItem);
    QVERIFY(iface && popupIface && iface->valueInterface() && popupIface->valueInterface());
    QCOMPARE(iface->role(), QAccessible::Slider);
    QCOMPARE(popupIface->role(), QAccessible::Slider);
    const auto sawValue = [&](QObject* target, double value) {
        return std::any_of(events.cbegin(), events.cend(), [=](const NumericEvent& event) {
            return event.object == target && event.value.toDouble() == value
                && event.id != 0 && event.child == -1 && event.resolvedObject == target;
        });
    };
    const auto eventsFor = [&](QObject* target) {
        return std::count_if(events.cbegin(), events.cend(),
                             [=](const NumericEvent& event) { return event.object == target; });
    };
    // Qt sends the bound starting value itself; a second sender would repeat it.
    QVERIFY(sawValue(object.get(), 200));
    QVERIFY(sawValue(popupItem, 200));
    QCOMPARE(eventsFor(object.get()), 1);
    QCOMPARE(eventsFor(popupItem), 1);
    QCOMPARE(popupIface->valueInterface()->minimumValue().toDouble(), 0.0);
    QCOMPARE(popupIface->valueInterface()->maximumValue().toDouble(), 1000.0);
    for (const double value : {500.0, 200.0, 40.0, 80.0}) {
        events.clear();
        QVERIFY(object->setProperty("hostValue", value));
        QVERIFY(sawValue(object.get(), value));
        QVERIFY(sawValue(popupItem, value));
        // Qt sends these itself; a second sender makes a screen reader repeat the value.
        QCOMPARE(eventsFor(object.get()), 1);
        QCOMPARE(eventsFor(popupItem), 1);
        QCOMPARE(iface->valueInterface()->currentValue().toDouble(), value);
        QCOMPARE(popupIface->valueInterface()->currentValue().toDouble(), value);
    }
    QCOMPARE(object->property("modifications").toInt(), 0);
    QCOMPARE(object->property("commits").toInt(), 0);

    events.clear();
    iface->actionInterface()->doAction(QAccessibleActionInterface::increaseAction());
    QCOMPARE(object->property("requested").toDouble(), 81.0);
    QCOMPARE(object->property("modifications").toInt(), 1);
    QCOMPARE(object->property("commits").toInt(), 1);
    QCOMPARE(iface->valueInterface()->currentValue().toDouble(), 80.0); // Await host echo.
    QVERIFY(!sawValue(object.get(), 81));
    QVERIFY(object->setProperty("hostValue", 81.0));
    QVERIFY(sawValue(object.get(), 81)); // The consumer binding survived the action.
    QVERIFY(object->setProperty("echo", true));
    iface->actionInterface()->doAction(QAccessibleActionInterface::decreaseAction());
    QCOMPARE(object->property("hostValue").toDouble(), 80.0);
    QCOMPARE(object->property("commits").toInt(), 2);

    QVERIFY(popupItem->parent()->setProperty("currentGear", 1));
    QCOMPARE(popupIface->valueInterface()->minimumStepSize().toDouble(), 10.0);
    popupIface->actionInterface()->doAction(QAccessibleActionInterface::increaseAction());
    QCOMPARE(object->property("hostValue").toDouble(), 90.0);
    QCOMPARE(object->property("commits").toInt(), 3);
    popupIface->actionInterface()->doAction(QAccessibleActionInterface::decreaseAction());
    QCOMPARE(object->property("hostValue").toDouble(), 80.0);
    QCOMPARE(object->property("commits").toInt(), 4);
    QVERIFY(object->setProperty("hostValue", 1000.0));
    iface->actionInterface()->doAction(QAccessibleActionInterface::increaseAction());
    QCOMPARE(object->property("commits").toInt(), 4); // A pinned step is a no-op.

    auto* editorItem = object->findChild<QQuickItem*>("numericEditor");
    QVERIFY(editorItem);
    QVERIFY(object->setProperty("stepSize", 0.1));
    const auto enter = [&](const QString& input) {
        return editorItem->setProperty("text", input)
            && QMetaObject::invokeMethod(editorItem, "commitText");
    };
    QVERIFY(enter("18,5"));
    QCOMPARE(object->property("hostValue").toDouble(), 18.5);
    QVERIFY(enter(" 19.5 "));
    QCOMPARE(object->property("hostValue").toDouble(), 19.5);
    QVERIFY(enter("18,5g"));
    QVERIFY(enter("18,5.2"));
    QVERIFY(enter(""));
    QCOMPARE(object->property("commits").toInt(), 6);

    // A host that takes a while to save, as over the network.
    const auto commits = [&] { return object->property("commits").toInt(); };
    const auto saved = [&] { return object->property("saved").toDouble(); };
    const auto shown = [&] { return object->property("effectiveValue").toDouble(); };
    const auto tap = [&] { iface->actionInterface()->doAction(QAccessibleActionInterface::increaseAction()); };
    QVERIFY(object->setProperty("stepSize", 1.0));
    QVERIFY(object->setProperty("echo", false));
    QVERIFY(object->setProperty("hostValue", 50.0));
    QVERIFY(object->setProperty("slowSave", true));

    // Four quick taps: the first goes out, the rest follow as one save with the latest number.
    for (int i = 0; i < 4; ++i)
        tap();
    QCOMPARE(commits(), 7);
    QCOMPARE(saved(), 51.0);
    QCOMPARE(shown(), 54.0);
    QVERIFY(object->setProperty("hostValue", 51.0));
    QCOMPARE(shown(), 54.0); // The first save's echo does not undo the later taps.
    QVERIFY(object->setProperty("hostSaving", false));
    QTRY_COMPARE(commits(), 8);
    QCOMPARE(saved(), 54.0);
    QVERIFY(object->setProperty("hostValue", 54.0));
    QVERIFY(object->setProperty("hostSaving", false));
    QCoreApplication::sendPostedEvents();
    QCOMPARE(commits(), 8);
    QCOMPARE(shown(), 54.0);

    // A refused save: back to the host's number.
    tap();
    QCOMPARE(shown(), 55.0);
    QVERIFY(object->setProperty("hostSaving", false));
    QTRY_COMPARE(shown(), 54.0);
    QCOMPARE(commits(), 9);

    // The box now shows another row: a waiting number is not written there.
    tap();
    tap();
    QVERIFY(object->setProperty("hostValue", 20.0));
    QCOMPARE(shown(), 20.0);
    QVERIFY(object->setProperty("hostSaving", false));
    QCoreApplication::sendPostedEvents();
    QCOMPARE(commits(), 10);

    // Whole Celsius shown in Fahrenheit: each press moves it by one degree Celsius.
    QVERIFY(object->setProperty("slowSave", false));
    QVERIFY(object->setProperty("stepSize", 1.8));
    const auto celsiusAfter = [&](int celsius, const QString& press) {
        object->setProperty("hostValue", celsius * 1.8 + 32);
        iface->actionInterface()->doAction(press);
        return qRound((object->property("requested").toDouble() - 32) / 1.8);
    };
    for (int celsius = 1; celsius <= 100; ++celsius) {
        QCOMPARE(celsiusAfter(celsius, QAccessibleActionInterface::increaseAction()), celsius + 1);
        QCOMPARE(celsiusAfter(celsius, QAccessibleActionInterface::decreaseAction()), celsius - 1);
    }
}

// displayText computed from `value` shows the old number during a drag and while saving.
void NumericAccessibilityRegression::boxTextsFollowTheShownNumber()
{
    static const QRegularExpression displayText(QStringLiteral(
        R"(displayText:(.*?)(?=\n\s*[\w.]+:\s|;\s*[\w.]+:\s|\n\s*\}\n))"),
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression laggingValue(QStringLiteral(R"((?<![\w.])value\b)"));
    const QString qmlDir = QFINDTESTDATA("../qml");
    QVERIFY(!qmlDir.isEmpty());
    int texts = 0;
    QDirIterator files(qmlDir, {QStringLiteral("*.qml")}, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile file(files.next());
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString source = QString::fromUtf8(file.readAll());
        for (qsizetype at = source.indexOf(QStringLiteral("ValueInput {")); at >= 0;
             at = source.indexOf(QStringLiteral("ValueInput {"), at + 1)) {
            const auto text = displayText.match(qmlBlock(source.mid(at), QStringLiteral("ValueInput {")));
            if (!text.hasMatch())
                continue;
            ++texts;
            QVERIFY2(!laggingValue.match(text.captured(1)).hasMatch(),
                     qPrintable(file.fileName() + QStringLiteral(": displayText must use effectiveValue:")
                                + text.captured(1)));
        }
    }
    QVERIFY(texts > 30);
}

void NumericAccessibilityRegression::stringBrowserRefreshRetainsRowsAndAcceptsDeferredChanges()
{
    QFile file(QFINDTESTDATA("../qml/pages/settings/StringBrowserPage.qml"));
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    // Execute the shipping model, with only its service and viewport supplied by
    // the fixture. A no-op finish must not remove/recreate the edited delegate.
    QString modelSource = qmlBlock(QString::fromUtf8(file.readAll()), QStringLiteral("ListModel {"));
    QVERIFY(!modelSource.isEmpty());
    modelSource.replace(QStringLiteral("LanguageService."), QStringLiteral("hostMock."));
    modelSource.replace(QStringLiteral("stringEditor."), QStringLiteral("editorMock."));
    modelSource.replace(QStringLiteral("stringBrowserPage."), QStringLiteral("root."));
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(QStringLiteral(R"QML(
        import QtQuick
        Item {
            id: root
            width: 400; height: 240
            property var rows: []
            property bool editing: false
            property bool loading: false
            function trace(eventName, details) {}
            QtObject {
                id: hostMock
                property bool stringsLoading: root.loading
                property var stringsContext: ({language: "en", revision: 1, sourceId: "fixture"})
                property var strings: root.rows
            }
            QtObject {
                id: editorMock
                function acceptRefresh(context) { return !root.editing }
            }
            %1
            ListView {
                id: stringListView
                anchors.fill: parent
                model: stringModel
                delegate: Text {
                    required property int index
                    required property string fallback
                    width: 400; height: 40 + index % 3 * 20
                    text: fallback
                }
            }
        }
    )QML").arg(modelSource).toUtf8(), QUrl());
    QVariantList rows;
    for (int i = 0; i < 30; ++i)
        rows.append(QVariantMap{{QStringLiteral("key"), QString::number(i)},
                                {QStringLiteral("fallback"), QStringLiteral("Row %1").arg(i)},
                                {QStringLiteral("translation"), QString()},
                                {QStringLiteral("aiTranslation"), QString()},
                                {QStringLiteral("isTranslated"), false},
                                {QStringLiteral("isAiGenerated"), false}});
    std::unique_ptr<QObject> object(component.createWithInitialProperties({{QStringLiteral("rows"), rows}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto* model = object->findChild<QAbstractItemModel*>();
    QVERIFY(model);
    const QJSValue modelObject = engine.newQObject(model);
    const auto refresh = [&](const QString& reason) {
        const QJSValue result = modelObject.property(QStringLiteral("refresh"))
            .callWithInstance(modelObject, {reason});
        return !result.isError();
    };
    QVERIFY(refresh(QStringLiteral("stringsChanged")));
    QCOMPARE(model->rowCount(), 30);
    QSignalSpy removed(model, &QAbstractItemModel::rowsRemoved);
    QSignalSpy inserted(model, &QAbstractItemModel::rowsInserted);
    QSignalSpy reset(model, &QAbstractItemModel::modelReset);
    QVERIFY(refresh(QStringLiteral("editorRefreshRequested")));
    QVERIFY(removed.isEmpty());
    QVERIFY(inserted.isEmpty());
    QVERIFY(reset.isEmpty());

    const int translationRole = model->roleNames().key(QByteArrayLiteral("translation"));
    const auto translation = [&] { return model->data(model->index(13, 0), translationRole).toString(); };
    auto changed = rows.at(13).toMap();
    changed.insert(QStringLiteral("translation"), QStringLiteral("Updated by another client"));
    changed.insert(QStringLiteral("isTranslated"), true);
    rows[13] = changed;
    QVERIFY(object->setProperty("editing", true));
    QVERIFY(object->setProperty("rows", rows));
    QVERIFY(refresh(QStringLiteral("stringsChanged")));
    QVERIFY(translation().isEmpty());
    QVERIFY(object->setProperty("editing", false));
    QVERIFY(refresh(QStringLiteral("editorRefreshRequested")));
    QCOMPARE(translation(), QStringLiteral("Updated by another client"));
    QVERIFY(removed.isEmpty());
    QVERIFY(inserted.isEmpty());
    QVERIFY(reset.isEmpty());

    QVERIFY(model->setProperty("searchFilter", QStringLiteral("Row 13")));
    QCOMPARE(model->rowCount(), 1);
    QVERIFY(!removed.isEmpty());
    QCOMPARE(model->data(model->index(0, 0), translationRole).toString(), QStringLiteral("Updated by another client"));
}

void NumericAccessibilityRegression::stringBrowserEditingRowSurvivesScrollingOffscreen()
{
    QFile file(QFINDTESTDATA("../qml/pages/settings/StringBrowserPage.qml"));
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString source = QString::fromUtf8(file.readAll());
    const QString editingPolicy = qmlBlock(source, QStringLiteral("function setEditing("));
    const auto delegateType = QRegularExpression(QStringLiteral("delegate: (\\w+) \\{\\s+id: delegateRoot"))
        .match(source);
    QVERIFY(!editingPolicy.isEmpty());
    QVERIFY(delegateType.hasMatch());
    QQmlEngine engine;
    QQmlComponent component(&engine);
    // Exercise the shipping delegate's focus scope and selection policy in a
    // variable-height list. Scrolling must not destroy its focused editor.
    component.setData(QStringLiteral(R"QML(
        import QtQuick
        Item {
            id: stringBrowserPage
            width: 400; height: 240
            property bool isEditing: false
            property int editingIndex: -1
            property var editedField: null
            required property font fixtureFont
            function activate(index) {
                stringListView.positionViewAtIndex(index, ListView.Center)
                const row = stringListView.itemAtIndex(index)
                if (!row) return false
                row.activate()
                return true
            }
            function scrollAway() { stringListView.positionViewAtEnd() }
            function returnToEditor() { stringListView.positionViewAtIndex(editingIndex, ListView.Center) }
            ListView {
                id: stringListView
                anchors.fill: parent
                clip: true
                model: 100
                delegate: %1 {
                    id: delegateRoot
                    required property int index
                    width: 400; height: 40 + index % 3 * 20
                    %2
                    function activate() {
                        stringBrowserPage.editedField = input
                        input.forceActiveFocus()
                    }
                    TextEdit {
                        id: input
                        anchors.fill: parent
                        text: "Unchanged translation"
                        font: stringBrowserPage.fixtureFont
                        onActiveFocusChanged: delegateRoot.setEditing(activeFocus, activeFocus ? delegateRoot.index : -1)
                    }
                }
            }
        }
    )QML").arg(delegateType.captured(1), editingPolicy).toUtf8(), QUrl());
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("fixtureFont"), QGuiApplication::font()}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto* item = qobject_cast<QQuickItem*>(object.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(400, 240);
    item->setParentItem(window.contentItem());
    window.show();
    window.requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    const QJSValue root = engine.newQObject(object.get());
    QTRY_VERIFY(root.property(QStringLiteral("activate")).callWithInstance(root, {13}).toBool());
    QPointer<QQuickItem> input = qobject_cast<QQuickItem*>(root.property(QStringLiteral("editedField")).toQObject());
    QVERIFY(input);
    QTRY_VERIFY(input->hasActiveFocus());
    QCOMPARE(object->property("editingIndex").toInt(), 13);
    root.property(QStringLiteral("scrollAway")).callWithInstance(root);
    QTest::qWait(50); // Allow the view's polish pass to release offscreen delegates.
    QVERIFY(input);
    QVERIFY(input->hasActiveFocus());
    QCOMPARE(object->property("editingIndex").toInt(), 13);
    root.property(QStringLiteral("returnToEditor")).callWithInstance(root);
    QVERIFY(input->hasActiveFocus());
    item->setParentItem(nullptr);
}

class SharedFormControlsSetup : public QObject
{
    Q_OBJECT
public:
    int numericResult = 0;

public slots:
    void applicationAvailable()
    {
        // Offscreen macOS defaults to a missing "Sans Serif" family.
        // Both the numeric and string editors need an installed font.
        const QFont previousFont = QGuiApplication::font();
        const QStringList families = QFontDatabase::families();
        if (!families.isEmpty()) QGuiApplication::setFont(QFont(families.first()));
        const auto restoreFont = qScopeGuard([previousFont] { QGuiApplication::setFont(previousFont); });
        NumericAccessibilityRegression regression;
        numericResult = QTest::qExec(&regression, QStringList{QStringLiteral("tst_sharedformcontrols_numeric")});
    }
};

int main(int argc, char** argv)
{
    QTEST_SET_MAIN_SOURCE_PATH
    SharedFormControlsSetup setup;
#ifdef QUICK_TEST_SOURCE_DIR
    constexpr const char* sourceDir = QUICK_TEST_SOURCE_DIR;
#else
    constexpr const char* sourceDir = nullptr;
#endif
    // Qt creates QGuiApplication before applicationAvailable() and starts QML
    // tests afterward (qtdeclarative/src/qmltest/quicktest.cpp:437–448,613–615).
    const int quickResult = quick_test_main_with_setup(argc, argv, "tst_sharedformcontrols", sourceDir, &setup);
    return quickResult ? quickResult : setup.numericResult;
}

#include "tst_sharedformcontrols.moc"
