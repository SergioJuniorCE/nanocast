// Raycast import: RAYCFG3 decryption, payload mapping and merging into Tinycast's files.
// Port of Tinycast's Features/Backup (RaycastDecoder, Scrypt, RaycastImportReader, Raycast*Import).
// AGPL-3.0, as Tinycast. Pure logic plus Win32 crypto primitives; dialogs and files live in raycastui.h.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "clipboard.h"
#include "hotkey.h"
#include "snippets.h"
#include "userlists.h"
#pragma comment(lib, "bcrypt")

namespace raycastimport {

enum class Error { None, NotRaycastFile, IncorrectPassphrase, Corrupt, TooLarge };

inline const wchar_t* errorText(Error e) {
    switch (e) {
    case Error::NotRaycastFile: return L"This doesn't look like a Raycast export (.rayconfig).";
    case Error::IncorrectPassphrase: return L"Incorrect passphrase, or the file is corrupted.";
    case Error::Corrupt: return L"The Raycast export could not be read.";
    case Error::TooLarge:
        return L"This export is too large to import. Clear some Raycast clipboard history and export again.";
    default: return L"";
    }
}

inline std::string toUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    UINT flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        flags = 0;
        n = MultiByteToWideChar(CP_UTF8, flags, s.data(), (int)s.size(), nullptr, 0);
    }
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, flags, s.data(), (int)s.size(), out.data(), n);
    return out;
}

inline std::wstring trim(const std::wstring& s) { return snippets::trim(s); }

inline std::wstring lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

inline std::string hex(const BYTE* data, size_t size) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

// ---- scrypt (RFC 7914) ----

namespace detail {

inline bool pbkdf2(const BYTE* pass, size_t passLen, const BYTE* salt, size_t saltLen, uint64_t iterations,
                   BYTE* out, size_t outLen) {
    if (passLen > 0x7fffffff || saltLen > 0x7fffffff || outLen == 0 || outLen > 0x7fffffff) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr,
                                                    BCRYPT_ALG_HANDLE_HMAC_FLAG)))
        return false;
    static const BYTE dummy = 0;
    NTSTATUS st = BCryptDeriveKeyPBKDF2(alg, const_cast<PUCHAR>(pass ? pass : &dummy), (ULONG)passLen,
                                        const_cast<PUCHAR>(salt ? salt : &dummy), (ULONG)saltLen, iterations, out,
                                        (ULONG)outLen, 0);
    BCryptCloseAlgorithmProvider(alg, 0);
    return BCRYPT_SUCCESS(st);
}

inline uint32_t rotl(uint32_t a, int b) { return (a << b) | (a >> (32 - b)); }

inline void salsa20_8(BYTE block[64]) {
    uint32_t x[16], orig[16];
    for (int i = 0; i < 16; ++i) {
        const BYTE* p = block + i * 4;
        x[i] = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }
    memcpy(orig, x, sizeof x);
    for (int i = 0; i < 8; i += 2) {
        x[4] ^= rotl(x[0] + x[12], 7);
        x[8] ^= rotl(x[4] + x[0], 9);
        x[12] ^= rotl(x[8] + x[4], 13);
        x[0] ^= rotl(x[12] + x[8], 18);
        x[9] ^= rotl(x[5] + x[1], 7);
        x[13] ^= rotl(x[9] + x[5], 9);
        x[1] ^= rotl(x[13] + x[9], 13);
        x[5] ^= rotl(x[1] + x[13], 18);
        x[14] ^= rotl(x[10] + x[6], 7);
        x[2] ^= rotl(x[14] + x[10], 9);
        x[6] ^= rotl(x[2] + x[14], 13);
        x[10] ^= rotl(x[6] + x[2], 18);
        x[3] ^= rotl(x[15] + x[11], 7);
        x[7] ^= rotl(x[3] + x[15], 9);
        x[11] ^= rotl(x[7] + x[3], 13);
        x[15] ^= rotl(x[11] + x[7], 18);
        x[1] ^= rotl(x[0] + x[3], 7);
        x[2] ^= rotl(x[1] + x[0], 9);
        x[3] ^= rotl(x[2] + x[1], 13);
        x[0] ^= rotl(x[3] + x[2], 18);
        x[6] ^= rotl(x[5] + x[4], 7);
        x[7] ^= rotl(x[6] + x[5], 9);
        x[4] ^= rotl(x[7] + x[6], 13);
        x[5] ^= rotl(x[4] + x[7], 18);
        x[11] ^= rotl(x[10] + x[9], 7);
        x[8] ^= rotl(x[11] + x[10], 9);
        x[9] ^= rotl(x[8] + x[11], 13);
        x[10] ^= rotl(x[9] + x[8], 18);
        x[12] ^= rotl(x[15] + x[14], 7);
        x[13] ^= rotl(x[12] + x[15], 9);
        x[14] ^= rotl(x[13] + x[12], 13);
        x[15] ^= rotl(x[14] + x[13], 18);
    }
    for (int k = 0; k < 16; ++k) {
        uint32_t v = x[k] + orig[k];
        BYTE* p = block + k * 4;
        p[0] = (BYTE)(v & 0xff);
        p[1] = (BYTE)((v >> 8) & 0xff);
        p[2] = (BYTE)((v >> 16) & 0xff);
        p[3] = (BYTE)((v >> 24) & 0xff);
    }
}

inline void blockMix(const BYTE* in, BYTE* out, uint32_t r) {
    BYTE x[64];
    memcpy(x, in + (2u * r - 1) * 64, 64);
    for (uint32_t i = 0; i < 2 * r; ++i) {
        for (int k = 0; k < 64; ++k) x[k] ^= in[i * 64 + k];
        salsa20_8(x);
        size_t dest = (i % 2 == 0) ? i / 2 : r + i / 2;
        memcpy(out + dest * 64, x, 64);
    }
}

inline uint32_t integerify(const BYTE* x, uint32_t r) {
    const BYTE* p = x + (2u * r - 1) * 64;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

inline void romix(BYTE* b, uint64_t n, uint32_t r) {
    const size_t blockLen = 128u * (size_t)r;
    std::vector<BYTE> v((size_t)n * blockLen);
    std::vector<BYTE> x(b, b + blockLen);
    std::vector<BYTE> y(blockLen);
    for (uint64_t i = 0; i < n; ++i) {
        memcpy(v.data() + (size_t)i * blockLen, x.data(), blockLen);
        blockMix(x.data(), y.data(), r);
        x.swap(y);
    }
    for (uint64_t i = 0; i < n; ++i) {
        uint64_t j = integerify(x.data(), r) % n;
        const BYTE* vj = v.data() + (size_t)j * blockLen;
        for (size_t k = 0; k < blockLen; ++k) x[k] ^= vj[k];
        blockMix(x.data(), y.data(), r);
        x.swap(y);
    }
    memcpy(b, x.data(), blockLen);
}

inline bool aesEcbOpen(BCRYPT_ALG_HANDLE& alg, BCRYPT_KEY_HANDLE& key, const BYTE keyBytes[32]) {
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0))) return false;
    const wchar_t mode[] = BCRYPT_CHAIN_MODE_ECB;
    if (!BCRYPT_SUCCESS(BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)mode, sizeof(mode), 0))) {
        BCryptCloseAlgorithmProvider(alg, 0);
        alg = nullptr;
        return false;
    }
    if (!BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(alg, &key, nullptr, 0, const_cast<PUCHAR>(keyBytes), 32, 0))) {
        BCryptCloseAlgorithmProvider(alg, 0);
        alg = nullptr;
        return false;
    }
    return true;
}

inline void aesEcbClose(BCRYPT_ALG_HANDLE alg, BCRYPT_KEY_HANDLE key) {
    if (key) BCryptDestroyKey(key);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
}

