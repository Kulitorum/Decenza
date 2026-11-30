#include "wheeljumpprobe.h"

#include "core/diagnosticlogging.h"
#ifndef Q_OS_WASM
#include "core/crashhandler.h"
#endif

#include <QPointerEvent>
#include <QtQuick/private/qquickitemview_p.h>
#include <QtQuick/private/qquickitemview_p_p.h>

#include <cstdlib>

// QQuickItemViewPrivate is exported only from developer builds of Qt (Q_QUICK_AUTOTEST_EXPORT,
// qquickitemview_p_p.h:71), so this reads its data members and calls none of its functions.

namespace {
int s_totalReports = 0;
constexpr int kMaxTotalReports = 10;

const char* eventName(QEvent::Type type)
{
    switch (type) {
    case QEvent::TouchBegin: return "touchBegin";
    case QEvent::TouchUpdate: return "touchUpdate";
    case QEvent::TouchEnd: return "touchEnd";
    case QEvent::TouchCancel: return "touchCancel";
    case QEvent::MouseButtonPress: return "mousePress";
    case QEvent::MouseMove: return "mouseMove";
    case QEvent::MouseButtonRelease: return "mouseRelease";
    case QEvent::UngrabMouse: return "ungrabMouse";
    default: return nullptr;
    }
}
} // namespace

WheelJumpProbe::WheelJumpProbe(QObject* parent)
    : QObject(parent)
{
    m_clock.start();
}

void WheelJumpProbe::setLabel(const QString& label)
{
    if (m_label == label)
        return;
    m_label = label;
    emit labelChanged();
}

void WheelJumpProbe::attach(QQuickItem* item)
{
    auto* view = qobject_cast<QQuickItemView*>(item);
    if (!view) {
        DIAG_WARN(APP, "WheelJumpProbe") << m_label << "attach: not an item view:" << item;
        return;
    }
    if (view != m_view) {
        if (m_view) {
            m_view->removeEventFilter(this);
            disconnect(m_view, nullptr, this, nullptr);
        }
        m_view = view;
        view->installEventFilter(this);
        connect(view, &QQuickItemView::currentIndexChanged, this, &WheelJumpProbe::onCurrentIndexChanged);
        connect(view, &QQuickItemView::countChanged, this, &WheelJumpProbe::onCountChanged);
        connect(view, &QQuickFlickable::contentYChanged, this, [this] { record(QStringLiteral("contentY")); });
        connect(view, &QQuickFlickable::originYChanged, this, [this] { record(QStringLiteral("originY")); });
        connect(view, &QQuickFlickable::contentHeightChanged, this, [this] { record(QStringLiteral("contentHeight")); });
        connect(view, &QQuickItem::heightChanged, this, [this] { record(QStringLiteral("height")); });
        connect(view, &QQuickFlickable::movementStarted, this, [this] { record(QStringLiteral("movementStarted")); });
        connect(view, &QQuickFlickable::movementEnded, this, [this] { record(QStringLiteral("movementEnded")); });
        connect(view, &QQuickFlickable::draggingChanged, this, [this] { record(QStringLiteral("draggingChanged")); });
        connect(view, &QQuickFlickable::flickingChanged, this, [this] { record(QStringLiteral("flickingChanged")); });
        DIAG_DEBUG(APP, "WheelJumpProbe") << m_label << "armed:" << state();
    }
    m_lastIndex = view->currentIndex();
    record(QStringLiteral("attach"));
}

void WheelJumpProbe::beginSnap()
{
    ++m_snapDepth;
}

void WheelJumpProbe::endSnap()
{
    if (m_snapDepth > 0)
        --m_snapDepth;
    if (m_view && m_snapDepth == 0) {
        m_lastIndex = m_view->currentIndex();
        record(QStringLiteral("snap"));
    }
}

