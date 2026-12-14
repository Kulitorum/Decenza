#pragma once

#include <QtGlobal>

// The single "is this a real coffee_bags row?" test. Any bagId <= 0 means no
// bag (a shot with no bean values row reads as -1); -1 is the value to WRITE
// for "none". QML reaches it as ShotProjection::hasBag(). Call this rather than
// hand-rolling > 0 / != -1: a stray >= 0 would leak the phantom id 0 into uploads.
constexpr bool bagIdIsSet(qint64 bagId) { return bagId > 0; }
