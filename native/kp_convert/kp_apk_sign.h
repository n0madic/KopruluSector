/*
 * An APK's signature (ADR 0031): kp_convert package puts the repack into a release's data-free APK, which breaks the
 * signature the build gave it, so the result is signed again here with APK Signature Scheme v2 (Android 7.0 and up:
 * the player's minSdk), one signer with an ECDSA P-256 key and SHA-256 (algorithm 0x0201). The signing block lies
 * between the archive's entries and its central directory; the archive itself is minizip's (kp_package.c), this file
 * only finds the central directory, takes an old block out before entries are appended and puts the new one in.
 * The key is the player's own (a file kp_convert makes at its first package): an APK signed with another key does
 * not update this one, and Android refuses the install over it.
 */
#ifndef KP_APK_SIGN_H
#define KP_APK_SIGN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KP_APK_SECRET_SIZE 32
#define KP_APK_PUBLIC_SIZE 64 /* X then Y, big endian */

typedef struct {
	uint8_t secret[KP_APK_SECRET_SIZE];
	uint8_t pub[KP_APK_PUBLIC_SIZE];
} KpApkKey;

/* The key from its secret bytes (the public one worked out): 0, or -1 when they are no P-256 private key. */
int kp_apk_key_from_secret(KpApkKey *key, const uint8_t secret[KP_APK_SECRET_SIZE]);
/* The key kept in the file path, or a new random one written there first (the file readable by its owner alone):
 * 0 (*created 1 when it was made), or -1 with the reason. */
int kp_apk_key_load(const char *path, KpApkKey *key, int *created, char *err, size_t err_size);

/* The deterministic ECDSA signature of a SHA-256 digest by key (r then s, 32 bytes each, big endian; the same key and digest
 * give the same signature on every little endian host; micro-ecc's nonce, which is not RFC 6979's): 0, or -1. */
int kp_apk_ecdsa_sign(const KpApkKey *key, const uint8_t digest[32], uint8_t sig[64]);

/* The APK's signing block taken out (the central directory moves up to where it started): 1 taken out, 0 there was none,
 * -1 with the reason (a ZIP64 archive, an end record that cannot be found, a damaged block). */
int kp_apk_unsign(const char *path, char *err, size_t err_size);
/* The APK signed: the digests of its entries, central directory and end record (1 MiB chunks, threads of them hashed
 * at a time) signed with key and the block put in front of the central directory. The APK must carry no block (-1
 * with the reason otherwise). 0, or -1 with the reason. */
int kp_apk_sign(const char *path, const KpApkKey *key, int threads, char *err, size_t err_size);
/* The APK's v2 block checked as Android checks it, the first signer's: its signature over its signed data, and the
 * digests there against the archive's. The signer's public key goes to pub (NULL: not wanted). 0, or -1 with the reason. */
int kp_apk_verify(const char *path, uint8_t pub[KP_APK_PUBLIC_SIZE], int threads, char *err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif
