#pragma once

#include <QByteArray>

// Decaid's golden Bengle shot sample
// (test/unit/models/device/impl/de1/unified_de1/bengle_telemetry_test.dart):
// 36.5 g at 1.8 g/s, milk at 42.5 C.
inline QByteArray bengleSample()
{
    return QByteArray::fromHex("12340384028a00fa00af00b4242222602454232802480734ee109a01");
}
