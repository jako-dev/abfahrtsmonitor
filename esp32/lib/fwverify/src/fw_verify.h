#pragma once
// Signature check for firmware updates (ECDSA P-256 over SHA-256).
// Depends on mbedTLS only, so it can be compiled and tried on a host too.

#include <stddef.h>
#include <stdint.h>

namespace fwverify {

// Signatures are mandatory as soon as a public key is compiled in.
bool signatureRequired(const char* publicKeyPem);

// Verifies a DER-encoded ECDSA signature (as written by
// `openssl dgst -sha256 -sign`) over a SHA-256 digest.
// False for a missing key, a key that is not an EC key, or a bad signature.
bool verifyDigest(const char* publicKeyPem, const uint8_t digest[32],
                  const uint8_t* signature, size_t signatureLength);

}  // namespace fwverify