inline bool aesEcbEncrypt(BCRYPT_KEY_HANDLE key, const BYTE* in, BYTE* out, size_t bytes) {
    if (bytes == 0) return true;
    if (bytes % 16 != 0 || bytes > 0x7fffffff) return false;
    ULONG done = 0;
    NTSTATUS st = BCryptEncrypt(key, const_cast<PUCHAR>(in), (ULONG)bytes, nullptr, nullptr, 0, out, (ULONG)bytes,
                                &done, 0);
    return BCRYPT_SUCCESS(st) && done == bytes;
}

inline void gfMul(BYTE x[16], const BYTE y[16]) {
    BYTE z[16] = {}, v[16];
    memcpy(v, y, 16);
    for (int i = 0; i < 16; ++i) {
        for (int bit = 7; bit >= 0; --bit) {
            if ((x[i] >> bit) & 1)
                for (int k = 0; k < 16; ++k) z[k] ^= v[k];
            bool lsb = (v[15] & 1) != 0;
            for (int k = 15; k > 0; --k) v[k] = (BYTE)((v[k] >> 1) | ((v[k - 1] & 1) << 7));
            v[0] >>= 1;
            if (lsb) v[0] ^= 0xe1;
        }
    }
    memcpy(x, z, 16);
}

inline void ghashBlock(BYTE y[16], const BYTE h[16], const BYTE block[16]) {
    for (int i = 0; i < 16; ++i) y[i] ^= block[i];
    gfMul(y, h);
}

inline void ghashPadded(BYTE y[16], const BYTE h[16], const BYTE* data, size_t size) {
    size_t at = 0;
    while (size - at >= 16) {
        ghashBlock(y, h, data + at);
        at += 16;
    }
    if (at < size) {
        BYTE last[16] = {};
        memcpy(last, data + at, size - at);
        ghashBlock(y, h, last);
    }
}

inline void lengthBlock(BYTE out[16], uint64_t aadBits, uint64_t dataBits) {
    memset(out, 0, 16);
    for (int i = 0; i < 8; ++i) {
        out[7 - i] = (BYTE)(aadBits >> (i * 8));
        out[15 - i] = (BYTE)(dataBits >> (i * 8));
    }
}

inline bool gcmSetup(BCRYPT_ALG_HANDLE& alg, BCRYPT_KEY_HANDLE& key, const BYTE keyBytes[32], const BYTE* iv,
                     size_t ivLen, BYTE h[16], BYTE j0[16], BYTE mask[16]) {
    if (!aesEcbOpen(alg, key, keyBytes)) return false;
    BYTE zero[16] = {};
    if (!aesEcbEncrypt(key, zero, h, 16)) {
        aesEcbClose(alg, key);
        alg = nullptr;
        key = nullptr;
        return false;
    }
    if (ivLen == 12) {
        memcpy(j0, iv, 12);
        j0[12] = j0[13] = j0[14] = 0;
        j0[15] = 1;
    } else {
        memset(j0, 0, 16);
        ghashPadded(j0, h, iv, ivLen);
        BYTE len[16];
        lengthBlock(len, 0, (uint64_t)ivLen * 8);
        ghashBlock(j0, h, len);
    }
    if (!aesEcbEncrypt(key, j0, mask, 16)) {
        aesEcbClose(alg, key);
        alg = nullptr;
        key = nullptr;
        return false;
    }
    return true;
}

inline void inc32(BYTE counter[16]) {
    for (int i = 15; i >= 12; --i)
        if (++counter[i] != 0) break;
}

inline bool gcmCtr(BCRYPT_KEY_HANDLE key, const BYTE j0[16], const BYTE* in, BYTE* out, size_t size) {
    BYTE counter[16];
    memcpy(counter, j0, 16);
    inc32(counter);
    constexpr size_t kChunkBlocks = 2048;
    BYTE counters[kChunkBlocks * 16], stream[kChunkBlocks * 16];
    size_t at = 0;
    while (at < size) {
        size_t blocks = (size - at + 15) / 16;
        if (blocks > kChunkBlocks) blocks = kChunkBlocks;
        for (size_t i = 0; i < blocks; ++i) {
            memcpy(counters + i * 16, counter, 16);
            inc32(counter);
        }
        if (!aesEcbEncrypt(key, counters, stream, blocks * 16)) return false;
        size_t bytes = size - at < blocks * 16 ? size - at : blocks * 16;
        for (size_t i = 0; i < bytes; ++i) out[at + i] = in[at + i] ^ stream[i];
        at += bytes;
    }
    return true;
}

inline void gcmTag(const BYTE h[16], const BYTE mask[16], const BYTE* cipher, size_t size, BYTE tag[16]) {
    BYTE y[16] = {};
    ghashPadded(y, h, cipher, size);
    BYTE len[16];
    lengthBlock(len, 0, (uint64_t)size * 8);
    ghashBlock(y, h, len);
    for (int i = 0; i < 16; ++i) tag[i] = y[i] ^ mask[i];
}

inline bool constantTimeEqual(const BYTE* a, const BYTE* b, size_t n) {
    BYTE diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= a[i] ^ b[i];
    return diff == 0;
}

}  // namespace detail

inline std::vector<BYTE> scrypt(const std::vector<BYTE>& pass, const std::vector<BYTE>& salt, uint64_t n, uint32_t r,
                                uint32_t p, size_t dkLen) {
    if (n < 2 || (n & (n - 1)) != 0 || r == 0 || p == 0 || dkLen == 0) return {};
    size_t blockLen = 128u * (size_t)r;
    if (blockLen > SIZE_MAX / p) return {};
    size_t bLen = blockLen * p;
    if (bLen > 0x7fffffff) return {};
    std::vector<BYTE> b(bLen);
    if (!detail::pbkdf2(pass.data(), pass.size(), salt.data(), salt.size(), 1, b.data(), b.size())) return {};
    for (uint32_t i = 0; i < p; ++i) {
        std::vector<BYTE> block(b.begin() + (size_t)i * blockLen, b.begin() + (size_t)(i + 1) * blockLen);
        detail::romix(block.data(), n, r);
        memcpy(b.data() + (size_t)i * blockLen, block.data(), blockLen);
    }
    std::vector<BYTE> out(dkLen);
    if (!detail::pbkdf2(pass.data(), pass.size(), b.data(), b.size(), 1, out.data(), out.size())) return {};
    SecureZeroMemory(b.data(), b.size());
    return out;
}

inline bool aesGcmOpen(const BYTE keyBytes[32], const BYTE* iv, size_t ivLen, const BYTE* cipher, size_t size,
                       const BYTE tag[16], std::vector<BYTE>& plain) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    BYTE h[16], j0[16], mask[16], expected[16];
    bool ok = detail::gcmSetup(alg, key, keyBytes, iv, ivLen, h, j0, mask);
    if (!ok) return false;
    detail::gcmTag(h, mask, cipher, size, expected);
    if (!detail::constantTimeEqual(expected, tag, 16)) {
        detail::aesEcbClose(alg, key);
        return false;
    }
    plain.resize(size);
    ok = detail::gcmCtr(key, j0, cipher, plain.data(), size);
    detail::aesEcbClose(alg, key);
    if (!ok) plain.clear();
    return ok;
}

inline bool aesGcmSeal(const BYTE keyBytes[32], const BYTE* iv, size_t ivLen, const BYTE* plain, size_t size,
                       std::vector<BYTE>& cipher, BYTE tag[16]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    BYTE h[16], j0[16], mask[16];
    bool ok = detail::gcmSetup(alg, key, keyBytes, iv, ivLen, h, j0, mask);
    if (!ok) return false;
    cipher.resize(size);
    ok = detail::gcmCtr(key, j0, plain, cipher.data(), size);
    if (ok) detail::gcmTag(h, mask, cipher.data(), size, tag);
    detail::aesEcbClose(alg, key);
    if (!ok) cipher.clear();
    return ok;
}

// ---- gzip (RFC 1952) and raw inflate (RFC 1951) ----

enum class GunzipStatus { Ok, NotGzip, Corrupt, TooLarge };

namespace detail {

struct BitReader {
    const BYTE* data;
    size_t size, pos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;
    bool readBits(int count, uint32_t& out) {
        while (bitCount < count) {
            if (pos >= size) return false;
            bitBuf |= (uint32_t)data[pos++] << bitCount;
            bitCount += 8;
        }
        out = bitBuf & ((1u << count) - 1u);
        bitBuf >>= count;
        bitCount -= count;
        return true;
    }
    bool alignByte() {
        bitBuf = 0;
        bitCount = 0;
        return true;
    }
};

struct Huffman {
    int counts[16] = {};
    std::vector<int> symbols;
    bool build(const int* lengths, int n) {
        memset(counts, 0, sizeof counts);
        for (int i = 0; i < n; ++i) {
            if (lengths[i] < 0 || lengths[i] > 15) return false;
            counts[lengths[i]]++;
        }
        counts[0] = 0;
        int offsets[16] = {};
        int total = 0;
        for (int len = 1; len <= 15; ++len) {
            offsets[len] = total;
            total += counts[len];
        }
        symbols.assign((size_t)total, 0);
        if (total == 0) return true;  // an unused distance table
        int next[16];
        memcpy(next, offsets, sizeof next);
        for (int sym = 0; sym < n; ++sym) {
            int len = lengths[sym];
            if (len == 0) continue;
            symbols[(size_t)next[len]++] = sym;
        }
        // Reject oversubscribed or incomplete codes; a single code of length 1 is allowed.
        int left = 1;
        for (int len = 1; len <= 15; ++len) {
            left <<= 1;
            left -= counts[len];
            if (left < 0) return false;
        }
        return true;
    }
    bool decode(BitReader& r, int& sym) const {
        uint32_t code = 0, first = 0, index = 0;
        for (int len = 1; len <= 15; ++len) {
            uint32_t bit = 0;
            if (!r.readBits(1, bit)) return false;
            code |= bit;
            uint32_t count = (uint32_t)counts[len];
            if (code - first < count) {
                sym = symbols[(size_t)(index + (code - first))];
                return true;
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return false;
    }
};

inline bool buildFixed(Huffman& lit, Huffman& dist) {
    int litLen[288], distLen[32];
    for (int i = 0; i <= 143; ++i) litLen[i] = 8;
    for (int i = 144; i <= 255; ++i) litLen[i] = 9;
    for (int i = 256; i <= 279; ++i) litLen[i] = 7;
    for (int i = 280; i <= 287; ++i) litLen[i] = 8;
    for (int i = 0; i < 32; ++i) distLen[i] = 5;
    return lit.build(litLen, 288) && dist.build(distLen, 32);
}

inline bool buildDynamic(BitReader& r, Huffman& lit, Huffman& dist) {
    uint32_t hlit, hdist, hclen;
    if (!r.readBits(5, hlit) || !r.readBits(5, hdist) || !r.readBits(4, hclen)) return false;
    int nlit = (int)hlit + 257, ndist = (int)hdist + 1, nclen = (int)hclen + 4;
    if (nlit > 286 || ndist > 30) return false;
    static const int order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int codeLens[19] = {};
    for (int i = 0; i < nclen; ++i) {
        uint32_t v = 0;
        if (!r.readBits(3, v)) return false;
        codeLens[order[i]] = (int)v;
    }
    Huffman codeTree;
    if (!codeTree.build(codeLens, 19)) return false;
    int lengths[320] = {};
    int total = nlit + ndist, i = 0;
    while (i < total) {
        int sym = 0;
        if (!codeTree.decode(r, sym)) return false;
        if (sym < 16) {
            lengths[i++] = sym;
        } else {
            int repeat = 0, value = 0;
            uint32_t extra = 0;
            if (sym == 16) {
                if (i == 0) return false;
                value = lengths[i - 1];
                if (!r.readBits(2, extra)) return false;
                repeat = 3 + (int)extra;
            } else if (sym == 17) {
                if (!r.readBits(3, extra)) return false;
                repeat = 3 + (int)extra;
            } else {
                if (!r.readBits(7, extra)) return false;
                repeat = 11 + (int)extra;
            }
            if (i + repeat > total) return false;
            while (repeat--) lengths[i++] = value;
        }
    }
    if (lengths[256] == 0) return false;
    if (!lit.build(lengths, nlit)) return false;
    if (!dist.build(lengths + nlit, ndist)) {
        // A zero-distance tree still builds; if build failed it is corrupt.
        return false;
    }
    return true;
}

inline bool inflateBlock(BitReader& r, const Huffman& lit, const Huffman& dist, std::vector<BYTE>& out,
                         size_t maxOutput, GunzipStatus& status) {
    static const int lenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67,
                                    83, 99, 115, 131, 163, 195, 227, 258};
    static const int lenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5,
                                     5, 0};
    static const int distBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                     1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const int distExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                      12, 12, 13, 13};
    for (;;) {
        int sym = 0;
        if (!lit.decode(r, sym)) {
            status = GunzipStatus::Corrupt;
            return false;
        }
        if (sym < 256) {
            if (out.size() >= maxOutput) {
                status = GunzipStatus::TooLarge;
                return false;
            }
            out.push_back((BYTE)sym);
        } else if (sym == 256) {
            return true;
        } else if (sym <= 285) {
            int lenIndex = sym - 257;
            uint32_t extra = 0;
            if (!r.readBits(lenExtra[lenIndex], extra)) {
                status = GunzipStatus::Corrupt;
                return false;
            }
            size_t length = (size_t)lenBase[lenIndex] + extra;
            int dsym = 0;
            if (!dist.decode(r, dsym) || dsym >= 30) {
                status = GunzipStatus::Corrupt;
                return false;
            }
            if (!r.readBits(distExtra[dsym], extra)) {
                status = GunzipStatus::Corrupt;
                return false;
            }
            size_t distance = (size_t)distBase[dsym] + extra;
            if (distance == 0 || distance > out.size()) {
                status = GunzipStatus::Corrupt;
                return false;
            }
            if (length > maxOutput - out.size()) {
                status = GunzipStatus::TooLarge;
                return false;
            }
            size_t start = out.size() - distance;
            out.reserve(out.size() + length);
            for (size_t i = 0; i < length; ++i) out.push_back(out[start + i]);
        } else {
            status = GunzipStatus::Corrupt;
            return false;
        }
    }
}

inline bool inflateRaw(const BYTE* data, size_t size, size_t maxOutput, std::vector<BYTE>& out,
                       GunzipStatus& status) {
    BitReader r{data, size};
    out.clear();
    for (;;) {
        uint32_t final = 0, type = 0;
        if (!r.readBits(1, final) || !r.readBits(2, type)) {
            status = GunzipStatus::Corrupt;
            return false;
        }
        if (type == 0) {
            r.alignByte();
            if (r.pos + 4 > r.size) {
                status = GunzipStatus::Corrupt;
                return false;
            }
            uint32_t len = (uint32_t)r.data[r.pos] | ((uint32_t)r.data[r.pos + 1] << 8);
            uint32_t nlen = (uint32_t)r.data[r.pos + 2] | ((uint32_t)r.data[r.pos + 3] << 8);
            r.pos += 4;
            if ((len ^ 0xffffu) != nlen || r.pos + len > r.size) {
                status = GunzipStatus::Corrupt;
                return false;
            }
            if (len > maxOutput - out.size()) {
                status = GunzipStatus::TooLarge;
                return false;
            }
            out.insert(out.end(), r.data + r.pos, r.data + r.pos + len);
            r.pos += len;
        } else if (type == 1 || type == 2) {
            Huffman lit, dist;
            if (type == 1) {
                if (!buildFixed(lit, dist)) {
                    status = GunzipStatus::Corrupt;
                    return false;
                }
            } else if (!buildDynamic(r, lit, dist)) {
                status = GunzipStatus::Corrupt;
                return false;
            }
            if (!inflateBlock(r, lit, dist, out, maxOutput, status)) return false;
        } else {
            status = GunzipStatus::Corrupt;
            return false;
        }
        if (final) break;
    }
    status = GunzipStatus::Ok;
    return true;
}

}  // namespace detail

