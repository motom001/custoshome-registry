/*
 * MD5 (RFC 1321), only for HTTP digest authentication (RFC 7616), which TR-064 of the FRITZ!Box requires. Not for
 * anything that needs a secure hash.
 */
#ifndef PACKAGE_MD5_H
#define PACKAGE_MD5_H

#include <stddef.h>

/* Writes the MD5 of data as 32 lower-case hex digits and a zero into hex. */
void md5_hex(const void *data, size_t len, char hex[33]);

#endif
