#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#endif
#include "kp_package.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ioapi.h"
#include "unzip.h"
#include "zip.h"
#ifdef _WIN32
#include "iowin32.h"
#endif

#include "kp_apk_sign.h"
#include "kp_fs.h"
#include "kp_work.h"

#define PATH 1024
#define COPY_CHUNK 1048576
#define ZIP_LIMIT 0xfff00000ull /* a zip32 archive's bytes less the headers' and the signature's room */
#define ENTRY_OVERHEAD 256      /* an entry's local header, central header and name, at most */
#define DEFAULT_KEY "koprulu-android.key"
#define APK_PREFIX "assets/generated/repack/"
#define LIST_ID 16

/* --- the choice --- */

static int starts(const char *s, const char *prefix)
{
	return strncmp(s, prefix, strlen(prefix)) == 0;
}

static int ends_nocase(const char *s, const char *suffix)
{
	size_t n = strlen(s), m = strlen(suffix), k;
	if (n < m) return 0;
	for (k = 0; k < m; k++) {
		char a = s[n - m + k], b = suffix[k];
		if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
		if (a != b) return 0;
	}
	return 1;
}

static int has_name(char *const *names, int count, const char *name)
{
	int k;
	for (k = 0; k < count; k++)
		if (strcmp(names[k], name) == 0) return 1;
	return 0;
}

int kp_package_platform(const char *name, KpPackagePlatform *out)
{
	if (strcmp(name, "android") == 0) *out = KP_PACKAGE_ANDROID;
	else if (strcmp(name, "ios") == 0) *out = KP_PACKAGE_IOS;
	else if (strcmp(name, "ios-sim") == 0) *out = KP_PACKAGE_IOS_SIM;
	else if (strcmp(name, "web") == 0) *out = KP_PACKAGE_WEB;
	else return -1;
	return 0;
}

int kp_package_repack_folder(const char *dir, char *out, size_t size)
{
	static const char *const UNDER[] = { "", "/repack", "/generated/repack" };
	size_t k;
	uint64_t bytes;
	char path[PATH];
	for (k = 0; k < sizeof UNDER / sizeof UNDER[0]; k++) {
		snprintf(path, sizeof path, "%s%s/koprulu-core.mpq", dir, UNDER[k]);
		if (kp_fs_size(path, &bytes) == 0) {
			snprintf(out, size, "%s%s", dir, UNDER[k]);
			return 0;
		}
	}
	return -1;
}

/* The languages asked for ("ruRU deDE", "ruRU,deDE"), as the ids of their groups' names (lower case): how many, or -1. */
static int language_ids(const char *spec, char ids[][LIST_ID], int max)
{
	int count = 0;
	const char *p = spec;
	while (*p) {
		size_t n = 0;
		while (*p == ' ' || *p == ',') p++;
		if (!*p) break;
		if (count == max) return -1;
		while (*p && *p != ' ' && *p != ',') {
			char c = *p++;
			if (n + 1 >= LIST_ID) return -1;
			ids[count][n++] = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
		}
		ids[count][n] = 0;
		count++;
	}
	return count;
}

#define LANGUAGES_MAX 32

void kp_package_free(char **names, int count)
{
	int k;
	for (k = 0; k < count; k++) free(names[k]);
	free(names);
}

