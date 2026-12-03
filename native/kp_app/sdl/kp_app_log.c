/*
 * The log file of the profile's folder: what SDL_Log says (stderr, or logcat on Android) is kept in koprulu.log beside the
 * profile too, so that a player whose game goes back to its main menu, or does not start, has something to send with a
 * report (issue #8: no mission started on a Linux install and nothing said why). The run before it is koprulu.log.old; a
 * run's own file stops growing at LOG_RUN_LIMIT. No file for the web (its console is the log), a script's run or the
 * checks (--headless): their lines go to stderr as before.
 */
#include "kp_app.h"

#ifndef __EMSCRIPTEN__

#include <stdio.h>
#include <string.h>

#define LOG_NAME "koprulu.log"
#define LOG_OLD LOG_NAME ".old"
#define LOG_KEEP_LIMIT (1u << 20)    /* a file this long is the old one when the next run opens */
#define LOG_RUN_LIMIT (4u << 20)     /* a run's lines stop here */
#define LOG_PATH 1100

static struct {
	SDL_Mutex *lock; /* made once and kept: a thread may log while the program ends */
	SDL_IOStream *io;
	SDL_LogOutputFunction previous; /* SDL's own output, which still gets every line */
	void *previous_ud;
	char path[LOG_PATH];
	Uint64 written;
} Log;

static const char *priority_name(SDL_LogPriority priority)
{
	switch (priority) {
	case SDL_LOG_PRIORITY_WARN: return "warning: ";
	case SDL_LOG_PRIORITY_ERROR: return "error: ";
	case SDL_LOG_PRIORITY_CRITICAL: return "critical: ";
	default: return "";
	}
}

/* One line with the local time before it; the lock held. */
static void write_line(SDL_LogPriority priority, const char *message)
{
	char line[1024];
	SDL_Time now;
	SDL_DateTime dt;
	size_t n;
	if (!Log.io) return;
	if (Log.written >= LOG_RUN_LIMIT) {
		if (Log.written == LOG_RUN_LIMIT) {
			static const char FULL[] = "the log is full: this run's later lines are not kept here\n";
			Log.written++;
			SDL_WriteIO(Log.io, FULL, sizeof FULL - 1);
			SDL_FlushIO(Log.io);
		}
		return;
	}
	if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &dt, true)) {
		n = (size_t)snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d ", dt.year, dt.month, dt.day, dt.hour, dt.minute,
			dt.second);
	} else {
		n = 0;
	}
	n += (size_t)snprintf(line + n, sizeof line - n, "%s%s\n", priority_name(priority), message);
	if (n >= sizeof line) { /* cut: the line's end is a newline all the same */
		n = sizeof line - 1;
		line[n - 1] = '\n';
	}
	if (SDL_WriteIO(Log.io, line, n) == n) Log.written += n;
	SDL_FlushIO(Log.io); /* a crash leaves the lines said so far */
}

static void SDLCALL log_output(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
	(void)userdata;
	if (Log.previous) Log.previous(Log.previous_ud, category, priority, message);
	SDL_LockMutex(Log.lock);
	write_line(priority, message);
	SDL_UnlockMutex(Log.lock);
}

int kp_app_log_open(const char *dir)
{
	char old[LOG_PATH];
	SDL_PathInfo info;
	size_t n = strlen(dir);
	if (Log.io) return 0;
	if (!Log.lock && !(Log.lock = SDL_CreateMutex())) return -1;
	if (snprintf(Log.path, sizeof Log.path, "%s%s%s", dir, n && dir[n - 1] != '/' && dir[n - 1] != '\\' ? "/" : "", LOG_NAME)
			>= (int)sizeof Log.path
		|| snprintf(old, sizeof old, "%s.old", Log.path) >= (int)sizeof old) {
		Log.path[0] = 0;
		return -1;
	}
	if (SDL_GetPathInfo(Log.path, &info) && info.size >= LOG_KEEP_LIMIT) SDL_RenamePath(Log.path, old);
	if (!(Log.io = SDL_IOFromFile(Log.path, "ab"))) {
		SDL_Log("the log file %s: %s", Log.path, SDL_GetError());
		Log.path[0] = 0;
		return -1;
	}
	Log.written = 0;
	SDL_GetLogOutputFunction(&Log.previous, &Log.previous_ud);
	SDL_SetLogOutputFunction(log_output, NULL);
	SDL_Log("---- %s %s (%s), the log of %s", KP_APP_TITLE, KP_APP_VERSION, SDL_GetPlatform(), Log.path);
	return 0;
}

const char *kp_app_log_path(void) { return Log.io ? Log.path : NULL; }

void kp_app_log_close(void)
{
	if (!Log.io) return;
	SDL_SetLogOutputFunction(Log.previous, Log.previous_ud);
	SDL_LockMutex(Log.lock);
	SDL_CloseIO(Log.io);
	Log.io = NULL;
	SDL_UnlockMutex(Log.lock);
}

#else

int kp_app_log_open(const char *dir)
{
	(void)dir;
	return -1;
}

const char *kp_app_log_path(void) { return NULL; }

void kp_app_log_close(void) {}

#endif
