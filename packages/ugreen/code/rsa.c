/* RSA encryption with PKCS #1 v1.5 padding; see rsa.h. Plain bit-by-bit arithmetic: slow, but a key is used once. */
#include "rsa.h"

#include <string.h>
#include <unistd.h>

/* ---- base64 ---- */

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

int base64_decode(const char *in, size_t len, uint8_t *out, size_t max) {
  uint32_t acc = 0;
  int bits = 0;
  size_t n = 0;
  for (size_t i = 0; i < len; i++) {
    char c = in[i];
    if (c == '=' || c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
    int v = b64_value(c);
    if (v < 0) return -1;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (n >= max) return -1;
      out[n++] = (uint8_t)(acc >> bits);
    }
  }
  return (int)n;
}

size_t base64_encode(const uint8_t *in, size_t len, char *out) {
  size_t n = 0;
  for (size_t i = 0; i < len; i += 3) {
    uint32_t v = (uint32_t)in[i] << 16;
    if (i + 1 < len) v |= (uint32_t)in[i + 1] << 8;
    if (i + 2 < len) v |= in[i + 2];
    out[n++] = B64[(v >> 18) & 63];
    out[n++] = B64[(v >> 12) & 63];
    out[n++] = i + 1 < len ? B64[(v >> 6) & 63] : '=';
    out[n++] = i + 2 < len ? B64[v & 63] : '=';
  }
  out[n] = 0;
  return n;
}

/* ---- DER ---- */

typedef struct {
  const uint8_t *p;
  size_t len;
} Span;

/* Reads one element of the given tag at *s; its contents go to out, *s moves past it. */
static int der_take(Span *s, uint8_t tag, Span *out) {
  if (s->len < 2 || s->p[0] != tag) return -1;
  size_t i = 1, n = s->p[i++];
  if (n & 0x80) {
    size_t k = n & 0x7f;
    if (k == 0 || k > 4 || i + k > s->len) return -1;
    n = 0;
    while (k--) n = (n << 8) | s->p[i++];
  }
  if (i + n > s->len) return -1;
  out->p = s->p + i;
  out->len = n;
  s->p += i + n;
  s->len -= i + n;
  return 0;
}

/* n and e of an RSAPublicKey or a SubjectPublicKeyInfo. */
static int read_key(Span der, Span *n, Span *e) {
  Span seq;
  if (der_take(&der, 0x30, &seq)) return -1;
  if (seq.len && seq.p[0] == 0x30) {
    /* SubjectPublicKeyInfo: algorithm, then the RSAPublicKey in a bit string. */
    Span alg, bits;
    if (der_take(&seq, 0x30, &alg) || der_take(&seq, 0x03, &bits) || bits.len < 1 || bits.p[0] != 0) return -1;
    Span inner = {bits.p + 1, bits.len - 1};
    if (der_take(&inner, 0x30, &seq)) return -1;
  }
  if (der_take(&seq, 0x02, n) || der_take(&seq, 0x02, e)) return -1;
  while (n->len && n->p[0] == 0) n->p++, n->len--;
  while (e->len && e->p[0] == 0) e->p++, e->len--;
  return n->len && e->len ? 0 : -1;
}

/* ---- Big numbers: little-endian 32-bit limbs ---- */

#define LIMBS 130 /* 4096 bits and room for the reduction */

typedef struct {
  uint32_t d[LIMBS];
  int n; /* limbs in use */
} Big;

static void big_from_bytes(Big *b, const uint8_t *p, size_t len) {
  memset(b, 0, sizeof *b);
  for (size_t i = 0; i < len; i++) {
    size_t bit = (len - 1 - i) * 8;
    b->d[bit / 32] |= (uint32_t)p[i] << (bit % 32);
  }
  b->n = (int)((len + 3) / 4);
}

static void big_to_bytes(const Big *b, uint8_t *p, size_t len) {
  for (size_t i = 0; i < len; i++) {
    size_t bit = (len - 1 - i) * 8;
    p[i] = (uint8_t)(b->d[bit / 32] >> (bit % 32));
  }
}

/* r >= m, comparing the first `limbs` limbs. */
static int ge(const uint32_t *r, const uint32_t *m, int limbs) {
  for (int i = limbs - 1; i >= 0; i--)
    if (r[i] != m[i]) return r[i] > m[i];
  return 1;
}

static void sub(uint32_t *r, const uint32_t *m, int limbs) {
  uint64_t borrow = 0;
  for (int i = 0; i < limbs; i++) {
    uint64_t v = (uint64_t)r[i] - m[i] - borrow;
    r[i] = (uint32_t)v;
    borrow = (v >> 32) & 1;
  }
}

