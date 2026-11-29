// AES-128 primitives: single-block ECB and multi-block CBC.
//
// Thin wrapper over platform-vetted crypto:
//   - Windows, Linux and Android: OpenSSL EVP (already linked).
//   - macOS and iOS: CommonCrypto (in libSystem; OpenSSL is not linked on iOS).
//
// A DiFluid R1 capture, decrypted by tst_difluidr1:
//   key  = B8 D6 1A B4 DA 18 AA AA AA AA AA AA AA AA AA AA
//   ct   = 5A 06 A0 05 22 D2 33 4D 0F 0B 28 F6 78 D9 DE CA
//   pt   = 00 00 09 B7 FF FF FF B9 00 02 08 46 FF FF FF B9

#include "aes128.h"

#include <QtGlobal>
#include <cstring>

#if defined(Q_OS_DARWIN)
#include <CommonCrypto/CommonCryptor.h>
#else
#include <openssl/evp.h>
#endif

namespace decenza::aes128 {

namespace {

// One call over `len` bytes: ECB when `iv` is null, else CBC. No padding.
#if defined(Q_OS_DARWIN)

bool run(const Key& key, const uint8_t* iv, const uint8_t* in, uint8_t* out, size_t len, bool encrypt) {
    size_t outLen = 0;
    const CCCryptorStatus rc = CCCrypt(encrypt ? kCCEncrypt : kCCDecrypt,
                                       kCCAlgorithmAES128,
                                       iv ? 0 : kCCOptionECBMode,
                                       key.data(), kCCKeySizeAES128,
                                       iv,
                                       in, len,
                                       out, len,
                                       &outLen);
    return rc == kCCSuccess && outLen == len;
}

#else

bool run(const Key& key, const uint8_t* iv, const uint8_t* in, uint8_t* out, size_t len, bool encrypt) {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;

    bool ok = false;
    do {
        if (EVP_CipherInit_ex(ctx, iv ? EVP_aes_128_cbc() : EVP_aes_128_ecb(), nullptr,
                              key.data(), iv, encrypt ? 1 : 0) != 1) break;
        EVP_CIPHER_CTX_set_padding(ctx, 0);
        int outLen = 0;
        if (EVP_CipherUpdate(ctx, out, &outLen, in, static_cast<int>(len)) != 1) break;
        int finLen = 0;
        if (EVP_CipherFinal_ex(ctx, out + outLen, &finLen) != 1) break;
        ok = static_cast<size_t>(outLen + finLen) == len;
    } while (false);

    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

#endif

// Zero on failure so a downstream parse yields a trivially-zero reading
// instead of uninitialized garbage that could pass plausibility gates.
bool runOrZero(const Key& key, const uint8_t* iv, const uint8_t* in, uint8_t* out, size_t len, bool encrypt) {
    if (run(key, iv, in, out, len, encrypt)) return true;
    std::memset(out, 0, len);
    return false;
}

bool runCbc(const Key& key, const Iv& iv, const uint8_t* in, uint8_t* out, size_t len, bool encrypt) {
    if (len == 0 || len % 16 != 0) return false;
    return runOrZero(key, iv.data(), in, out, len, encrypt);
}

} // namespace

void encryptBlock(const Key& key, const uint8_t in[16], uint8_t out[16]) {
    runOrZero(key, nullptr, in, out, 16, /*encrypt=*/true);
}

void decryptBlock(const Key& key, const uint8_t in[16], uint8_t out[16]) {
    runOrZero(key, nullptr, in, out, 16, /*encrypt=*/false);
}

bool encryptCbc(const Key& key, const Iv& iv, const uint8_t* in, uint8_t* out, size_t len) {
    return runCbc(key, iv, in, out, len, /*encrypt=*/true);
}

bool decryptCbc(const Key& key, const Iv& iv, const uint8_t* in, uint8_t* out, size_t len) {
    return runCbc(key, iv, in, out, len, /*encrypt=*/false);
}

} // namespace decenza::aes128
