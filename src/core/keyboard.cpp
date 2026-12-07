#include "keyboard.h"

#include "core/diagnosticlogging.h"

#include <QAccessible>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodQueryEvent>
#include <QPointer>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace {

bool acceptsInput(QObject *object)
{
    if (!object)
        return false;
    QInputMethodQueryEvent query(Qt::ImEnabled);
    QCoreApplication::sendEvent(object, &query);
    return query.value(Qt::ImEnabled).toBool();
}

QString describe(QObject *object)
{
    if (!object)
        return QStringLiteral("none");
    const QString name = object->objectName();
    const QString type = QString::fromLatin1(object->metaObject()->className());
    return name.isEmpty() ? type : QStringLiteral("%1 \"%2\"").arg(type, name);
}

// Qt's view of the keyboard and Android's can disagree, so after each Qt-side event the activity
// logs its own: which view holds Android focus, whether the IME serves it, whether it is showing.
void logAndroidState(const char *event)
{
#ifdef Q_OS_ANDROID
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>("io/github/kulitorum/decenza_de1/DecenzaActivity",
                                       "logKeyboardStateFromQt",
                                       "(Landroid/content/Context;Ljava/lang/String;)V",
                                       context.object(),
                                       QJniObject::fromString(QString::fromLatin1(event)).object<jstring>());
#else
    Q_UNUSED(event);
#endif
}

#if QT_CONFIG(accessibility)
class AccessibilityActivationLogger : public QAccessible::ActivationObserver
{
public:
    void accessibilityActiveChanged(bool active) override
    {
        DIAG_DEBUG(APP, "SoftKeyboard").noquote()
            << QStringLiteral("Qt accessibility active=%1").arg(active ? "true" : "false");
    }
};
#endif

} // namespace

// QGuiApplication::inputMethod() is owned by the application and outlives every QML engine, so
// this class holds no pointer of its own and re-reads it. There is no null case in a running GUI
// app, but the guards cost nothing and keep the unit-test path (no QGuiApplication) from crashing.
Keyboard::Keyboard(QObject *parent)
    : QObject(parent)
{
    QInputMethod *im = QGuiApplication::inputMethod();
    if (!im)
        return;

    // Forwarded rather than exposed directly: QML binds to this object, and a binding on
    // QGuiApplication::inputMethod() is what this class exists to remove.
    connect(im, &QInputMethod::visibleChanged, this, &Keyboard::visibleChanged);
    connect(im, &QInputMethod::keyboardRectangleChanged, this, &Keyboard::rectangleChanged);
}

void Keyboard::installDiagnostics()
{
    QInputMethod *im = QGuiApplication::inputMethod();
    if (!im || !qGuiApp)
        return;

    QObject::connect(im, &QInputMethod::visibleChanged, im, [im] {
        const QRectF r = im->keyboardRectangle();
        DIAG_DEBUG(APP, "SoftKeyboard").noquote()
            << QStringLiteral("visible=%1 height=%2 focus=%3")
                   .arg(im->isVisible() ? "true" : "false")
                   .arg(qRound(r.height()))
                   .arg(describe(qGuiApp->focusObject()));
        logAndroidState("visibility changed");
    });

    // Every focus change reaches this, but only a move into, out of, or between text inputs is
    // logged: button focus is not part of the keyboard story.
    static QPointer<QObject> lastInput;
    QObject::connect(qGuiApp, &QGuiApplication::focusObjectChanged, qGuiApp, [](QObject *object) {
        QObject *input = acceptsInput(object) ? object : nullptr;
        if (input == lastInput)
            return;
        if (input) {
            DIAG_DEBUG(APP, "SoftKeyboard").noquote()
                << "input focus ->" << describe(input) << "appState=" << qGuiApp->applicationState();
        } else {
            DIAG_DEBUG(APP, "SoftKeyboard") << "input focus left";
        }
        lastInput = input;
        logAndroidState(input ? "input focus" : "input focus left");
    });

#if QT_CONFIG(accessibility)
    static AccessibilityActivationLogger activationLogger;
    QAccessible::installActivationObserver(&activationLogger);
    DIAG_DEBUG(APP, "SoftKeyboard").noquote()
        << QStringLiteral("Qt accessibility active=%1 (at startup)")
               .arg(QAccessible::isActive() ? "true" : "false");
#endif
}

bool Keyboard::visible() const
{
    QInputMethod *im = QGuiApplication::inputMethod();
    return im && im->isVisible();
}

QRectF Keyboard::rectangle() const
{
    QInputMethod *im = QGuiApplication::inputMethod();
    return im ? im->keyboardRectangle() : QRectF();
}

void Keyboard::commit()
{
    if (QInputMethod *im = QGuiApplication::inputMethod())
        im->commit();
}

void Keyboard::hide()
{
    DIAG_DEBUG(APP, "SoftKeyboard") << "hide requested";
    if (QInputMethod *im = QGuiApplication::inputMethod())
        im->hide();
    logAndroidState("hide");
}

void Keyboard::show()
{
    DIAG_DEBUG(APP, "SoftKeyboard") << "show requested";
    if (QInputMethod *im = QGuiApplication::inputMethod())
        im->show();
    logAndroidState("show");
}
