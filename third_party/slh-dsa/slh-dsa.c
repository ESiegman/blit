/* SLH-DSA-SHA2-128s (FIPS 205): slh-dsa.h's implementation, compiled once.
 * slh-dsa.h is Frank Denis's (ISC License, its header), as minisign 2.0
 * vendors it (jedisct1/minisign 3bbc582, src/slh-dsa.h): blit checks the
 * signatures on its releases with it (src/sign.cpp). The portable SHA-256:
 * a check hashes little enough. */
#define SLHDSA_SHA256_PORTABLE
#define SLHDSA_IMPLEMENTATION
#include "slh-dsa.h"