inline GunzipStatus gunzip(const BYTE* data, size_t size, size_t maxOutput, std::vector<BYTE>& out) {
    out.clear();
    if (size < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 0x08) return GunzipStatus::NotGzip;
    BYTE flags = data[3];
    size_t index = 10;
    if (flags & 0x04) {
        if (index + 2 > size) return GunzipStatus::Corrupt;
        size_t extra = (size_t)data[index] | ((size_t)data[index + 1] << 8);
        index += 2;
        if (extra > size - index) return GunzipStatus::Corrupt;
        index += extra;
    }
    auto skipCString = [&]() -> bool {
        while (index < size) {
            if (data[index++] == 0) return true;
        }
        return false;
    };
    if ((flags & 0x08) && !skipCString()) return GunzipStatus::Corrupt;
    if ((flags & 0x10) && !skipCString()) return GunzipStatus::Corrupt;
    if (flags & 0x02) index += 2;
    if (index >= size || size - 8 <= index) return GunzipStatus::Corrupt;
    GunzipStatus status = GunzipStatus::Corrupt;
    if (!detail::inflateRaw(data + index, size - 8 - index, maxOutput, out, status)) {
        out.clear();
        return status;
    }
    return GunzipStatus::Ok;
}

// ---- small JSON reader ----

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool boolean = false;
    std::string number;
    std::string string;
    std::vector<Json> array;
    std::vector<std::pair<std::string, Json>> object;

    const Json* get(const char* key) const {
        if (type != Type::Object) return nullptr;
        for (auto& kv : object)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    bool getInt(long long& out) const {
        if (type != Type::Number) return false;
        long long value = 0;
        auto [ptr, ec] = std::from_chars(number.data(), number.data() + number.size(), value);
        if (ec != std::errc() || ptr != number.data() + number.size()) return false;
        out = value;
        return true;
    }
};

namespace detail {

inline bool jsonHex4(const BYTE* data, size_t size, size_t& pos, uint32_t& out) {
    if (pos + 4 > size) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        BYTE c = data[pos++];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = (v << 4) | (uint32_t)d;
    }
    out = v;
    return true;
}

inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7f) {
        out += (char)cp;
    } else if (cp <= 0x7ff) {
        out += (char)(0xc0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3f));
    } else if (cp <= 0xffff) {
        out += (char)(0xe0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    } else {
        out += (char)(0xf0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3f));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
}

struct JsonParser {
    const BYTE* data;
    size_t size, pos = 0;

    void ws() {
        while (pos < size && (data[pos] == ' ' || data[pos] == '\t' || data[pos] == '\n' || data[pos] == '\r'))
            ++pos;
    }
    bool literal(const char* text, size_t n) {
        if (n > size - pos || memcmp(data + pos, text, n) != 0) return false;
        pos += n;
        return true;
    }
    bool string(std::string& out) {
        if (pos >= size || data[pos++] != '"') return false;
        out.clear();
        while (pos < size) {
            BYTE c = data[pos++];
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c == '\\') {
                if (pos >= size) return false;
                BYTE e = data[pos++];
                switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!jsonHex4(data, size, pos, cp)) return false;
                    if (cp >= 0xd800 && cp <= 0xdbff) {
                        if (pos + 2 > size || data[pos] != '\\' || data[pos + 1] != 'u') return false;
                        pos += 2;
                        uint32_t low = 0;
                        if (!jsonHex4(data, size, pos, low)) return false;
                        if (low < 0xdc00 || low > 0xdfff) return false;
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    } else if (cp >= 0xdc00 && cp <= 0xdfff) {
                        return false;
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return false;
                }
            } else if (c < 0x80) {
                out += (char)c;
            } else {
                int extra;
                uint32_t cp;
                if ((c & 0xe0) == 0xc0) { extra = 1; cp = c & 0x1f; }
                else if ((c & 0xf0) == 0xe0) { extra = 2; cp = c & 0x0f; }
                else if ((c & 0xf8) == 0xf0) { extra = 3; cp = c & 0x07; }
                else return false;
                if (pos + (size_t)extra > size) return false;
                for (int i = 0; i < extra; ++i) {
                    BYTE cont = data[pos++];
                    if ((cont & 0xc0) != 0x80) return false;
                    cp = (cp << 6) | (cont & 0x3f);
                }
                if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
                    cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
                    return false;
                appendUtf8(out, cp);
            }
        }
        return false;
    }
    bool number() {
        size_t start = pos;
        if (pos < size && data[pos] == '-') ++pos;
        if (pos >= size) return false;
        if (data[pos] == '0') {
            ++pos;
        } else if (data[pos] >= '1' && data[pos] <= '9') {
            while (pos < size && data[pos] >= '0' && data[pos] <= '9') ++pos;
        } else {
            return false;
        }
        if (pos < size && data[pos] == '.') {
            ++pos;
            if (pos >= size || data[pos] < '0' || data[pos] > '9') return false;
            while (pos < size && data[pos] >= '0' && data[pos] <= '9') ++pos;
        }
        if (pos < size && (data[pos] == 'e' || data[pos] == 'E')) {
            ++pos;
            if (pos < size && (data[pos] == '+' || data[pos] == '-')) ++pos;
            if (pos >= size || data[pos] < '0' || data[pos] > '9') return false;
            while (pos < size && data[pos] >= '0' && data[pos] <= '9') ++pos;
        }
        return pos > start;
    }
    bool value(Json& out, int depth) {
        if (depth > 64) return false;
        ws();
        if (pos >= size) return false;
        BYTE c = data[pos];
        if (c == '{') {
            ++pos;
            out.type = Json::Type::Object;
            ws();
            if (pos < size && data[pos] == '}') {
                ++pos;
                return true;
            }
            for (;;) {
                ws();
                std::string key;
                if (!string(key)) return false;
                ws();
                if (pos >= size || data[pos++] != ':') return false;
                Json child;
                if (!value(child, depth + 1)) return false;
                bool replaced = false;
                for (auto& kv : out.object)
                    if (kv.first == key) {
                        kv.second = std::move(child);
                        replaced = true;
                        break;
                    }
                if (!replaced) out.object.push_back({std::move(key), std::move(child)});
                ws();
                if (pos >= size) return false;
                if (data[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (data[pos] == '}') {
                    ++pos;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            ++pos;
            out.type = Json::Type::Array;
            ws();
            if (pos < size && data[pos] == ']') {
                ++pos;
                return true;
            }
            for (;;) {
                Json child;
                if (!value(child, depth + 1)) return false;
                out.array.push_back(std::move(child));
                ws();
                if (pos >= size) return false;
                if (data[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (data[pos] == ']') {
                    ++pos;
                    return true;
                }
                return false;
            }
        }
        if (c == '"') {
            out.type = Json::Type::String;
            return string(out.string);
        }
        if (c == 't') {
            out.type = Json::Type::Bool;
            out.boolean = true;
            return literal("true", 4);
        }
        if (c == 'f') {
            out.type = Json::Type::Bool;
            out.boolean = false;
            return literal("false", 5);
        }
        if (c == 'n') {
            out.type = Json::Type::Null;
            return literal("null", 4);
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            out.type = Json::Type::Number;
            size_t start = pos;
            if (!number()) return false;
            out.number.assign((const char*)data + start, pos - start);
            return true;
        }
        return false;
    }
};

}  // namespace detail

inline bool parseJson(const BYTE* data, size_t size, Json& out) {
    detail::JsonParser p{data, size};
    p.ws();
    if (!p.value(out, 0)) return false;
    p.ws();
    return p.pos == size;
}

// ---- RAYCFG3 container ----

inline bool isExport(const BYTE* data, size_t size) {
    static const char magic[8] = {'R', 'A', 'Y', 'C', 'F', 'G', '3', '\n'};
    return size >= 8 && memcmp(data, magic, 8) == 0;
}

inline bool parseHex16(const std::string& text, BYTE out[16]) {
    if (text.size() != 32) return false;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (int i = 0; i < 16; ++i) {
        int hi = nibble(text[i * 2]), lo = nibble(text[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (BYTE)((hi << 4) | lo);
    }
    return true;
}

inline Error decrypt(const std::vector<BYTE>& raw, const std::string& passphrase, std::vector<BYTE>& payload) {
    payload.clear();
    if (!isExport(raw.data(), raw.size())) return Error::NotRaycastFile;
    constexpr size_t kFixedHeader = 12, kMaxHeader = 1024 * 1024, kMaxPayload = 512u << 20;
    if (raw.size() < kFixedHeader) return Error::Corrupt;
    uint32_t headerLength = (uint32_t)raw[8] | ((uint32_t)raw[9] << 8) | ((uint32_t)raw[10] << 16) |
                            ((uint32_t)raw[11] << 24);
    if (headerLength == 0 || headerLength > kMaxHeader || kFixedHeader + (size_t)headerLength >= raw.size())
        return Error::Corrupt;
    size_t payloadStart = kFixedHeader + headerLength;
    size_t payloadEnd = raw.size() - 16;
    if (payloadEnd <= payloadStart) return Error::Corrupt;
    size_t headerCompressed = headerLength;
    std::vector<BYTE> headerJson;
    if (gunzip(raw.data() + kFixedHeader, headerCompressed, kMaxHeader, headerJson) != GunzipStatus::Ok)
        return Error::Corrupt;
    Json header;
    if (!parseJson(headerJson.data(), headerJson.size(), header) || header.type != Json::Type::Object)
        return Error::Corrupt;
    long long schema = 0;
    const Json* schemaJson = header.get("schemaVersion");
    if (!schemaJson || !schemaJson->getInt(schema) || schema != 3) return Error::Corrupt;
    const Json* encryption = header.get("encryption");
    if (!encryption || encryption->type != Json::Type::Object) return Error::Corrupt;
    const Json* ivJson = encryption->get("iv");
    const Json* saltJson = encryption->get("salt");
    if (!ivJson || ivJson->type != Json::Type::String || !saltJson || saltJson->type != Json::Type::String)
        return Error::Corrupt;
    BYTE iv[16], salt[16];
    if (!parseHex16(ivJson->string, iv) || !parseHex16(saltJson->string, salt)) return Error::Corrupt;

    size_t cipherLen = payloadEnd - payloadStart;
    if (cipherLen > kMaxPayload + 64u) return Error::TooLarge;
    std::vector<BYTE> passBytes(passphrase.begin(), passphrase.end());
    std::vector<BYTE> saltBytes(salt, salt + 16);
    std::vector<BYTE> key = scrypt(passBytes, saltBytes, 16384, 8, 1, 32);
    if (!key.empty()) SecureZeroMemory(passBytes.data(), passBytes.size());
    if (key.size() != 32) return Error::Corrupt;
    std::vector<BYTE> gzipped;
    bool opened = aesGcmOpen(key.data(), iv, sizeof iv, raw.data() + payloadStart, cipherLen,
                             raw.data() + payloadEnd, gzipped);
    SecureZeroMemory(key.data(), key.size());
    if (!opened) return Error::IncorrectPassphrase;
    GunzipStatus status = gunzip(gzipped.data(), gzipped.size(), kMaxPayload, payload);
    SecureZeroMemory(gzipped.data(), gzipped.size());
    if (status == GunzipStatus::TooLarge) {
        payload.clear();
        return Error::TooLarge;
    }
    if (status != GunzipStatus::Ok) {
        payload.clear();
        return Error::Corrupt;
    }
    return Error::None;
}

// ---- mapping the payload ----

struct Quicklink {
    std::wstring name, link;
};
struct Snippet {
    std::wstring name, keyword, text;
};
struct Alias {
    std::wstring name, target;
};
struct Favorite {
    std::wstring target;
};
struct Hotkey {
    std::wstring chord, target;
};
struct Clip {
    std::wstring text;
    double createdAt = 0;
    bool pinned = false;
};

struct Parsed {
    std::vector<Quicklink> quicklinks;
    std::vector<Snippet> snippets;
    std::vector<Alias> aliases;
    std::vector<Favorite> favorites;
    std::vector<Hotkey> hotkeys;
    std::vector<Clip> clips;
    size_t skippedQuicklinks = 0, skippedSnippets = 0, skippedAliases = 0, skippedFavorites = 0;
    size_t skippedHotkeys = 0, skippedClips = 0;
};

inline std::optional<double> parseIso8601(const std::string& s) {
    auto digits = [&](size_t at, size_t count, int& out) -> bool {
        if (at + count > s.size()) return false;
        int v = 0;
        for (size_t i = 0; i < count; ++i) {
            char c = s[at + i];
            if (c < '0' || c > '9') return false;
            v = v * 10 + (c - '0');
        }
        out = v;
        return true;
    };
    if (s.size() < 20) return std::nullopt;
    int year, month, day, hour, minute, second;
    if (!digits(0, 4, year) || s[4] != '-' || !digits(5, 2, month) || s[7] != '-' || !digits(8, 2, day) ||
        (s[10] != 'T' && s[10] != 't') || !digits(11, 2, hour) || s[13] != ':' || !digits(14, 2, minute) ||
        s[16] != ':' || !digits(17, 2, second))
        return std::nullopt;
    if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60)
        return std::nullopt;
    static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int maxDay = mdays[month - 1];
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (month == 2 && leap) maxDay = 29;
    if (day > maxDay) return std::nullopt;
    size_t pos = 19;
    double fraction = 0;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        size_t start = pos;
        double scale = 0.1;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
            fraction += (s[pos] - '0') * scale;
            scale *= 0.1;
            ++pos;
        }
        if (pos == start) return std::nullopt;
    }
    int offsetSeconds = 0;
    if (pos < s.size() && (s[pos] == 'Z' || s[pos] == 'z')) {
        ++pos;
    } else if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
        int sign = s[pos] == '+' ? 1 : -1;
        ++pos;
        int oh, om;
        if (!digits(pos, 2, oh) || pos + 2 >= s.size() || s[pos + 2] != ':' || !digits(pos + 3, 2, om))
            return std::nullopt;
        if (oh > 23 || om > 59) return std::nullopt;
        offsetSeconds = sign * (oh * 3600 + om * 60);
        pos += 5;
    } else {
        return std::nullopt;
    }
    if (pos != s.size()) return std::nullopt;
    int y = year - (month <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = (long long)era * 146097 + doe - 719468;
    double seconds = (double)days * 86400.0 + hour * 3600.0 + minute * 60.0 + second + fraction - offsetSeconds;
    return seconds;
}

inline std::wstring rewrittenLink(const std::wstring& link) {
    std::wstring result;
    size_t position = 0;
    while (position < link.size()) {
        size_t opening = link.find(L'{', position);
        if (opening == std::wstring::npos) break;
        size_t closing = link.find(L'}', opening + 1);
        if (closing == std::wstring::npos) break;
        result.append(link, position, opening - position);
        std::wstring body = link.substr(opening + 1, closing - opening - 1);
        std::wstring trimmed = trim(body);
        size_t commandEnd = 0;
        while (commandEnd < trimmed.size() && !snippets::isSpace(trimmed[commandEnd]) && trimmed[commandEnd] != L'=' &&
               trimmed[commandEnd] != L'|')
            ++commandEnd;
        if (lower(trimmed.substr(0, commandEnd)) == L"query") {
            result += L"{argument";
            result.append(trimmed, commandEnd, trimmed.size() - commandEnd);
            result += L"}";
        } else {
            result += L'{' + body + L'}';
        }
        position = closing + 1;
    }
    result.append(link, position, std::wstring::npos);
    return result;
}

inline std::optional<std::wstring> appPathFromCommandId(const std::string& id) {
    size_t at = id.find("::=::");
    if (at == std::string::npos) return std::nullopt;
    std::string tail = id.substr(at + 5);
    if (tail.empty()) return std::nullopt;
    return toWide(tail);
}

inline std::optional<std::wstring> appNameFromPath(const std::wstring& rawPath) {
    std::wstring path = trim(rawPath);
    while (!path.empty() && (path.back() == L'/' || path.back() == L'\\')) path.pop_back();
    size_t at = path.find_last_of(L"/\\");
    std::wstring name = at == std::wstring::npos ? path : path.substr(at + 1);
    if (name.size() >= 4 && _wcsicmp(name.c_str() + name.size() - 4, L".app") == 0) name.resize(name.size() - 4);
    name = trim(name);
    if (name.empty()) return std::nullopt;
    return name;
}

inline std::optional<std::wstring> appNameFromCommand(const Json& command) {
    const Json* id = command.get("id");
    if (!id || id->type != Json::Type::String) return std::nullopt;
    auto path = appPathFromCommandId(id->string);
    if (!path) return std::nullopt;
    return appNameFromPath(*path);
}

inline std::optional<std::wstring> keyNameForCarbonCode(long long code) {
    static const struct {
        int code;
        const wchar_t* name;
    } keys[] = {
        {0, L"A"}, {1, L"S"}, {2, L"D"}, {3, L"F"}, {4, L"H"}, {5, L"G"}, {6, L"Z"}, {7, L"X"}, {8, L"C"},
        {9, L"V"}, {11, L"B"}, {12, L"Q"}, {13, L"W"}, {14, L"E"}, {15, L"R"}, {16, L"Y"}, {17, L"T"},
        {18, L"1"}, {19, L"2"}, {20, L"3"}, {21, L"4"}, {22, L"6"}, {23, L"5"}, {24, L"="}, {25, L"9"},
        {26, L"7"}, {27, L"-"}, {28, L"8"}, {29, L"0"}, {30, L"]"}, {31, L"O"}, {32, L"U"}, {33, L"["},
        {34, L"I"}, {35, L"P"}, {36, L"Enter"}, {37, L"L"}, {38, L"J"}, {39, L"'"}, {40, L"K"}, {41, L";"},
        {42, L"\\"}, {43, L","}, {44, L"/"}, {45, L"N"}, {46, L"M"}, {47, L"."}, {48, L"Tab"}, {49, L"Space"},
        {50, L"`"}, {51, L"Backspace"}, {53, L"Esc"}, {96, L"F5"}, {97, L"F6"}, {98, L"F7"}, {99, L"F3"},
        {100, L"F8"}, {101, L"F9"}, {103, L"F11"}, {105, L"F13"}, {106, L"F16"}, {107, L"F14"}, {109, L"F10"},
        {111, L"F12"}, {113, L"F15"}, {115, L"Home"}, {116, L"PageUp"}, {117, L"Delete"}, {118, L"F4"},
        {119, L"End"}, {120, L"F2"}, {121, L"PageDown"}, {122, L"F1"}, {123, L"Left"}, {124, L"Right"},
        {125, L"Down"}, {126, L"Up"}, {64, L"F17"}, {79, L"F18"}, {80, L"F19"}, {90, L"F20"},
    };
    for (auto& k : keys)
        if (k.code == code) return std::wstring(k.name);
    return std::nullopt;
}

inline std::optional<std::wstring> hotkeyFromJson(const Json* hotkey) {
    if (!hotkey || hotkey->type != Json::Type::Object) return std::nullopt;
    const Json* kind = hotkey->get("kind");
    const Json* shortcut = kind ? kind->get("shortcut") : nullptr;
    if (!shortcut || shortcut->type != Json::Type::Object) return std::nullopt;
    const Json* key = shortcut->get("key");
    if (!key || key->type != Json::Type::Object) return std::nullopt;
    const Json* type = key->get("type");
    const Json* codeJson = key->get("code");
    long long code = 0;
    if (!type || type->type != Json::Type::String || type->string != "LayoutIndependent" || !codeJson ||
        !codeJson->getInt(code))
        return std::nullopt;
    auto keyName = keyNameForCarbonCode(code);
    if (!keyName) return std::nullopt;
    bool meta = false, ctrl = false, alt = false, shift = false;
    if (const Json* mods = shortcut->get("modifiers"); mods && mods->type == Json::Type::Array) {
        for (const Json& entry : mods->array) {
            if (entry.type != Json::Type::Object) continue;
            const Json* mod = entry.get("modifier");
            if (!mod || mod->type != Json::Type::String) continue;
            if (mod->string == "Meta") meta = true;
            else if (mod->string == "Ctrl") ctrl = true;
            else if (mod->string == "Alt") alt = true;
            else if (mod->string == "Shift") shift = true;
        }
    }
    std::wstring chord;
    auto add = [&](const wchar_t* name) {
        if (!chord.empty()) chord += L'+';
        chord += name;
    };
    if (ctrl) add(L"Ctrl");
    if (alt) add(L"Alt");
    if (shift) add(L"Shift");
    if (meta) add(L"Win");
    if (!chord.empty()) chord += L'+';
    chord += *keyName;
    if (!hotkey::parse(chord)) return std::nullopt;
    return chord;
}

inline bool stringField(const Json& object, const char* key, std::wstring& out) {
    const Json* field = object.get(key);
    if (!field || field->type != Json::Type::String) return false;
    out = toWide(field->string);
    return true;
}

inline void mapPayload(const Json& root, double now, Parsed& out) {
    out = Parsed{};
    if (root.type != Json::Type::Object) return;

    // Quicklinks: object with a quicklinks array, or a bare array.
    if (const Json* qroot = root.get("quicklinks")) {
        const Json* entries = nullptr;
        if (qroot->type == Json::Type::Object) entries = qroot->get("quicklinks");
        else if (qroot->type == Json::Type::Array) entries = qroot;
        if (entries && entries->type == Json::Type::Array) {
            for (const Json& entry : entries->array) {
                std::wstring name, link;
                if (entry.type != Json::Type::Object || !stringField(entry, "name", name) ||
                    !stringField(entry, "link", link)) {
                    out.skippedQuicklinks++;
                    continue;
                }
                name = trim(name);
                link = trim(link);
                std::wstring rewritten = rewrittenLink(link);
                if (name.empty() || trim(rewritten).empty()) {
                    out.skippedQuicklinks++;
                    continue;
                }
                out.quicklinks.push_back({name, trim(rewritten)});
            }
        }
    }

    // Snippets: top-level snippets object holding a snippets array.
    if (const Json* sroot = root.get("snippets"); sroot && sroot->type == Json::Type::Object) {
        if (const Json* entries = sroot->get("snippets"); entries && entries->type == Json::Type::Array) {
            for (const Json& entry : entries->array) {
                std::wstring title, text, keyword;
                if (entry.type != Json::Type::Object || !stringField(entry, "title", title) ||
                    !stringField(entry, "text", text)) {
                    out.skippedSnippets++;
                    continue;
                }
                if (trim(title).empty()) {
                    out.skippedSnippets++;
                    continue;
                }
                if (stringField(entry, "keyword", keyword)) keyword = trim(keyword);
                else keyword.clear();
                out.snippets.push_back({trim(title), keyword, text});
            }
        }
    }

    const Json* settings = root.get("settings");
    const Json* commands = settings && settings->type == Json::Type::Object ? settings->get("commands") : nullptr;
    if (commands && commands->type == Json::Type::Array) {
        struct OrderedFavorite {
            long long order;
            std::wstring target;
        };
        std::vector<OrderedFavorite> orderedFavorites;
        for (const Json& command : commands->array) {
            if (command.type != Json::Type::Object) continue;
            const Json* extJson = command.get("extensionId");
            if (!extJson || extJson->type != Json::Type::String) continue;
            const std::string& ext = extJson->string;

            // Hotkeys for the built-in commands and applications upstream maps.
            if (const Json* hk = command.get("macosHotkey"); hk && hk->type != Json::Type::Null) {
                if (ext == "e:r:clipboard-history" || ext == "e:r:emoji-picker" || ext == "e:r:applications") {
                    std::optional<std::wstring> target;
                    if (ext == "e:r:clipboard-history") target = L"tinycast:clipboard";
                    else if (ext == "e:r:emoji-picker") target = L"tinycast:emoji";
                    else target = appNameFromCommand(command);
                    auto chord = hotkeyFromJson(hk);
                    if (!target || !chord) out.skippedHotkeys++;
                    else out.hotkeys.push_back({*chord, *target});
                }
            }

            if (ext != "e:r:applications") continue;
            auto app = appNameFromCommand(command);

            // Aliases.
            if (std::wstring alias; stringField(command, "alias", alias)) {
                alias = trim(alias);
                if (!alias.empty()) {
                    if (!app) out.skippedAliases++;
                    else out.aliases.push_back({alias, *app});
                }
            }

            // Favorites.
            if (const Json* orderJson = command.get("favoriteOrder")) {
                if (orderJson->type != Json::Type::Null) {
                    long long order = 0;
                    bool isInt = orderJson->getInt(order);
                    if (!isInt || !app) out.skippedFavorites++;
                    else orderedFavorites.push_back({order, *app});
                }
            }
        }
        std::stable_sort(orderedFavorites.begin(), orderedFavorites.end(),
                         [](const OrderedFavorite& a, const OrderedFavorite& b) { return a.order < b.order; });
        for (auto& fav : orderedFavorites) out.favorites.push_back({fav.target});
    }

    // Clipboard history: text entries only.
    const Json* cbRoot = root.get("clipboardHistory");
    const Json* entries = cbRoot && cbRoot->type == Json::Type::Object ? cbRoot->get("clipboardEntries") : nullptr;
    if (entries && entries->type == Json::Type::Array) {
        for (const Json& entry : entries->array) {
            if (entry.type != Json::Type::Object) {
                out.skippedClips++;
                continue;
            }
            double createdAt = now;
            if (const Json* created = entry.get("createdAt"); created && created->type == Json::Type::String) {
                if (auto parsed = parseIso8601(created->string)) createdAt = *parsed;
            }
            bool pinned = false;
            if (const Json* pinnedJson = entry.get("pinned"); pinnedJson && pinnedJson->type == Json::Type::Bool)
                pinned = pinnedJson->boolean;
            const Json* textRep = nullptr;
            if (const Json* items = entry.get("items"); items && items->type == Json::Type::Array) {
                for (const Json& item : items->array) {
                    if (item.type != Json::Type::Object) continue;
                    const Json* reps = item.get("representations");
                    if (!reps || reps->type != Json::Type::Array) continue;
                    for (const Json& rep : reps->array) {
                        if (rep.type != Json::Type::Object || textRep) continue;
                        const Json* mime = rep.get("mimeType");
                        if (mime && mime->type == Json::Type::String && mime->string.rfind("text/plain", 0) == 0)
                            textRep = &rep;
                    }
                    if (textRep) break;
                }
            }
            const Json* content = textRep ? textRep->get("content") : nullptr;
            if (content && content->type == Json::Type::String && !content->string.empty()) {
                std::wstring text = toWide(content->string);
                if (!text.empty()) {
                    out.clips.push_back({std::move(text), createdAt, pinned});
                    continue;
                }
            }
            out.skippedClips++;
        }
    }
}

// ---- merging into Tinycast's formats ----

struct Counts {
    size_t imported = 0, skipped = 0;
};

struct Summary {
    Counts quicklinks, snippets, aliases, favorites, hotkeys, clipboard;
    bool settingsChanged = false, snippetsChanged = false, clipboardChanged = false;
};

inline std::wstring eolFor(const std::wstring& text) {
    if (text.find(L"\r\n") != std::wstring::npos) return L"\r\n";
    if (text.find(L'\n') != std::wstring::npos) return L"\n";
    return L"\r\n";
}

namespace detail {

inline bool headerLine(const std::wstring& line, std::wstring& name) {
    std::wstring t = trim(line);
    if (t.size() < 2 || t.front() != L'[' || t.back() != L']') return false;
    name = trim(t.substr(1, t.size() - 2));
    return true;
}

// Returns the section's [contentStart, contentEnd) range in text.
inline bool findSection(const std::wstring& text, const std::wstring& name, size_t& start, size_t& end) {
    size_t pos = 0;
    bool inTarget = false;
    while (pos < text.size()) {
        size_t lineStart = pos;
        size_t lineEnd = pos;
        while (lineEnd < text.size() && text[lineEnd] != L'\r' && text[lineEnd] != L'\n') ++lineEnd;
        size_t next = lineEnd;
        if (next < text.size() && text[next] == L'\r') ++next;
        if (next < text.size() && text[next] == L'\n') ++next;
        std::wstring line = text.substr(lineStart, lineEnd - lineStart);
        std::wstring header;
        if (headerLine(line, header)) {
            if (inTarget) {
                end = lineStart;
                return true;
            }
            if (_wcsicmp(header.c_str(), name.c_str()) == 0) {
                start = next;
                inTarget = true;
            }
        }
        pos = next;
        if (pos == lineStart) break;
    }
    if (!inTarget) return false;
    end = text.size();
    return true;
}

inline std::vector<userlists::Pair> sectionEntries(const std::wstring& text, const std::wstring& name) {
    size_t start = 0, end = 0;
    if (!findSection(text, name, start, end)) return {};
    return userlists::parse(text.substr(start, end - start));
}

inline void appendSection(std::wstring& text, const std::wstring& name, const std::vector<std::wstring>& lines) {
    if (lines.empty()) return;
    std::wstring eol = eolFor(text);
    size_t start = 0, end = 0;
    if (!findSection(text, name, start, end)) {
        if (!text.empty() && text.back() != L'\n' && text.back() != L'\r') text += eol;
        text += L"[" + name + L"]" + eol;
        for (auto& line : lines) text += line + eol;
        return;
    }
    std::wstring insert;
    if (end > 0 && text[end - 1] != L'\n' && text[end - 1] != L'\r') insert += eol;
    for (auto& line : lines) insert += line + eol;
    text.insert(end, insert);
}

inline bool hasLineBreak(const std::wstring& s) {
    return s.find_first_of(L"\r\n") != std::wstring::npos || s.find(L'\0') != std::wstring::npos;
}

}  // namespace detail

inline std::wstring mergeSettings(const std::wstring& existing, const Parsed& parsed, Summary& summary) {
    std::wstring text = existing;
    summary.quicklinks.skipped += parsed.skippedQuicklinks;
    summary.aliases.skipped += parsed.skippedAliases;
    summary.favorites.skipped += parsed.skippedFavorites;
    summary.hotkeys.skipped += parsed.skippedHotkeys;

    // [Quicklinks]
    {
        std::set<std::wstring> names, links;
        for (auto& [name, target] : detail::sectionEntries(text, L"Quicklinks")) {
            names.insert(lower(trim(name)));
            links.insert(trim(target));
        }
        std::vector<std::wstring> added;
        for (auto& q : parsed.quicklinks) {
            std::wstring name = trim(q.name), link = trim(q.link);
            if (name.empty() || link.empty() || detail::hasLineBreak(name) || detail::hasLineBreak(link) ||
                name.find(L'=') != std::wstring::npos) {
                summary.quicklinks.skipped++;
                continue;
            }
            std::wstring normName = lower(name), normLink = link;
            if (names.contains(normName) || links.contains(normLink)) {
                summary.quicklinks.skipped++;
                continue;
            }
            names.insert(normName);
            links.insert(normLink);
            added.push_back(name + L"=" + link);
        }
        if (!added.empty()) {
            detail::appendSection(text, L"Quicklinks", added);
            summary.quicklinks.imported += added.size();
        }
    }

    // [Aliases]
    {
        std::set<std::wstring> existingNames;
        for (auto& [name, target] : detail::sectionEntries(text, L"Aliases")) existingNames.insert(lower(trim(name)));
        std::vector<std::wstring> added;
        for (auto& a : parsed.aliases) {
            std::wstring name = trim(a.name), target = trim(a.target);
            if (name.empty() || target.empty() || detail::hasLineBreak(name) || detail::hasLineBreak(target) ||
                name.find(L'=') != std::wstring::npos) {
                summary.aliases.skipped++;
                continue;
            }
            std::wstring norm = lower(name);
            if (existingNames.contains(norm)) {
                summary.aliases.skipped++;
                continue;
            }
            existingNames.insert(norm);
            added.push_back(name + L"=" + target);
        }
        if (!added.empty()) {
            detail::appendSection(text, L"Aliases", added);
            summary.aliases.imported += added.size();
        }
    }

    // [Favorites]
    {
        std::set<std::wstring> existingTargets;
        for (auto& target : userlists::parseFavorites(
                 [&] {
                     size_t s = 0, e = 0;
                     return detail::findSection(text, L"Favorites", s, e) ? text.substr(s, e - s) : std::wstring();
                 }()))
            existingTargets.insert(lower(trim(target)));
        int maxNumber = 0;
        for (auto& [key, value] : detail::sectionEntries(text, L"Favorites")) {
            if (key.empty() || key.size() > 9 ||
                !std::all_of(key.begin(), key.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
                continue;
            int number = _wtoi(key.c_str());
            if (number > maxNumber) maxNumber = number;
        }
        std::vector<std::wstring> added;
        for (auto& f : parsed.favorites) {
            std::wstring target = trim(f.target);
            if (target.empty() || detail::hasLineBreak(target)) {
                summary.favorites.skipped++;
                continue;
            }
            std::wstring norm = lower(target);
            if (existingTargets.contains(norm)) {
                summary.favorites.skipped++;
                continue;
            }
            existingTargets.insert(norm);
            added.push_back(std::to_wstring(++maxNumber) + L"=" + target);
        }
        if (!added.empty()) {
            detail::appendSection(text, L"Favorites", added);
            summary.favorites.imported += added.size();
        }
    }

    // [Hotkeys]
    {
        std::set<std::wstring> existingChords, existingTargets;
        for (auto& [chord, target] : detail::sectionEntries(text, L"Hotkeys")) {
            existingChords.insert(lower(trim(chord)));
            existingTargets.insert(lower(trim(target)));
        }
        std::vector<std::wstring> added;
        for (auto& h : parsed.hotkeys) {
            std::wstring chord = trim(h.chord), target = trim(h.target);
            if (chord.empty() || target.empty() || chord.find(L'=') != std::wstring::npos ||
                detail::hasLineBreak(chord) || detail::hasLineBreak(target) || !hotkey::parse(chord)) {
                summary.hotkeys.skipped++;
                continue;
            }
            std::wstring normChord = lower(chord), normTarget = lower(target);
            if (existingChords.contains(normChord) || existingTargets.contains(normTarget)) {
                summary.hotkeys.skipped++;
                continue;
            }
            existingChords.insert(normChord);
            existingTargets.insert(normTarget);
            added.push_back(chord + L"=" + target);
        }
        if (!added.empty()) {
            detail::appendSection(text, L"Hotkeys", added);
            summary.hotkeys.imported += added.size();
        }
    }

    summary.settingsChanged =
        summary.quicklinks.imported + summary.aliases.imported + summary.favorites.imported + summary.hotkeys.imported >
        0;
    return text;
}

inline std::wstring mergeSnippets(const std::wstring& existing, const Parsed& parsed, Summary& summary) {
    std::wstring text = existing;
    summary.snippets.skipped += parsed.skippedSnippets;
    std::set<std::pair<std::wstring, std::wstring>> existingPairs;
    for (auto& s : snippets::parse(existing)) existingPairs.insert({s.name, s.text});
    std::wstring eol = eolFor(text);
    std::wstring out = text;
    size_t added = 0;
    auto hasTerminatorLine = [](const std::wstring& body) {
        size_t pos = 0;
        while (pos <= body.size()) {
            size_t end = pos;
            while (end < body.size() && body[end] != L'\n') ++end;
            size_t len = end - pos;
            if (len > 0 && body[pos + len - 1] == L'\r') --len;
            if (body.compare(pos, len, L"===") == 0) return true;
            if (end >= body.size()) break;
            pos = end + 1;
        }
        return false;
    };
    for (auto& s : parsed.snippets) {
        std::wstring name = trim(s.name), keyword = trim(s.keyword);
        if (name.empty() || detail::hasLineBreak(name) || detail::hasLineBreak(keyword) ||
            s.text.find(L'\0') != std::wstring::npos || hasTerminatorLine(s.text)) {
            summary.snippets.skipped++;
            continue;
        }
        if (!existingPairs.insert({name, s.text}).second) {
            summary.snippets.skipped++;
            continue;
        }
        if (!out.empty() && out.back() != L'\n' && out.back() != L'\r') out += eol;
        out += L"[" + name + L"]" + eol;
        if (!keyword.empty()) out += L"keyword=" + keyword + eol;
        out += L"---" + eol;
        out += s.text;
        out += eol + L"===" + eol;
        added++;
    }
    if (added) summary.snippets.imported += added;
    summary.snippetsChanged = added > 0;
    return added ? out : existing;
}

inline void mergeClipboard(clip::History& history, const Parsed& parsed, double now, Summary& summary) {
    summary.clipboard.skipped += parsed.skippedClips;
    for (auto& c : parsed.clips) {
        bool duplicate = false;
        for (auto& e : history.entries)
            if (e.kind == clip::Kind::Text && e.text == c.text) {
                duplicate = true;
                break;
            }
        if (duplicate || c.text.empty()) {
            summary.clipboard.skipped++;
            continue;
        }
        double at = c.createdAt != 0 ? c.createdAt : now;
        if (!history.add(c.text, at)) {
            summary.clipboard.skipped++;
            continue;
        }
        for (auto& e : history.entries)
            if (e.kind == clip::Kind::Text && e.text == c.text) {
                e.copiedAt = at;
                e.pinnedAt = c.pinned ? at : 0;
                break;
            }
        summary.clipboard.imported++;
    }
    summary.clipboardChanged = summary.clipboard.imported > 0;
}

}  // namespace raycastimport
