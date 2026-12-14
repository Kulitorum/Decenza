#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/**
 * No padding: callers handle framing.
 *
 * If the platform call fails, `out` is zeroed rather than left uninitialized, so a
 * failed decrypt parses as a trivially-zero reading, not a plausible measurement.
 */
namespace decenza::aes128 {

using Key = std::array<uint8_t, 16>;
using Iv = std::array<uint8_t, 16>;

void decryptBlock(const Key& key, const uint8_t in[16], uint8_t out[16]);

// CBC over `len` bytes, a non-zero multiple of 16. Returns false on a bad length
// (nothing written) or a backend failure (`out` zeroed). `in` and `out` may not overlap.
[[nodiscard]] bool encryptCbc(const Key& key, const Iv& iv, const uint8_t* in, uint8_t* out, size_t len);
[[nodiscard]] bool decryptCbc(const Key& key, const Iv& iv, const uint8_t* in, uint8_t* out, size_t len);

} // namespace decenza::aes128
