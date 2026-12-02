/*
 * The repack folder a player chose on iOS (ADR 0031): a release player carries no data, and the repack (made on a
 * computer by kp_convert repack) lies where the Files app reaches it. The system's document picker chooses the folder; it
 * is opened in place (not copied), which iOS allows only while the folder's security scope is open: the scope stays open
 * for the process's life, and a bookmark kept in the profile's folder opens it again at the next start. The reader is
 * the same as for a computer's folder (StormLib by path), so this file only finds the folder's path.
 */
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "kp_app.h"

#include <stdio.h>
#include <string.h>

/* The folder whose security scope is open (never closed: its files are read until the process ends). */
static NSURL *scope_url;

/* A picker's answer, as the main thread's delegate gives it and kp_app_ios_folder_poll takes it. */
@interface KpFolderPicker : NSObject <UIDocumentPickerDelegate>
@property(atomic) int state; /* 0 waiting, 1 chosen, -1 cancelled */
@property(atomic, copy) NSString *bookmarkFile;
@property(atomic, copy) NSString *path;
@end

/* Opens url's scope and returns its path, "" when it cannot be opened or is no folder. Opening the scope answers NO for a
 * folder that needs none (one in the app's own container) as well as for one that cannot be opened, so the folder says
 * which: a folder out of the sandbox without its scope cannot be looked at. */
static NSString *open_scope(NSURL *url)
{
	BOOL folder = NO;
	BOOL started = [url startAccessingSecurityScopedResource];
	if (![[NSFileManager defaultManager] fileExistsAtPath:url.path isDirectory:&folder] || !folder) {
		if (started) [url stopAccessingSecurityScopedResource];
		return @"";
	}
	if (scope_url != nil && ![scope_url isEqual:url]) {
		[scope_url stopAccessingSecurityScopedResource];
		scope_url = nil;
	}
	if (started) scope_url = url;
	return url.path;
}

static BOOL keep_bookmark(NSURL *url, NSString *file)
{
	NSError *error = nil;
	NSData *data = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:&error];
	if (data == nil || ![data writeToFile:file atomically:YES]) {
		SDL_Log("install: the folder is not remembered: %s", error.localizedDescription.UTF8String ?: "its bookmark cannot be written");
		return NO;
	}
	return YES;
}

@implementation KpFolderPicker

- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
	NSString *path = urls.count > 0 ? open_scope(urls[0]) : @"";
	(void)controller;
	if (path.length > 0) {
		keep_bookmark(urls[0], self.bookmarkFile);
		self.path = path;
		self.state = 1;
	} else {
		self.state = -1;
	}
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller
{
	(void)controller;
	self.state = -1;
}

@end

int kp_app_ios_folder_resume(const char *bookmark_file, char *path, size_t size)
{
	@autoreleasepool {
		BOOL stale = NO;
		NSError *error = nil;
		NSData *data = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:bookmark_file]];
		NSURL *url;
		NSString *folder;
		if (data == nil) return 0;
		url = [NSURL URLByResolvingBookmarkData:data options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:&error];
		if (url == nil) {
			SDL_Log("install: the remembered folder cannot be found any more: %s", error.localizedDescription.UTF8String ?: "?");
			return 0;
		}
		folder = open_scope(url);
		if (folder.length == 0) return 0;
		if (stale) keep_bookmark(url, [NSString stringWithUTF8String:bookmark_file]); /* the folder moved: a new bookmark */
		snprintf(path, size, "%s", folder.fileSystemRepresentation);
		return 1;
	}
}

int kp_app_ios_folder_pick(SDL_Window *window, const char *bookmark_file, char *path, size_t size)
{
	@autoreleasepool {
		__block KpFolderPicker *state = nil;
		void (^present)(void) = ^{
			UIWindow *ui = (__bridge UIWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
			UIViewController *top = ui.rootViewController;
			UIDocumentPickerViewController *picker;
			KpFolderPicker *shown = [[KpFolderPicker alloc] init];
			if (top == nil) return;
			while (top.presentedViewController != nil) top = top.presentedViewController;
			shown.bookmarkFile = [NSString stringWithUTF8String:bookmark_file];
			picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeFolder ] asCopy:NO];
			picker.allowsMultipleSelection = NO;
			picker.delegate = shown;
			[top presentViewController:picker animated:YES completion:nil];
			state = shown;
		};
		if (![NSThread isMainThread]) { /* UIKit's: the game's frames run on it */
			SDL_Log("install: the folder picker cannot be shown: this is not the main thread");
			return -1;
		}
		present();
		if (state == nil) {
			SDL_Log("install: the folder picker cannot be shown: the window has no view controller");
			return -1;
		}
		/* a whole run loop turn each time, as SDL's own message box waits: SDL_PumpEvents turns it for an instant only,
		 * too short for the picker to be drawn */
		while (state.state == 0) [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
		if (state.state < 0) return 0;
		snprintf(path, size, "%s", state.path.fileSystemRepresentation);
		return 1;
	}
}