/* r = a * b mod m. */
static void mulmod(Big *r, const Big *a, const Big *b, const Big *m) {
  uint32_t p[2 * LIMBS] = {0};
  for (int i = 0; i < a->n; i++) {
    uint64_t carry = 0;
    for (int j = 0; j < b->n; j++) {
      uint64_t v = (uint64_t)a->d[i] * b->d[j] + p[i + j] + carry;
      p[i + j] = (uint32_t)v;
      carry = v >> 32;
    }
    p[i + b->n] = (uint32_t)carry;
  }
  /* Bit by bit from the top: x = 2x + bit, minus m when x >= m. */
  int k = m->n + 1;
  uint32_t x[LIMBS] = {0}, mm[LIMBS] = {0};
  memcpy(mm, m->d, sizeof(uint32_t) * (size_t)m->n);
  for (int bit = (a->n + b->n) * 32 - 1; bit >= 0; bit--) {
    for (int i = k - 1; i > 0; i--) x[i] = (x[i] << 1) | (x[i - 1] >> 31);
    x[0] = (x[0] << 1) | ((p[bit / 32] >> (bit % 32)) & 1);
    if (ge(x, mm, k)) sub(x, mm, k);
  }
  memset(r, 0, sizeof *r);
  memcpy(r->d, x, sizeof(uint32_t) * (size_t)m->n);
  r->n = m->n;
}

/* r = base ^ e mod m, e as big-endian bytes. */
static void powmod(Big *r, const Big *base, const uint8_t *e, size_t e_len, const Big *m) {
  Big acc;
  memset(&acc, 0, sizeof acc);
  acc.d[0] = 1;
  acc.n = m->n;
  for (size_t i = 0; i < e_len; i++)
    for (int bit = 7; bit >= 0; bit--) {
      mulmod(&acc, &acc, &acc, m);
      if ((e[i] >> bit) & 1) mulmod(&acc, &acc, base, m);
    }
  *r = acc;
}

/* ---- PKCS #1 v1.5 ---- */

int rsa_encrypt_base64(const char *key, size_t key_len, const char *message, char *out, size_t max) {
  static uint8_t der[4096], pem[4096];
  int len;
  if (key_len > 10 && !memcmp(key, "-----BEGIN", 10)) {
    /* The PEM itself. */
    if (key_len >= sizeof pem) return -1;
    memcpy(pem, key, key_len);
    len = (int)key_len;
  } else {
    /* base64 of DER or of a PEM. */
    len = base64_decode(key, key_len, der, sizeof der);
    if (len <= 0) return -1;
    memcpy(pem, der, (size_t)len);
  }
  /* PEM: the base64 between the BEGIN and END lines. */
  if (len > 10 && !memcmp(pem, "-----BEGIN", 10)) {
    /* After the closing dashes of the BEGIN line; a header value holds no line breaks, so do not look for them. */
    const char *start = NULL;
    for (int i = 10; i + 5 <= len; i++)
      if (!memcmp(pem + i, "-----", 5)) {
        start = (const char *)pem + i + 5;
        break;
      }
    const char *end = NULL;
    for (int i = len - 8; i > 0; i--)
      if (!memcmp(pem + i, "-----END", 8)) {
        end = (const char *)pem + i;
        break;
      }
    if (!start || !end || end <= start) return -1;
    len = base64_decode(start, (size_t)(end - start), der, sizeof der);
    if (len <= 0) return -1;
  }
  Span n, e;
  if (read_key((Span){der, (size_t)len}, &n, &e) || n.len > 512 || n.len < 64 || e.len > 8) return -1;

  size_t k = n.len, mlen = strlen(message);
  if (mlen + 11 > k) return -1;
  uint8_t block[512];
  block[0] = 0;
  block[1] = 2;
  size_t ps = k - mlen - 3;
  if (getentropy(block + 2, ps > 256 ? 256 : ps)) return -1;
  if (ps > 256 && getentropy(block + 2 + 256, ps - 256)) return -1;
  for (size_t i = 0; i < ps; i++)
    while (block[2 + i] == 0)
      if (getentropy(block + 2 + i, 1)) return -1;
  block[2 + ps] = 0;
  memcpy(block + 3 + ps, message, mlen);

  Big m, mod, c;
  big_from_bytes(&mod, n.p, n.len);
  big_from_bytes(&m, block, k);
  powmod(&c, &m, e.p, e.len, &mod);
  uint8_t cipher[512];
  big_to_bytes(&c, cipher, k);
  if (4 * ((k + 2) / 3) + 1 > max) return -1;
  base64_encode(cipher, k, out);
  return 0;
}
