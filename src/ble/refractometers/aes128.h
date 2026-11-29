#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/**
 * AES-128 primitives, thin wrapper over platform crypto: single-block ECB and CBC.
 *
 * Implementation routes to OpenSSL EVP on Windows, Linux and Android (already
 * linked) and Apple CommonCrypto on macOS and iOS (in libSystem). No new build
 * dependency.
 *
 * Single blocks serve the DiFluid R1; CBC serves DiFluid's FF01 channel (RS, R2). Neither pads —
 * callers handle framing.
 *
 * Failure mode: if the underlying platform call fails (genuinely unreachable
 * for a fixed 16-byte ECB block, but guarded for defence in depth), `out` is
 * zeroed rather than left uninitialized. A failed decrypt then parses as a
 * trivially-zero reading instead of laundering as a plausible measurement.
 */
namespace decenza::aes128 {

using Key = std::array<uint8_t, 16>;
using Iv = std::array<uint8_t, 16>;

void encryptBlock(const Key& key, const uint8_t in[16], uint8_t out[16]);
void decryptBlock(const Key& key, const uint8_t in[16], uint8_t out[16]);

// CBC over `len` bytes, a non-zero multiple of 16. Returns false on a bad length
// (nothing written) or a backend failure (`out` zeroed). `in` and `out` may not overlap.
[[nodiscard]] bool encryptCbc(const Key& key, const Iv& iv, const uint8_t* in, uint8_t* out, size_t len);
[[nodiscard]] bool decryptCbc(const Key& key, const Iv& iv, const uint8_t* in, uint8_t* out, size_t len);

} // namespace decenza::aes128
