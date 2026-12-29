/* SHA-512 (FIPS 180-4), PBKDF2 (RFC 8018), AES-256 (FIPS 197) in GCM (SP 800-38D), CRC-32, MurmurHash3 (x86, 32 bit). */
#include "crypt.h"

#include <string.h>

/* ---- SHA-512 ---- */

typedef struct {
  uint64_t h[8];
  uint8_t block[128];
  size_t used;
  uint64_t total;
} sha512;

static const uint64_t K[80] = {
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
    0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
    0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
    0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
    0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
    0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
    0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
    0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
    0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
    0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
    0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
    0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
    0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817};

static uint64_t ror(uint64_t x, int n) { return x >> n | x << (64 - n); }

static void sha_block(uint64_t h[8], const uint8_t *p) {
  uint64_t w[80], s[8];
  for (int i = 0; i < 16; i++) {
    w[i] = 0;
    for (int j = 0; j < 8; j++) w[i] = w[i] << 8 | p[i * 8 + j];
  }
  for (int i = 16; i < 80; i++)
    w[i] = (ror(w[i - 2], 19) ^ ror(w[i - 2], 61) ^ w[i - 2] >> 6) + w[i - 7] +
           (ror(w[i - 15], 1) ^ ror(w[i - 15], 8) ^ w[i - 15] >> 7) + w[i - 16];
  memcpy(s, h, sizeof s);
  for (int i = 0; i < 80; i++) {
    uint64_t a = s[7] + (ror(s[4], 14) ^ ror(s[4], 18) ^ ror(s[4], 41)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
    uint64_t b = (ror(s[0], 28) ^ ror(s[0], 34) ^ ror(s[0], 39)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
    memmove(s + 1, s, 7 * sizeof *s);
    s[4] += a;
    s[0] = a + b;
  }
  for (int i = 0; i < 8; i++) h[i] += s[i];
}

static void sha_start(sha512 *c) {
  static const uint64_t first[8] = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
                                    0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
  memcpy(c->h, first, sizeof first);
  c->used = 0;
  c->total = 0;
}

static void sha_add(sha512 *c, const void *data, size_t len) {
  const uint8_t *p = data;
  c->total += len;
  while (len) {
    size_t n = 128 - c->used < len ? 128 - c->used : len;
    memcpy(c->block + c->used, p, n);
    c->used += n;
    p += n;
    len -= n;
    if (c->used == 128) {
      sha_block(c->h, c->block);
      c->used = 0;
    }
  }
}

static void sha_end(sha512 *c, uint8_t out[64]) {
  uint64_t bits = c->total * 8;
  c->block[c->used++] = 0x80;
  if (c->used > 112) {
    memset(c->block + c->used, 0, 128 - c->used);
    sha_block(c->h, c->block);
    c->used = 0;
  }
  memset(c->block + c->used, 0, 120 - c->used);
  for (int i = 0; i < 8; i++) c->block[120 + i] = (uint8_t)(bits >> (56 - 8 * i));
  sha_block(c->h, c->block);
  for (int i = 0; i < 64; i++) out[i] = (uint8_t)(c->h[i / 8] >> (56 - 8 * (i % 8)));
}

void pbkdf2_sha512(const char *password, const char *salt, int rounds, uint8_t *key, size_t key_len) {
  uint8_t pad[128] = {0}, u[64], sum[64];
  size_t len = strlen(password);
  sha512 inner, outer, c;
  if (len > 128) {
    sha_start(&c);
    sha_add(&c, password, len);
    sha_end(&c, pad);
  } else {
    memcpy(pad, password, len);
  }
  for (int i = 0; i < 128; i++) pad[i] ^= 0x36;
  sha_start(&inner);
  sha_add(&inner, pad, 128);
  for (int i = 0; i < 128; i++) pad[i] ^= 0x36 ^ 0x5c;
  sha_start(&outer);
  sha_add(&outer, pad, 128);
  for (int r = 0; r < rounds; r++) {
    c = inner;
    if (r) {
      sha_add(&c, u, 64);
    } else {
      sha_add(&c, salt, strlen(salt));
      sha_add(&c, "\0\0\0\1", 4);
    }
    sha_end(&c, u);
    c = outer;
    sha_add(&c, u, 64);
    sha_end(&c, u);
    for (int i = 0; i < 64; i++) sum[i] = r ? sum[i] ^ u[i] : u[i];
  }
  memcpy(key, sum, key_len < 64 ? key_len : 64);
}

/* ---- AES-256-GCM ---- */

static uint8_t sbox[256];

static uint8_t twice(uint8_t x) { return (uint8_t)(x << 1 ^ (x >> 7) * 0x1b); }

static void make_sbox(void) {
  uint8_t p = 1, q = 1;
  do { /* p runs through the field, q is its inverse */
    p = p ^ twice(p);
    q ^= (uint8_t)(q << 1);
    q ^= (uint8_t)(q << 2);
    q ^= (uint8_t)(q << 4);
    if (q & 0x80) q ^= 0x09;
    uint8_t x = q;
    for (int i = 1; i < 5; i++) x ^= (uint8_t)(q << i | q >> (8 - i));
    sbox[p] = x ^ 0x63;
  } while (p != 1);
  sbox[0] = 0x63;
}

static void aes_block(const uint8_t *rk, const uint8_t in[16], uint8_t out[16]) {
  uint8_t s[16], t[16];
  for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];
  for (int round = 1; round <= 14; round++) {
    for (int i = 0; i < 16; i++) t[i] = sbox[s[(i + 4 * (i % 4)) % 16]];
    rk += 16;
    for (int c = 0; c < 16; c += 4) {
      uint8_t *a = t + c;
      uint8_t all = round < 14 ? a[0] ^ a[1] ^ a[2] ^ a[3] : 0, first = a[0];
      for (int i = 0; i < 4; i++) {
        uint8_t next = i < 3 ? a[i + 1] : first;
        s[c + i] = (round < 14 ? (uint8_t)(a[i] ^ all ^ twice(a[i] ^ next)) : a[i]) ^ rk[c + i];
      }
    }
  }
  memcpy(out, s, 16);
}

static uint64_t read64(const uint8_t *p) {
  uint64_t v = 0;
  for (int i = 0; i < 8; i++) v = v << 8 | p[i];
  return v;
}

static void write64(uint8_t *p, uint64_t v) {
  for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (56 - 8 * i));
}

