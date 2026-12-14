#pragma once

#include <QtGlobal>

// baseMs doubled `step` times, capped at maxMs. Computed in 64 bits with the
// shift bounded, so an attempt count that keeps growing while offline cannot
// overflow into a negative delay (#1965).
inline int cappedBackoffMs(int baseMs, int step, int maxMs) {
    const qint64 delayMs = qint64(baseMs) << qBound(0, step, 30);
    return int(qMin<qint64>(delayMs, maxMs));
}
