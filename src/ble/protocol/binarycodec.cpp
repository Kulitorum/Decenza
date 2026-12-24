#include "binarycodec.h"
#include <algorithm>
#include <cmath>

uint8_t BinaryCodec::encodeU8P4(double value) {
    value = std::clamp(value, 0.0, 15.9375);  // 255/16 — max representable in uint8_t
    return static_cast<uint8_t>(std::round(value * 16.0));
}

uint8_t BinaryCodec::encodeU8D1(double value) {
    value = std::clamp(value, 0.0, 25.5);  // 255/10 — max representable in uint8_t
    return static_cast<uint8_t>(std::round(value * 10.0));
}

uint8_t BinaryCodec::encodeU8P1(double value) {
    value = std::clamp(value, 0.0, 127.5);  // 255/2 — max representable in uint8_t
    return static_cast<uint8_t>(std::round(value * 2.0));
}

uint8_t BinaryCodec::encodeU8P0(double value) {
    value = std::clamp(value, 0.0, 255.0);  // max representable in uint8_t
    return static_cast<uint8_t>(std::round(value));
}

double BinaryCodec::decodeU8P0(uint8_t value) {
    return static_cast<double>(value);
}

uint16_t BinaryCodec::encodeU16P8(double value) {
    value = std::clamp(value, 0.0, 65535.0 / 256.0);  // max representable in uint16_t
    return static_cast<uint16_t>(std::round(value * 256.0));
}

double BinaryCodec::decodeU16P8(uint16_t value) {
    return value / 256.0;
}

int32_t BinaryCodec::encodeS32P16(double value) {
    value = std::clamp(value, -32768.0, 2147483647.0 / 65536.0);  // int32_t range
    return static_cast<int32_t>(std::round(value * 65536.0));
}

double BinaryCodec::decodeS32P16(int32_t value) {
    return value / 65536.0;
}

uint8_t BinaryCodec::encodeF8_1_7(double value) {
    if (value < 12.75) {
        return static_cast<uint8_t>(std::round(value * 10.0));
    } else {
        value = std::clamp(value, 0.0, 127.0);
        return static_cast<uint8_t>(std::round(value)) | 0x80;
    }
}

double BinaryCodec::decodeF8_1_7(uint8_t value) {
    if ((value & 0x80) == 0) {
        return value / 10.0;
    } else {
        return static_cast<double>(value & 0x7F);
    }
}

uint16_t BinaryCodec::encodeU10P0(double value) {
    uint16_t intVal = static_cast<uint16_t>(std::round(std::clamp(value, 0.0, 1023.0)));
    return intVal | 0x0400;
}

QByteArray BinaryCodec::encodeU32P0(uint32_t value) {
    QByteArray result(4, 0);
    result[0] = static_cast<char>((value >> 24) & 0xFF);
    result[1] = static_cast<char>((value >> 16) & 0xFF);
    result[2] = static_cast<char>((value >> 8) & 0xFF);
    result[3] = static_cast<char>(value & 0xFF);
    return result;
}

uint32_t BinaryCodec::decodeU32P0(const QByteArray& data) {
    if (data.size() < 4) return 0;
    return (static_cast<uint32_t>(static_cast<uint8_t>(data[0])) << 24) |
           (static_cast<uint32_t>(static_cast<uint8_t>(data[1])) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(data[2])) << 8) |
           static_cast<uint32_t>(static_cast<uint8_t>(data[3]));
}

double BinaryCodec::decode3CharToU24P16(uint8_t char1, uint8_t char2, uint8_t char3) {
    return static_cast<double>(char1) +
           (static_cast<double>(char2) / 256.0) +
           (static_cast<double>(char3) / 65536.0);
}

QByteArray BinaryCodec::encodeShortBE(uint16_t value) {
    QByteArray result(2, 0);
    result[0] = static_cast<char>((value >> 8) & 0xFF);
    result[1] = static_cast<char>(value & 0xFF);
    return result;
}

uint16_t BinaryCodec::decodeShortBE(const QByteArray& data, int offset) {
    if (data.size() < offset + 2) return 0;
    return (static_cast<uint16_t>(static_cast<uint8_t>(data[offset])) << 8) |
           static_cast<uint16_t>(static_cast<uint8_t>(data[offset + 1]));
}
