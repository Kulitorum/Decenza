#pragma once

#include <QLowEnergyService>
#include <QString>

// Human-readable name for a QLowEnergyService::ServiceError, shared by the DE1
// and scale transports. A raw "Service error: 5" meant nothing to a reporter
// (5 is CharacteristicReadError; #1586).
//
// No `default:` label on purpose: a new value in Qt's enum trips -Wswitch rather
// than silently falling through to a bare number. That is an error on clang and
// gcc, which build with -Werror; the MSVC arm is /W4 without /WX, so on Windows
// it is a warning and the number-fallback below is what a new value would print.
//
// The return after the switch is intentionally untested: a value outside the
// enum is itself undefined behaviour, which the halting-mode nightly Linux
// UBSan job fails on.
inline QString bleServiceErrorName(QLowEnergyService::ServiceError err) {
    switch (err) {
        case QLowEnergyService::NoError:
            return QStringLiteral("NoError");
        case QLowEnergyService::OperationError:
            return QStringLiteral("OperationError");
        case QLowEnergyService::CharacteristicWriteError:
            return QStringLiteral("CharacteristicWriteError");
        case QLowEnergyService::DescriptorWriteError:
            return QStringLiteral("DescriptorWriteError");
        case QLowEnergyService::UnknownError:
            return QStringLiteral("UnknownError");
        case QLowEnergyService::CharacteristicReadError:
            return QStringLiteral("CharacteristicReadError");
        case QLowEnergyService::DescriptorReadError:
            return QStringLiteral("DescriptorReadError");
    }
    return QString::number(static_cast<int>(err));
}
