#include "fw_verify.h"

#include <string.h>

#include <mbedtls/md.h>
#include <mbedtls/pk.h>

namespace fwverify {

bool signatureRequired(const char* publicKeyPem) {
    return publicKeyPem != nullptr && strstr(publicKeyPem, "BEGIN PUBLIC KEY") != nullptr;
}

bool verifyDigest(const char* publicKeyPem, const uint8_t digest[32],
                  const uint8_t* signature, size_t signatureLength) {
    if (!signatureRequired(publicKeyPem) || !digest || !signature || signatureLength == 0) return false;

    mbedtls_pk_context key;
    mbedtls_pk_init(&key);
    // The length passed for PEM input includes the terminating NUL.
    int result = mbedtls_pk_parse_public_key(&key, (const unsigned char*)publicKeyPem,
                                             strlen(publicKeyPem) + 1);
    if (result == 0 && !mbedtls_pk_can_do(&key, MBEDTLS_PK_ECDSA)) result = -1;
    if (result == 0) {
        result = mbedtls_pk_verify(&key, MBEDTLS_MD_SHA256, digest, 32, signature, signatureLength);
    }
    mbedtls_pk_free(&key);
    return result == 0;
}

}  // namespace fwverify
