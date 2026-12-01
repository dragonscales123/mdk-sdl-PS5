// MDK PS5 - the part of .NET's System.Security.Cryptography.Native that MDK
// reaches, without OpenSSL (none on the console).
//
// MDK hashes with SHA-256 only (HD texture mod keys, save snapshots), so that
// digest is implemented here (FIPS 180-4); every other algorithm reports
// "unsupported" (a null EVP_MD), which .NET turns into a managed exception or
// an IsSupported of false. Random bytes come from arc4random_buf. The names
// and signatures are dotnet/runtime's (pal_evp.h, pal_err.h, pal_ssl.h,
// pal_random.h); tools/link-title.sh keeps them local to the title.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void arc4random_buf(void *buf, size_t nbytes);

typedef struct mdk_evp_md {
    int id;
    int size;
} EVP_MD;

typedef struct mdk_sha256 {
    uint32_t state[8];
    uint64_t bytes;
    uint8_t block[64];
    uint32_t used;
} mdk_sha256;

typedef struct mdk_evp_md_ctx {
    const EVP_MD *md;
    mdk_sha256 sha256;
} EVP_MD_CTX;

enum { MDK_SHA256 = 1, MDK_SHA256_SIZE = 32, MDK_MAX_MD_SIZE = 64 };
static const EVP_MD sha256_md = { MDK_SHA256, MDK_SHA256_SIZE };

// ---- SHA-256 ----------------------------------------------------------------
static const uint32_t k256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t rotr(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

static void sha256_block(mdk_sha256 *s, const uint8_t *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->state[0], b = s->state[1], c = s->state[2], d = s->state[3];
    uint32_t e = s->state[4], f = s->state[5], g = s->state[6], h = s->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k256[i] + w[i];
        uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    s->state[0] += a; s->state[1] += b; s->state[2] += c; s->state[3] += d;
    s->state[4] += e; s->state[5] += f; s->state[6] += g; s->state[7] += h;
}

static void sha256_init(mdk_sha256 *s)
{
    static const uint32_t start[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                       0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->state, start, sizeof start);
    s->bytes = 0;
    s->used = 0;
}

static void sha256_update(mdk_sha256 *s, const uint8_t *p, size_t n)
{
    s->bytes += n;
    while (n > 0) {
        size_t take = 64 - s->used < n ? 64 - s->used : n;
        memcpy(s->block + s->used, p, take);
        s->used += (uint32_t)take;
        p += take;
        n -= take;
        if (s->used == 64) {
            sha256_block(s, s->block);
            s->used = 0;
        }
    }
}

static void sha256_final(mdk_sha256 *s, uint8_t out[32])
{
    uint64_t bits = s->bytes * 8;
    uint8_t pad = 0x80;
    sha256_update(s, &pad, 1);
    uint8_t zero = 0;
    while (s->used != 56) {
        sha256_update(s, &zero, 1);
    }
    uint8_t length[8];
    for (int i = 0; i < 8; i++) {
        length[i] = (uint8_t)(bits >> (56 - 8 * i));
    }
    sha256_update(s, length, 8);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(s->state[i] >> 24);
        out[4 * i + 1] = (uint8_t)(s->state[i] >> 16);
        out[4 * i + 2] = (uint8_t)(s->state[i] >> 8);
        out[4 * i + 3] = (uint8_t)s->state[i];
    }
}

// ---- The CryptoNative entry points .NET calls -------------------------------
int32_t CryptoNative_EnsureOpenSslInitialized(void)
{
    return 0; // nothing to initialise
}

const EVP_MD *CryptoNative_EvpSha256(void) { return &sha256_md; }
const EVP_MD *CryptoNative_EvpMd5(void) { return NULL; }
const EVP_MD *CryptoNative_EvpSha1(void) { return NULL; }
const EVP_MD *CryptoNative_EvpSha384(void) { return NULL; }
const EVP_MD *CryptoNative_EvpSha512(void) { return NULL; }
const EVP_MD *CryptoNative_EvpSha3_256(void) { return NULL; }
const EVP_MD *CryptoNative_EvpSha3_384(void) { return NULL; }
const EVP_MD *CryptoNative_EvpSha3_512(void) { return NULL; }
const EVP_MD *CryptoNative_EvpShake128(void) { return NULL; }
const EVP_MD *CryptoNative_EvpShake256(void) { return NULL; }

int32_t CryptoNative_EvpMdSize(const EVP_MD *md)
{
    return md ? md->size : 0;
}

int32_t CryptoNative_GetMaxMdSize(void)
{
    return MDK_MAX_MD_SIZE;
}

EVP_MD_CTX *CryptoNative_EvpMdCtxCreate(const EVP_MD *type)
{
    if (type != &sha256_md) {
        return NULL;
    }
    EVP_MD_CTX *ctx = malloc(sizeof *ctx);
    if (ctx) {
        ctx->md = type;
        sha256_init(&ctx->sha256);
    }
    return ctx;
}

void CryptoNative_EvpMdCtxDestroy(EVP_MD_CTX *ctx)
{
    free(ctx);
}

int32_t CryptoNative_EvpDigestReset(EVP_MD_CTX *ctx, const EVP_MD *type)
{
    if (!ctx || type != &sha256_md) {
        return 0;
    }
    ctx->md = type;
    sha256_init(&ctx->sha256);
    return 1;
}

int32_t CryptoNative_EvpDigestUpdate(EVP_MD_CTX *ctx, const void *d, int32_t cnt)
{
    if (!ctx || cnt < 0 || (cnt > 0 && !d)) {
        return 0;
    }
    sha256_update(&ctx->sha256, d, (size_t)cnt);
    return 1;
}

int32_t CryptoNative_EvpDigestFinalEx(EVP_MD_CTX *ctx, uint8_t *md, uint32_t *s)
{
    if (!ctx || !md) {
        return 0;
    }
    sha256_final(&ctx->sha256, md);
    if (s) {
        *s = MDK_SHA256_SIZE;
    }
    return 1;
}

int32_t CryptoNative_EvpDigestOneShot(const EVP_MD *type, const void *source, int32_t sourceSize, uint8_t *md,
                                      uint32_t *mdSize)
{
    if (type != &sha256_md || sourceSize < 0 || (sourceSize > 0 && !source) || !md) {
        return 0;
    }
    mdk_sha256 s;
    sha256_init(&s);
    sha256_update(&s, source, (size_t)sourceSize);
    sha256_final(&s, md);
    if (mdSize) {
        *mdSize = MDK_SHA256_SIZE;
    }
    return 1;
}

int32_t CryptoNative_GetRandomBytes(uint8_t *buf, int32_t num)
{
    if (num < 0 || (num > 0 && !buf)) {
        return 0;
    }
    arc4random_buf(buf, (size_t)num);
    return 1;
}

uint64_t CryptoNative_ErrGetExceptionError(int32_t *isAllocFailure)
{
    if (isAllocFailure) {
        *isAllocFailure = 0;
    }
    return 0;
}

void CryptoNative_ErrErrorStringN(uint64_t e, char *buf, int32_t len)
{
    (void)e;
    if (buf && len > 0) {
        snprintf(buf, (size_t)len, "this algorithm is not available on the PS5 (SHA-256 only)");
    }
}
