#pragma once

#include <QObject>
#include <QRectF>
#include <QtQmlIntegration/qqmlintegration.h>

// The virtual keyboard / input method, as a type QML can be checked against.
//
// qmllint types `Qt.inputMethod` as a bare QObject, so a misspelt `Qt.inputMethod.comit()`
// passes unchecked and fails quietly: the in-progress word is not committed. This class also
// gives the commit-before-reading rule (see commit()) a home that is greppable.
//
// Wraps only what QML actually uses. Add a member when a call site needs it.
class Keyboard : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // True while the platform's virtual keyboard is showing. Desktop reports false throughout.
    Q_PROPERTY(bool visible READ visible NOTIFY visibleChanged)
    // Window coordinates; empty when the keyboard is not showing.
    Q_PROPERTY(QRectF rectangle READ rectangle NOTIFY rectangleChanged)

public:
    explicit Keyboard(QObject *parent = nullptr);

    bool visible() const;
    QRectF rectangle() const;

    // Logs the keyboard path under [App][SoftKeyboard] for the life of the app. Qt Quick's own show
    // on focus does not pass through this class. On Android each line is paired with the
    // activity's own view of focus and the IME. #2313.
    static void installDiagnostics();

public slots:
    // Commit the pre-edit text the IME is still holding.
    //
    // CALL THIS BEFORE READING TextField.text FROM A BUTTON HANDLER. Tapping a button does not
    // end IME composition on Android or iOS, so the word being typed is still pre-edit and is
    // NOT in `text` yet. Without this the last word is silently dropped — a bug that only
    // reproduces on a touch device with a predictive keyboard.
    void commit();

    void hide();
    void show();

signals:
    void visibleChanged();
    void rectangleChanged();
};