char **kp_package_select(const char *folder, const KpPackageSelect *s, int *count, char *summary, size_t summary_size, char *err,
	size_t err_size)
{
	static const char *const BLOCKS[] = { "astc", "etc2" };
	char **all, **kept;
	int total = 0, k, j, n = 0, web = s->platform == KP_PACKAGE_WEB, hd_ok = 0, ui_ok = 0, portraits_ok = 0;
	const char *blocks = s->blocks && s->blocks[0] ? s->blocks : (s->platform == KP_PACKAGE_IOS_SIM ? "etc2" : "astc");
	const char *cine = s->cinematics && s->cinematics[0] ? s->cinematics : "auto";
	const char *locales = s->locales && s->locales[0] ? s->locales : "auto";
	char set[LIST_ID * 2], hd[64], ui[64], ids[LANGUAGES_MAX][LIST_ID], group[96];
	int want_sd = 0, want_hd2 = 0, id_count = 0, locale_auto = strcmp(locales, "auto") == 0, locale_none = strcmp(locales, "none") == 0;
	size_t at = 0;
	if (!(all = kp_fs_list(folder, ".mpq", &total, err, err_size))) return NULL;
	if (!has_name(all, total, "koprulu-core.mpq")) {
		snprintf(err, err_size, "no koprulu-core.mpq in %s (kp_convert repack DIR makes it; its --single repack is a computer's: "
			"a phone and the web play from the groups)", folder);
		kp_package_free(all, total);
		return NULL;
	}
	/* the HD set of the platform, and what goes with it */
	if (!web) {
		int known = 0;
		for (k = 0; k < 2; k++) known |= strcmp(blocks, BLOCKS[k]) == 0;
		if (!known) {
			snprintf(err, err_size, "the HD blocks are astc or etc2, not %s", blocks);
			kp_package_free(all, total);
			return NULL;
		}
	}
	snprintf(set, sizeof set, web ? "hd2" : "hd2-%s", blocks);
	snprintf(hd, sizeof hd, "koprulu-%s.mpq", set);
	hd_ok = has_name(all, total, hd);
	snprintf(ui, sizeof ui, "koprulu-ui-hd2.mpq"); /* hd2-astc's interface is hd2's */
	ui_ok = hd_ok && has_name(all, total, ui);
	portraits_ok = hd_ok && has_name(all, total, "koprulu-portraits.mpq");
	/* the cinematics' sets */
	if (strcmp(cine, "auto") == 0) {
		want_hd2 = has_name(all, total, "koprulu-cinematics-hd2.mpq");
		want_sd = !want_hd2 && has_name(all, total, "koprulu-cinematics.mpq");
	} else if (strcmp(cine, "none") == 0) {
		/* none */
	} else if (strcmp(cine, "sd") == 0 || strcmp(cine, "hd2") == 0 || strcmp(cine, "both") == 0) {
		want_sd = strcmp(cine, "hd2") != 0;
		want_hd2 = strcmp(cine, "sd") != 0;
		if (want_sd && !has_name(all, total, "koprulu-cinematics.mpq")) {
			snprintf(err, err_size, "no koprulu-cinematics.mpq in %s (kp_convert repack DIR)", folder);
			kp_package_free(all, total);
			return NULL;
		}
		if (want_hd2 && !has_name(all, total, "koprulu-cinematics-hd2.mpq")) {
			snprintf(err, err_size, "no koprulu-cinematics-hd2.mpq in %s (kp_convert repack DIR from StarCraft: Remastered)", folder);
			kp_package_free(all, total);
			return NULL;
		}
	} else {
		snprintf(err, err_size, "the cinematics are auto, none, sd, hd2 or both, not %s", cine);
		kp_package_free(all, total);
		return NULL;
	}
	/* the languages */
	if (!locale_auto && !locale_none) {
		if ((id_count = language_ids(locales, ids, LANGUAGES_MAX)) < 0) {
			snprintf(err, err_size, "the languages are auto, none, or ids such as ruRU,deDE: %s", locales);
			kp_package_free(all, total);
			return NULL;
		}
		for (k = 0; k < id_count; k++) {
			snprintf(group, sizeof group, "koprulu-locale-%s.mpq", ids[k]);
			if (!has_name(all, total, group)) {
				snprintf(err, err_size, "no %s in %s (kp_convert repack DIR from StarCraft: Remastered, --locales)", group, folder);
				kp_package_free(all, total);
				return NULL;
			}
		}
	}
	kept = (char **)calloc((size_t)total + 1, sizeof *kept);
	if (!kept) {
		snprintf(err, err_size, "out of memory");
		kp_package_free(all, total);
		return NULL;
	}
	for (k = 0; k < total; k++) {
		const char *name = all[k];
		int keep = 0;
		if (!starts(name, "koprulu")) keep = 0;
		else if (starts(name, "koprulu-locale-")) {
			if (locale_auto) keep = 1;
			for (j = 0; j < id_count && !locale_auto; j++) {
				snprintf(group, sizeof group, "koprulu-locale-%s.mpq", ids[j]);
				keep |= strcmp(name, group) == 0;
			}
		} else if (starts(name, "koprulu-cinematics")) {
			keep = (want_sd && strcmp(name, "koprulu-cinematics.mpq") == 0) || (want_hd2 && strcmp(name, "koprulu-cinematics-hd2.mpq") == 0);
		} else if (starts(name, "koprulu-ui-")) {
			keep = ui_ok && strcmp(name, ui) == 0;
		} else if (strcmp(name, "koprulu-portraits.mpq") == 0) {
			keep = portraits_ok;
		} else if (starts(name, "koprulu-hd")) {
			keep = hd_ok && strcmp(name, hd) == 0;
		} else {
			keep = 1; /* the core, the missions, the music */
		}
		if (keep && !(kept[n] = strdup(name))) {
			snprintf(err, err_size, "out of memory");
			kp_package_free(kept, n);
			kp_package_free(all, total);
			return NULL;
		}
		n += keep;
	}
	if (summary && summary_size) {
		at += (size_t)snprintf(summary, summary_size, "HD %s%s%s; cinematics %s; languages",
			hd_ok ? set : "none", ui_ok ? ", interface" : "", portraits_ok ? ", portraits" : "",
			want_hd2 && want_sd ? "sd and hd2" : want_hd2 ? "hd2" : want_sd ? "sd" : "none");
		for (k = 0, j = 0; k < n; k++) {
			if (starts(kept[k], "koprulu-locale-") && at + 12 < summary_size) {
				size_t len = strlen(kept[k]) - strlen("koprulu-locale-") - 4;
				at += (size_t)snprintf(summary + at, summary_size - at, " %.*s", (int)len, kept[k] + strlen("koprulu-locale-"));
				j++;
			}
		}
		if (!j && at + 6 < summary_size) snprintf(summary + at, summary_size - at, " none");
	}
	kp_package_free(all, total);
	*count = n;
	return kept;
}

