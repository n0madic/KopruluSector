/*
 * kp_convert package (ADR 0031): the player's repack put into a release's data-free APK or IPA, so that the game's
 * mobile app needs no build environment. The files the platform plays from (the same choice tools/product.sh makes for
 * a bundle) are appended to the archive's entries as they are, stored uncompressed (an APK's assets are read in place
 * by StormLib, ADR 0018; the groups are compressed already): assets/generated/repack/NAME in an APK, which is signed
 * again afterwards (kp_apk_sign.h); Payload/APP.app/data/generated/repack/NAME in an IPA, which a sideloading tool
 * signs. The archive is minizip's (zlib's contrib), nothing is copied through a temporary folder: the package is
 * written beside its target and renamed over it when it is whole.
 */
#ifndef KP_PACKAGE_H
#define KP_PACKAGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { KP_PACKAGE_ANDROID, KP_PACKAGE_IOS, KP_PACKAGE_IOS_SIM, KP_PACKAGE_WEB } KpPackagePlatform;

/* "android", "ios", "ios-sim" or "web": 0, or -1. */
int kp_package_platform(const char *name, KpPackagePlatform *out);

/* The repack's files a package of one platform carries (tools/product.sh's choice): the core, the missions and the music
 * always; the HD set of the platform (the web's hd2, a phone's hd2-astc or hd2-etc2: blocks; the iOS Simulator's
 * context takes no ASTC) with its interface and the portraits when the repack has it; the cinematics' sets; the
 * languages. NULL (or "auto") is the default of each. */
typedef struct {
	KpPackagePlatform platform;
	const char *blocks;     /* "astc" or "etc2": a phone's HD set; NULL: astc, on the iOS Simulator etc2 */
	const char *cinematics; /* "auto" (hd2's group if the repack has it, else sd's, else none), "none", "sd", "hd2", "both" */
	const char *locales;    /* "auto" (every language of the repack), "none", or ids separated by spaces or commas ("ruRU deDE") */
} KpPackageSelect;

/* The repack folder named by dir: dir itself when it holds koprulu-core.mpq, else dir/repack, else dir/generated/repack:
 * 0 (the folder in out), or -1. */
int kp_package_repack_folder(const char *dir, char *out, size_t size);

/* The files of the repack in folder that s chooses, sorted (strcmp): a malloc'd array of *count malloc'd names (free
 * with kp_package_free), or NULL with the reason (no core, a set or a language asked for that the repack lacks). What
 * was chosen, in a line, goes to summary (NULL: not wanted). */
char **kp_package_select(const char *folder, const KpPackageSelect *s, int *count, char *summary, size_t summary_size, char *err,
	size_t err_size);
void kp_package_free(char **names, int count);

typedef struct {
	const char *package; /* the data-free .apk, or .ipa (anything else: an IPA's layout) */
	const char *out;     /* the result: by default the package's name with -with-data before the extension */
	const char *repack;  /* the repack's folder (kp_package_repack_folder) */
	const char *key;     /* an APK's signing key file (kp_apk_key_load; made when it is not there); NULL: koprulu-android.key */
	KpPackageSelect select;
	int threads;         /* hashing workers, 0: the processors */
	void (*log)(void *ctx, const char *line);
	void *log_ctx;
} KpPackageConfig;

typedef struct {
	int files;
	uint64_t data_bytes;
	uint64_t out_bytes;
	char out[1024];      /* the file written */
	int key_created;     /* a new key was made (the caller says to keep it) */
	int signed_apk;
	char summary[512];
} KpPackageReport;

/* The package written: 0, or -1 with the reason (nothing is left of a failed run but the package and the key). */
int kp_package_write(const KpPackageConfig *c, KpPackageReport *rep, char *err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif
