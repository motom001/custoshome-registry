/*
 * RSA encryption with PKCS #1 v1.5 padding, just enough for the sign-in of UGOS: the NAS hands out its public key,
 * the package encrypts the password with it. Public key operations only; nothing here is secret but the message.
 */
#ifndef PACKAGE_RSA_H
#define PACKAGE_RSA_H

#include <stddef.h>
#include <stdint.h>

/* Decodes base64 (standard alphabet, padding and whitespace allowed). Returns the length, or -1. */
int base64_decode(const char *in, size_t len, uint8_t *out, size_t max);

/* Encodes base64 with padding into out (needs 4 * ceil(len / 3) + 1 bytes). Returns the length. */
size_t base64_encode(const uint8_t *in, size_t len, char *out);

/*
 * Encrypts message with the public key in key (DER: SubjectPublicKeyInfo or RSAPublicKey; or PEM of either; or
 * base64 of any of these) and writes the base64 of the cipher text to out (at least 700 bytes for 4096-bit keys).
 * Returns 0, or -1 when the key cannot be read or the message is too long for it.
 */
int rsa_encrypt_base64(const char *key, size_t key_len, const char *message, char *out, size_t max);

#endif