/* --- the archive --- */

typedef struct {
	char app[256];    /* an IPA's "Payload/NAME.app" */
	int v1_signature; /* an APK has a META-INF/NAME.SF entry */
} Scan;

static void fill_file_functions(zlib_filefunc64_def *ff)
{
#ifdef _WIN32
	fill_win32_filefunc64A(ff); /* Win32's own file functions: a file over 2 GiB */
#else
	fill_fopen64_filefunc(ff);
#endif
}

/* An archive's entries read: where an IPA's app is and whether an APK carries a v1 signature. */
static int scan_archive(const char *path, Scan *out, char *err, size_t err_size)
{
	zlib_filefunc64_def ff;
	unzFile u;
	int rc;
	memset(out, 0, sizeof *out);
	fill_file_functions(&ff);
	if (!(u = unzOpen2_64(path, &ff))) {
		snprintf(err, err_size, "%s is no zip archive (an APK or an IPA is one)", path);
		return -1;
	}
	for (rc = unzGoToFirstFile(u); rc == UNZ_OK; rc = unzGoToNextFile(u)) {
		char name[1024];
		unz_file_info64 info;
		const char *slash;
		/* a name that does not fit is cut without its NUL: one byte of the buffer is kept for it */
		if (unzGetCurrentFileInfo64(u, &info, name, sizeof name - 1, NULL, 0, NULL, 0) != UNZ_OK) {
			unzClose(u);
			snprintf(err, err_size, "%s: an entry's name cannot be read", path);
			return -1;
		}
		name[sizeof name - 1] = 0;
		if (starts(name, "META-INF/") && ends_nocase(name, ".sf")) out->v1_signature = 1;
		if (starts(name, "Payload/") && (slash = strchr(name + 8, '/')) != NULL && strcmp(slash + 1, "Info.plist") == 0 &&
			slash - name >= 12 && strncmp(slash - 4, ".app", 4) == 0 && (size_t)(slash - name) < sizeof out->app) {
			memcpy(out->app, name, (size_t)(slash - name));
			out->app[slash - name] = 0;
		}
	}
	unzClose(u);
	if (rc != UNZ_END_OF_LIST_OF_FILE) {
		snprintf(err, err_size, "%s: the archive's entries cannot be listed", path);
		return -1;
	}
	return 0;
}