void gcm_init(gcm_key *k, const uint8_t key[32]) {
  make_sbox();
  uint8_t *rk = k->round_keys, factor = 1;
  memcpy(rk, key, 32);
  for (int i = 32; i < 240; i += 4) {
    uint8_t t[4];
    memcpy(t, rk + i - 4, 4);
    if (i % 32 == 0) {
      uint8_t first = t[0];
      t[0] = sbox[t[1]] ^ factor;
      t[1] = sbox[t[2]];
      t[2] = sbox[t[3]];
      t[3] = sbox[first];
      factor = twice(factor);
    } else if (i % 32 == 16) {
      for (int j = 0; j < 4; j++) t[j] = sbox[t[j]];
    }
    for (int j = 0; j < 4; j++) rk[i + j] = rk[i - 32 + j] ^ t[j];
  }
  uint8_t h[16] = {0};
  aes_block(k->round_keys, h, h);
  uint64_t high = read64(h), low = read64(h + 8);
  k->table_high[0] = k->table_low[0] = 0;
  for (int i = 8; i; i >>= 1) { /* the key times 1, x, x², x³ */
    k->table_high[i] = high;
    k->table_low[i] = low;
    uint64_t carry = low & 1;
    low = high << 63 | low >> 1;
    high = high >> 1 ^ (carry ? 0xe100000000000000 : 0);
  }
  for (int i = 2; i < 16; i <<= 1)
    for (int j = 1; j < i; j++) {
      k->table_high[i + j] = k->table_high[i] ^ k->table_high[j];
      k->table_low[i + j] = k->table_low[i] ^ k->table_low[j];
    }
}

static void ghash(const gcm_key *k, uint8_t x[16], const uint8_t *data, size_t len) {
  /* What the four bits that fall out at the end add at the top. */
  static const uint16_t back[16] = {0x0000, 0x1c20, 0x3840, 0x2460, 0x7080, 0x6ca0, 0x48c0, 0x54e0,
                                    0xe100, 0xfd20, 0xd940, 0xc560, 0x9180, 0x8da0, 0xa9c0, 0xb5e0};
  while (len) {
    size_t n = len < 16 ? len : 16;
    for (size_t i = 0; i < n; i++) x[i] ^= data[i];
    data += n;
    len -= n;
    uint64_t high = 0, low = 0;
    for (int i = 31; i >= 0; i--) {
      if (i < 31) {
        unsigned out = low & 15;
        low = high << 60 | low >> 4;
        high = high >> 4 ^ (uint64_t)back[out] << 48;
      }
      unsigned nibble = i & 1 ? x[i / 2] & 15 : x[i / 2] >> 4;
      high ^= k->table_high[nibble];
      low ^= k->table_low[nibble];
    }
    write64(x, high);
    write64(x + 8, low);
  }
}

static void gcm_tag(const gcm_key *k, const uint8_t iv[12], const uint8_t *data, size_t len, uint8_t tag[16]) {
  uint8_t x[16] = {0}, sizes[16] = {0}, counter[16] = {0}, mask[16];
  ghash(k, x, data, len);
  write64(sizes + 8, (uint64_t)len * 8);
  ghash(k, x, sizes, 16);
  memcpy(counter, iv, 12);
  counter[15] = 1;
  aes_block(k->round_keys, counter, mask);
  for (int i = 0; i < 16; i++) tag[i] = x[i] ^ mask[i];
}

static void gcm_stream(const gcm_key *k, const uint8_t iv[12], uint8_t *data, size_t len) {
  uint8_t counter[16], mask[16];
  memcpy(counter, iv, 12);
  uint32_t n = 2;
  for (size_t at = 0; at < len; at += 16, n++) {
    for (int i = 0; i < 4; i++) counter[12 + i] = (uint8_t)(n >> (24 - 8 * i));
    aes_block(k->round_keys, counter, mask);
    for (size_t i = 0; i < 16 && at + i < len; i++) data[at + i] ^= mask[i];
  }
}

void gcm_encrypt(const gcm_key *k, const uint8_t iv[12], uint8_t *data, size_t len, uint8_t tag[16]) {
  gcm_stream(k, iv, data, len);
  gcm_tag(k, iv, data, len, tag);
}

int gcm_decrypt(const gcm_key *k, const uint8_t iv[12], uint8_t *data, size_t len, const uint8_t tag[16]) {
  uint8_t own[16], different = 0;
  gcm_tag(k, iv, data, len, own);
  for (int i = 0; i < 16; i++) different |= own[i] ^ tag[i];
  if (different) return 0;
  gcm_stream(k, iv, data, len);
  return 1;
}

/* ---- Checksums and base64 ---- */

uint32_t crc32_of(const uint8_t *data, size_t len) {
  static uint32_t table[256];
  if (!table[1])
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int j = 0; j < 8; j++) c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0);
      table[i] = c;
    }
  uint32_t c = ~0u;
  for (size_t i = 0; i < len; i++) c = c >> 8 ^ table[(c ^ data[i]) & 255];
  return ~c;
}

static uint32_t rol32(uint32_t x, int n) { return x << n | x >> (32 - n); }

uint32_t murmur3(const char *text, size_t len) {
  const uint8_t *p = (const uint8_t *)text;
  uint32_t h = 0, k = 0;
  size_t i = 0;
  for (; i + 4 <= len; i += 4) {
    k = (uint32_t)p[i] | (uint32_t)p[i + 1] << 8 | (uint32_t)p[i + 2] << 16 | (uint32_t)p[i + 3] << 24;
    h ^= rol32(k * 0xcc9e2d51u, 15) * 0x1b873593u;
    h = rol32(h, 13) * 5 + 0xe6546b64u;
  }
  k = 0;
  for (size_t j = len; j > i; j--) k = k << 8 | p[j - 1];
  if (len > i) h ^= rol32(k * 0xcc9e2d51u, 15) * 0x1b873593u;
  h ^= (uint32_t)len;
  h = (h ^ h >> 16) * 0x85ebca6bu;
  h = (h ^ h >> 13) * 0xc2b2ae35u;
  return h ^ h >> 16;
}

int base64_read(const char *text, uint8_t *to, size_t max) {
  static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  uint32_t bits = 0;
  int have = 0;
  size_t n = 0;
  for (; *text && *text != '='; text++) {
    const char *at = strchr(letters, *text);
    if (!at) return -1;
    bits = bits << 6 | (uint32_t)(at - letters);
    have += 6;
    if (have >= 8) {
      have -= 8;
      if (n == max) return -1;
      to[n++] = (uint8_t)(bits >> have);
    }
  }
  return (int)n;
}
