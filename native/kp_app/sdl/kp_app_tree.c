/*
 * The repack folder a player chose on Android (ADR 0031): a release player carries no data, and the repack (made on a
 * computer by kp_convert repack) lies on the phone's own storage or an SD card, where the system's folder picker (the
 * Storage Access Framework) lets one app read it. The picker, the read grant that outlives the process and the folder's
 * files as descriptors are SDLActivity's kpTree* methods (tools/native/android_app.sh); StormLib reads the descriptors in
 * place (kp_mpq_slice_name), as it does the APK's assets (kp_app_files.c), so nothing is copied.
 */
#include "kp_app.h"

#ifdef SDL_PLATFORM_ANDROID

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TREE_WAIT_MS 100 /* how long the wait for the picker's answer sleeps */
#define TREE_URI 1100    /* a folder URI with its NUL */
#define STRING "Ljava/lang/String;"

int kp_app_tree_use(const char *uri)
{
	char answer[32];
	kp_app_android_call("kpTreeUse", STRING, uri, answer, sizeof answer);
	return answer[0] ? atoi(answer) : -1;
}

int kp_app_tree_pick(char *out, size_t size)
{
	char answer[TREE_URI];
	SDL_Event e;
	kp_app_android_call("kpTreePick", "V", NULL, NULL, 0);
	for (;;) {
		/* the activity's result comes on the Java side's thread, before this one resumes from the picker's pause */
		if (SDL_WaitEventTimeout(&e, TREE_WAIT_MS) && (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_TERMINATING)) return -1;
		kp_app_android_call("kpTreeResult", STRING, NULL, answer, sizeof answer);
		if (!answer[0]) { /* the method is missing or threw (said by kp_app_android_call): no picker */
			SDL_Log("install: the folder picker gave no answer");
			return 0;
		}
		if (strcmp(answer, "wait") == 0) continue;
		if (strcmp(answer, "none") == 0 || strlen(answer) >= size) return 0;
		snprintf(out, size, "%s", answer);
		return 1;
	}
}

int kp_app_tree_open(const char *file, int *fd, uint64_t *size, char *err, size_t err_size)
{
	char answer[64];
	long long bytes = -1;
	int d = -1;
	kp_app_android_call("kpTreeOpen", STRING, file, answer, sizeof answer);
	if (strcmp(answer, "absent") == 0) return 0;
	if (sscanf(answer, "%d %lld", &d, &bytes) != 2 || d < 0 || bytes < 0) {
		if (d >= 0) close(d);
		snprintf(err, err_size, "the repack's %s cannot be opened from the folder you chose: its provider gave no file of "
			"a known size (choose a folder on the phone's own storage or an SD card)", file);
		return -1;
	}
	if (lseek(d, 0, SEEK_CUR) < 0) { /* a pipe or a socket: StormLib reads at offsets */
		close(d);
		snprintf(err, err_size, "the repack's %s cannot be read at an offset from the folder you chose (a cloud drive's "
			"files cannot): copy the repack to the phone's own storage or an SD card", file);
		return -1;
	}
	*fd = d;
	*size = (uint64_t)bytes;
	return 1;
}

#endif