static int copy_file(const char *from, const char *to, char *err, size_t err_size)
{
	FILE *in = fopen(from, "rb"), *out;
	char *buf = (char *)malloc(COPY_CHUNK);
	int ok = in && buf;
	if (!ok) {
		snprintf(err, err_size, "cannot read %s", from);
	} else if (!(out = fopen(to, "wb"))) {
		snprintf(err, err_size, "cannot write %s", to);
		ok = 0;
	} else {
		size_t n;
		while (ok && (n = fread(buf, 1, COPY_CHUNK, in)) > 0) ok = fwrite(buf, 1, n, out) == n;
		ok = fclose(out) == 0 && ok;
		if (!ok) snprintf(err, err_size, "cannot copy %s to %s", from, to);
	}
	free(buf);
	if (in) fclose(in);
	return ok ? 0 : -1;
}

static void say_entry(const KpPackageConfig *c, const char *entry)
{
	char line[PATH + 8];
	if (!c->log) return;
	snprintf(line, sizeof line, "  %s", entry);
	c->log(c->log_ctx, line);
}

/* The files of the repack appended to the archive as stored entries named prefix + name: 0, or -1 with the reason. */
static int append_files(const KpPackageConfig *c, const char *archive, const char *folder, const char *prefix, char *const *names,
	int count, char *err, size_t err_size)
{
	zlib_filefunc64_def ff;
	zip_fileinfo info;
	zipFile z;
	char *buf = (char *)malloc(COPY_CHUNK);
	int k, ok = buf != NULL;
	memset(&info, 0, sizeof info);
	info.tmz_date.tm_year = 2026; /* a fixed time: the same package from the same files */
	info.tmz_date.tm_mday = 1;
	fill_file_functions(&ff);
	z = ok ? zipOpen2_64(archive, APPEND_STATUS_ADDINZIP, NULL, &ff) : NULL;
	if (!z) {
		free(buf);
		snprintf(err, err_size, "cannot add to %s", archive);
		return -1;
	}
	for (k = 0; k < count && ok; k++) {
		char path[PATH], entry[PATH];
		FILE *f;
		size_t n;
		snprintf(path, sizeof path, "%s/%s", folder, names[k]);
		snprintf(entry, sizeof entry, "%s%s", prefix, names[k]);
		if (zipAlreadyThere(z, entry) != 0) {
			snprintf(err, err_size, "%s already holds %s (start from the release's data-free package)", archive, entry);
			ok = 0;
			break;
		}
		if (!(f = fopen(path, "rb"))) {
			snprintf(err, err_size, "cannot read %s", path);
			ok = 0;
			break;
		}
		if (zipOpenNewFileInZip4_64(z, entry, &info, NULL, 0, NULL, 0, NULL, 0, 0, 0, -MAX_WBITS, DEF_MEM_LEVEL, Z_DEFAULT_STRATEGY,
			NULL, 0, 0, 0, 0) != ZIP_OK) {
			snprintf(err, err_size, "cannot add %s to %s", entry, archive);
			ok = 0;
		}
		while (ok && (n = fread(buf, 1, COPY_CHUNK, f)) > 0) {
			if (zipWriteInFileInZip(z, buf, (unsigned)n) != ZIP_OK) {
				snprintf(err, err_size, "cannot write %s into %s", entry, archive);
				ok = 0;
			}
		}
		if (ok && ferror(f)) {
			snprintf(err, err_size, "cannot read %s", path);
			ok = 0;
		}
		fclose(f);
		if (ok && zipCloseFileInZip(z) != ZIP_OK) {
			snprintf(err, err_size, "cannot close %s in %s", entry, archive);
			ok = 0;
		}
		if (ok) say_entry(c, entry);
	}
	if (zipClose(z, NULL) != ZIP_OK && ok) {
		snprintf(err, err_size, "cannot close %s", archive);
		ok = 0;
	}
	free(buf);
	return ok ? 0 : -1;
}

/* The name of the result by default: the package's with -with-data before its extension. */
static void default_out(const char *package, char *out, size_t size)
{
	size_t n = strlen(package), dot = n;
	while (dot > 0 && package[dot - 1] != '.' && package[dot - 1] != '/' && package[dot - 1] != '\\') dot--;
	if (dot > 0 && package[dot - 1] == '.') dot--;
	else dot = n;
	snprintf(out, size, "%.*s-with-data%s", (int)dot, package, package + dot);
}

