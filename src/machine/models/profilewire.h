#pragma once

#include <cstdint>

#include <QByteArray>
#include <QList>

class Profile;

// The profile layout Decent's machines share. They differ only in the header's
// first and last bytes and in how a pressure or a flow becomes one byte.
namespace ProfileWire {

struct Format {
    uint8_t headerVersion;
    double headerMaximumFlow;
    uint8_t (*encodePressureOrFlow)(double);
};

QByteArray header(const Profile& profile, const Format& format);
QList<QByteArray> frames(const Profile& profile, const Format& format);

}  // namespace ProfileWire