bool WheelJumpProbe::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_view && event->isPointerEvent()) {
        if (const char* name = eventName(event->type())) {
            auto* pe = static_cast<QPointerEvent*>(event);
            if (pe->pointCount() > 0) {
                const QEventPoint& p = pe->point(0);
                record(QString::asprintf("%s y=%.1f sceneY=%.1f pressY=%.1f pts=%lld ts=%llu",
                                         name, p.position().y(), p.scenePosition().y(),
                                         p.scenePressPosition().y(),
                                         static_cast<long long>(pe->pointCount()),
                                         static_cast<unsigned long long>(pe->timestamp())));
            } else {
                record(QString::fromLatin1(name));
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

QString WheelJumpProbe::state() const
{
    if (!m_view)
        return QStringLiteral("(no view)");
    const auto* d = QQuickItemViewPrivate::get(m_view.data());
    const auto& v = d->vData;
    int firstIndex = -1;
    double firstPos = 0.0;
    if (!d->visibleItems.isEmpty()) {
        firstIndex = d->visibleItems.constFirst()->index;
        firstPos = d->visibleItems.constFirst()->position();
    }
    return QString::asprintf(
        "cy=%.1f oy=%.1f ch=%.1f h=%.1f ci=%d n=%d mv=%d dr=%d fl=%d pr=%d"
        " | move=%.1f pressPos=%.1f dso=%.1f dmin=%.1f dmax=%.1f vel=%.1f fix=%d ovs=%d ext=%d"
        " | minE=%.1f maxE=%.1f dirty=%d%d visIdx=%d first=%d@%.1f hl=%.1f..%.1f",
        m_view->contentY(), m_view->originY(), m_view->contentHeight(), m_view->height(),
        m_view->currentIndex(), m_view->count(), int(m_view->isMoving()),
        int(m_view->isDragging()), int(m_view->isFlicking()), int(d->pressed),
        v.move.value(), v.pressPos, v.dragStartOffset, v.dragMinBound, v.dragMaxBound,
        v.velocity, int(v.fixingUp), int(v.inOvershoot),
        int(v.contentPositionChangedExternallyDuringDrag),
        d->minExtent, d->maxExtent, int(v.minExtentDirty), int(v.maxExtentDirty),
        d->visibleIndex, firstIndex, firstPos, d->highlightRangeStart, d->highlightRangeEnd);
}

void WheelJumpProbe::record(const QString& what)
{
    if (m_ring.size() >= kRingSize)
        m_ring.removeFirst();
    m_ring.append(QStringLiteral("t=%1 %2 | %3").arg(m_clock.elapsed()).arg(what, state()));
}

void WheelJumpProbe::onCurrentIndexChanged()
{
    const int index = m_view ? m_view->currentIndex() : -1;
    record(QStringLiteral("currentIndex %1->%2").arg(m_lastIndex).arg(index));
    const int from = m_lastIndex;
    m_lastIndex = index;
    if (m_snapDepth == 0 && from >= 0 && index >= 0 && std::abs(index - from) >= kJumpRows)
        report(QStringLiteral("selected row jumped %1 -> %2 in one step").arg(from).arg(index));
}

void WheelJumpProbe::onCountChanged()
{
    record(QStringLiteral("count"));
    // A model swap moves the index legitimately, but not while a finger is on the wheel.
    const auto* d = m_view ? QQuickItemViewPrivate::get(m_view.data()) : nullptr;
    if (m_snapDepth == 0 && d && (d->pressed || m_view->isMoving()))
        report(QStringLiteral("row count changed during a drag"));
    m_lastIndex = -1;
}

void WheelJumpProbe::report(const QString& reason)
{
    if (m_reports >= kMaxReports || s_totalReports >= kMaxTotalReports)
        return;
    ++m_reports;
    ++s_totalReports;
#ifndef Q_OS_WASM
    QString stack = CrashHandler::currentBacktrace();
#else
    QString stack;
#endif
    if (stack.isEmpty())
        stack = QStringLiteral("(no backtrace on this platform)");
    DIAG_WARN(APP, "WheelJumpProbe")
        << QStringLiteral("%1 %2 (#2253). Last %3 records, oldest first:\n%4\n%5")
               .arg(m_label, reason).arg(m_ring.size())
               .arg(m_ring.join(QLatin1Char('\n')), stack);
}