int kp_package_write(const KpPackageConfig *c, KpPackageReport *rep, char *err, size_t err_size)
{
	char folder[PATH], part[PATH + 8], prefix[PATH], path[PATH], **names;
	int count = 0, k, apk = ends_nocase(c->package, ".apk"), threads = c->threads > 0 ? c->threads : kp_work_processors(), created = 0;
	uint64_t package_size, total, size;
	Scan scan;
	KpApkKey key;
	KpPackageConfig use = *c;
	memset(rep, 0, sizeof *rep);
	if (c->select.platform == KP_PACKAGE_WEB || apk != (c->select.platform == KP_PACKAGE_ANDROID)) {
		snprintf(err, err_size, apk ? "an APK is Android's package" : "an IPA is iOS's package (the web plays from kp_convert serve)");
		return -1;
	}
	if (!c->out) {
		default_out(c->package, rep->out, sizeof rep->out);
		use.out = rep->out;
	} else {
		snprintf(rep->out, sizeof rep->out, "%s", c->out);
	}
	if (kp_package_repack_folder(c->repack, folder, sizeof folder) != 0) {
		snprintf(err, err_size, "no koprulu-core.mpq in %s (--repack names the repack's folder: kp_convert repack DIR writes generated/repack)",
			c->repack);
		return -1;
	}
	if (!(names = kp_package_select(folder, &c->select, &count, rep->summary, sizeof rep->summary, err, err_size))) return -1;
	if (kp_fs_size(c->package, &package_size) != 0) {
		snprintf(err, err_size, "no package %s", c->package);
		kp_package_free(names, count);
		return -1;
	}
	if (scan_archive(c->package, &scan, err, err_size) != 0) {
		kp_package_free(names, count);
		return -1;
	}
	if (apk && scan.v1_signature) {
		snprintf(err, err_size, "%s carries a v1 (JAR) signature, which the new files would break and Android 7 and up check beside v2: "
			"build the APK for minSdk 24 or newer, which has v2 alone", c->package);
		kp_package_free(names, count);
		return -1;
	}
	if (!apk && !scan.app[0]) {
		snprintf(err, err_size, "%s holds no Payload/NAME.app/Info.plist: it is no IPA", c->package);
		kp_package_free(names, count);
		return -1;
	}
	snprintf(prefix, sizeof prefix, apk ? APK_PREFIX : "%s/data/generated/repack/", scan.app);
	for (k = 0, total = package_size; k < count; k++) {
		snprintf(path, sizeof path, "%s/%s", folder, names[k]);
		if (kp_fs_size(path, &size) != 0) {
			snprintf(err, err_size, "cannot read %s", path);
			kp_package_free(names, count);
			return -1;
		}
		rep->data_bytes += size;
		total += size + ENTRY_OVERHEAD + strlen(prefix) + strlen(names[k]);
	}
	if (total > ZIP_LIMIT) {
		snprintf(err, err_size, "the package would be %.2f GB: an APK or an IPA cannot pass 4 GB (zip's limit): leave out the cinematics "
			"(--cinematics none, or sd for the smaller set), or the languages (--locales none)", (double)total / 1e9);
		kp_package_free(names, count);
		return -1;
	}
	if (apk) {
		if (kp_apk_key_load(c->key ? c->key : DEFAULT_KEY, &key, &created, err, err_size) != 0) {
			kp_package_free(names, count);
			return -1;
		}
		rep->key_created = created;
	}
	snprintf(part, sizeof part, "%s.part", use.out);
	if (copy_file(c->package, part, err, err_size) != 0 || (apk && kp_apk_unsign(part, err, err_size) < 0)
		|| append_files(c, part, folder, prefix, names, count, err, err_size) != 0
		|| (apk && (kp_apk_sign(part, &key, threads, err, err_size) != 0 || kp_apk_verify(part, NULL, threads, err, err_size) != 0))
		|| kp_fs_replace(part, use.out, err, err_size) != 0) {
		remove(part);
		kp_package_free(names, count);
		return -1;
	}
	rep->files = count;
	rep->signed_apk = apk;
	if (kp_fs_size(use.out, &size) == 0) rep->out_bytes = size;
	kp_package_free(names, count);
	return 0;
}
