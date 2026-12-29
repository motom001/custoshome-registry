/* What the sync protocol of Actual needs of cryptography and checksums; nothing here is specific to a budget. */
#ifndef CRYPT_H
#define CRYPT_H
#include <stddef.h>
#include <stdint.h>

/* PBKDF2 with HMAC-SHA-512, one block (up to 64 bytes of key). */
void pbkdf2_sha512(const char *password, const char *salt, int rounds, uint8_t *key, size_t key_len);

/* AES-256-GCM with a 12-byte nonce and a 16-byte tag, no further data. */
typedef struct {
  uint8_t round_keys[240];
  uint64_t table_high[16], table_low[16];
} gcm_key;
void gcm_init(gcm_key *k, const uint8_t key[32]);
void gcm_encrypt(const gcm_key *k, const uint8_t iv[12], uint8_t *data, size_t len, uint8_t tag[16]);
/* Decrypts in place; 0 when the tag does not fit (wrong key or changed data), the data is then untouched. */
int gcm_decrypt(const gcm_key *k, const uint8_t iv[12], uint8_t *data, size_t len, const uint8_t tag[16]);

uint32_t crc32_of(const uint8_t *data, size_t len);
uint32_t murmur3(const char *text, size_t len);
/* Bytes written, or -1 when it is no base64 or does not fit. */
int base64_read(const char *text, uint8_t *to, size_t max);
#endif
