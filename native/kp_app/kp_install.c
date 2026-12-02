/* Where a desktop build looks for the player's install (kp_install.h; ADR 0029). */
#include "kp_install.h"

#include <stdio.h>
#include <string.h>

#define SLOTS 2 /* the most folders of one platform */

static int nonempty(const char *s) { return s != NULL && s[0] != 0; }

/* Slot k of the platform's list into out: 1, or 0 when the platform has none there or the folder does not fit. */
static int slot_folder(const KpInstallEnv *env, int k, char *out, size_t size)
{
	int n = -1;
	switch (env->os) {
	case KP_INSTALL_OS_MACOS:
		/* Battle.net puts StarCraft: Remastered in /Applications; a player without the rights keeps it in their own */
		if (k == 0) n = snprintf(out, size, "/Applications/StarCraft");
		else if (k == 1 && nonempty(env->home)) n = snprintf(out, size, "%s/Applications/StarCraft", env->home);
		break;
	case KP_INSTALL_OS_WINDOWS:
		if (k == 0) {
			n = snprintf(out, size, "%s\\StarCraft", nonempty(env->program_files_x86) ? env->program_files_x86
				: "C:\\Program Files (x86)");
		} else if (k == 1) {
			n = snprintf(out, size, "%s\\StarCraft", nonempty(env->program_files) ? env->program_files : "C:\\Program Files");
		}
		break;
	case KP_INSTALL_OS_LINUX:
		/* no native install exists: the one a Wine prefix holds is the common copy */
		if (k == 0 && nonempty(env->home)) {
			n = snprintf(out, size, "%s/.wine/drive_c/Program Files (x86)/StarCraft", env->home);
		}
		break;
	}
	return n > 0 && (size_t)n < size;
}

int kp_install_standard(const KpInstallEnv *env, int index, char *out, size_t size)
{
	int seen = 0, k;
	for (k = 0; k < SLOTS; k++) {
		if (slot_folder(env, k, out, size) && seen++ == index) return 1;
	}
	return 0;
}

int kp_install_parse(const char *text, size_t size, char *out, size_t out_size)
{
	size_t begin = 0, end = 0;
	/* the first line: up to a line end (or a NUL) */
	while (end < size && text[end] != '\n' && text[end] != '\r' && text[end] != 0) end++;
	while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) begin++;
	while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t')) end--;
	if (end == begin || end - begin >= out_size) return 0;
	memcpy(out, text + begin, end - begin);
	out[end - begin] = 0;
	return 1;
}

KpInstallHow kp_install_find(const KpInstallEnv *env, const char *remembered, KpInstallProbe probe, void *ctx, char *out,
	size_t size)
{
	int k;
	if (nonempty(remembered) && strlen(remembered) < size && probe(ctx, remembered)) {
		memcpy(out, remembered, strlen(remembered) + 1);
		return KP_INSTALL_REMEMBERED;
	}
	for (k = 0; kp_install_standard(env, k, out, size); k++) {
		if (probe(ctx, out)) return KP_INSTALL_STANDARD;
	}
	if (size) out[0] = 0;
	return KP_INSTALL_NOT_FOUND;
}
