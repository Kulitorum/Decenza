#pragma once

#include <cstdint>
#include <QByteArray>

// DE1 fixed-point formats. U = unsigned, S = signed, the first number is total
// bits and P is the number of fractional bits: U8P4 is 8 bits with 4 fractional.
class BinaryCodec {
public:
    // pressure (bar), flow (mL/s); range 0-15.9375
    static uint8_t encodeU8P4(double value);

    // pressure (bar), flow (mL/s) in decimal steps of 0.1 (D for decimal); range 0-25.5
    static uint8_t encodeU8D1(double value);

    // temperature (Celsius); range 0-127.5
    static uint8_t encodeU8P1(double value);

    // volume, time, counts
    static uint8_t encodeU8P0(double value);
    static double decodeU8P0(uint8_t value);

    // precise temperature
    static uint16_t encodeU16P8(double value);
    static double decodeU16P8(uint16_t value);

    // calibration values
    static int32_t encodeS32P16(double value);
    static double decodeS32P16(int32_t value);

    // Frame duration: below 12.75 it is 0.1s precision; from 12.75 it is 1s
    // precision with the high bit set.
    static uint8_t encodeF8_1_7(double value);
    static double decodeF8_1_7(uint8_t value);

    // Volume limits in shot frames; bit 10 is always set as a flag.
    static uint16_t encodeU10P0(double value);

    // Big-endian.
    static QByteArray encodeU32P0(uint32_t value);
    static uint32_t decodeU32P0(const QByteArray& data);

    static double decode3CharToU24P16(uint8_t char1, uint8_t char2, uint8_t char3);

    static QByteArray encodeShortBE(uint16_t value);
    static uint16_t decodeShortBE(const QByteArray& data, int offset = 0);
};
