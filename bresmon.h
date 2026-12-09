#ifndef BRESMON_H
#define BRESMON_H

/**
 * @file
 * @brief File watcher designed for hot reloading of resources.
 *
 * Each watched file (@ref bresmon_watch) has its own reload callback and
 * userdata.
 * Changes are detected with inotify on Linux and `ReadDirectoryChangesW` on
 * Windows.
 *
 * A change is only reported once the write is complete so that a callback
 * never sees a partially written file:
 *
 * * On Linux, that is when the writer closes the file or when another file is
 *   renamed over it (atomic write).
 * * Windows does not notify when a writer closes a file.
 *   A changed file is instead considered complete when it has not changed for
 *   `BRESMON_SETTLE_TIME_MS` and no writer has it open.
 *   The former also merges a multi-step write (e.g: a linker followed by
 *   post-link tools) into a single reload.
 *   A file renamed over the watched one goes through the same check.
 *
 * Deleting a watched file does not trigger a reload.
 *
 * Call @ref bresmon_check (or @ref bresmon_should_reload followed by
 * @ref bresmon_reload) periodically, e.g: once per frame, to invoke the
 * callbacks of the files that changed.
 *
 * In **exactly one** source file, define `BRESMON_IMPLEMENTATION` before including bresmon.h.
 *
 * Optionally, define BRESMON_REALLOC(ptr, size, ctx) to override the allocator.
 * By default, libc will be used.
 *
 * Optionally, define BRESMON_SETTLE_TIME_MS to change how long a file must
 * stay unchanged before it is reloaded on Windows.
 * By default, it is 100ms.
 */

#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#	define _DEFAULT_SOURCE 1
#endif

#include <stddef.h>
#include <stdbool.h>

#ifndef BRESMON_API
#define BRESMON_API
#endif

/** A monitor context */
typedef struct bresmon_s bresmon_t;
/** A watch context */
typedef struct bresmon_watch_s bresmon_watch_t;

/**
 * @brief The reload callback attached to a resource.
 *
 * @param file The same filename passed to the @ref bresmon_watch call.
 * @param userdata Arbitrary userdata.
 *
 * @see bresmon_watch
 */
typedef void (*bresmon_callback_t)(const char* file, void* userdata);

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Create a new monitor context.
 *
 * @param memctx Memory context.
 *   This will be passed to `BRESMON_REALLOC`.
 *
 * @return The monitor context.
 */
BRESMON_API bresmon_t*
bresmon_create(void* memctx);

/**
 * @brief Destroy the monitor context.
 *
 * @see bresmon_create
 */
BRESMON_API void
bresmon_destroy(bresmon_t* mon);

/**
 * @brief Watch a file for changes.
 *
 * @param mon The monitor context.
 * @param file The path to the file.
 * @param callback The callback to be invoked when the file changes.
 * @param userdata Passed verbatim to the callback.
 *
 * @return A watch context.
 * @see bresmon_unwatch
 */
BRESMON_API bresmon_watch_t*
bresmon_watch(
	bresmon_t* mon,
	const char* file,
	bresmon_callback_t callback,
	void* userdata
);

/**
 * @brief Watch a directory for changes.
 *
 * Only files directly in the folder is watched.
 *
 * @param mon The monitor context.
 * @param dir The path to the directory.
 * @param callback The callback to be invoked when the directory content changes.
 *   The callback is only invoked once per @ref bresmon_reload.
 * @param userdata Passed verbatim to the callback.
 *
 * @return A watch context.
 * @see bresmon_unwatch
 */
BRESMON_API bresmon_watch_t*
bresmon_watch_dir(
	bresmon_t* mon,
	const char* dir,
	bresmon_callback_t callback,
	void* userdata
);

/**
 * @brief Replace the callback of an existing watch.
 *
 * @see bresmon_watch
 */
BRESMON_API void
bresmon_set_watch_callback(bresmon_watch_t* watch, bresmon_callback_t callback, void* userdata);

/**
 * @brief Destroy a previously setup watch.
 *
 * @see bresmon_watch
 */
BRESMON_API void
bresmon_unwatch(bresmon_watch_t* watch);

/**
 * @brief Check all watched files.
 *
 * @param mon The monitor context.
 * @param wait Whether the function should block until a change happens.
 *   Typically, this should be `false` when called in the main loop of an
 *   interactive application.
 *
 * @return The number of change events received since the last call.
 *
 * @remarks
 *   The callbacks will not be invoked until @ref bresmon_reload is called.
 *
 * @see bresmon_check
 * @see bresmon_watch
 */
BRESMON_API int
bresmon_should_reload(bresmon_t* mon, bool wait);

/**
 * @brief Call the necessary reload callbacks.
 *
 * @param mon The monitor context.
 *
 * @return The number of reloaded resources.
 *
 * @see bresmon_should_reload
 * @see bresmon_watch
 */
BRESMON_API int
bresmon_reload(bresmon_t* mon);

/**
 * @brief Check all watched files for changes and invoke callback if needed.
 *
 * This is a convenient function that calls both @ref bresmon_should_reload
 * and @ref bresmon_reload.
 *
 * @param mon The monitor context.
 * @param wait Whether the function should block until a change happens.
 *
 * @return The number of reloaded resources.
 *
 * @see bresmon_watch
 */
static inline int
bresmon_check(bresmon_t* mon, bool wait) {
	if (bresmon_should_reload(mon, wait) > 0) {
		return bresmon_reload(mon);
	} else {
		return 0;
	}
}

/**
 * @brief Initialize a watch if it is not already initialized.
 *
 * This is a convenient function for hot reloadable modules.
 *
 * @see bresmon_cleanup_watch
 */
static inline void
bresmon_init_watch(
	bresmon_t* mon,
	bresmon_watch_t** watch_ptr,
	const char* file,
	bresmon_callback_t callback,
	void* userdata
) {
	if (*watch_ptr == NULL) {
		*watch_ptr = bresmon_watch(mon, file, callback, userdata);
	} else {
		bresmon_set_watch_callback(*watch_ptr, callback, userdata);
	}
}

/**
 * @brief Cleanup a watch if it is initialized.
 *
 * This is a convenient function for hot reloadable modules.
 *
 * @see bresmon_init_watch
 */
static inline void
bresmon_cleanup_watch(bresmon_watch_t** watch_ptr) {
	if (watch_ptr != NULL) {
		bresmon_unwatch(*watch_ptr);
		*watch_ptr = NULL;
	}
}

#ifdef __cplusplus
}
#endif

#endif

#if defined(BLIB_IMPLEMENTATION) && !defined(BRESMON_IMPLEMENTATION)
#define BRESMON_IMPLEMENTATION
#endif

#ifdef BRESMON_IMPLEMENTATION

#if defined(__linux__)

#include <sys/inotify.h>
#include <sys/stat.h>
#include <linux/limits.h>
#include <unistd.h>
#include <libgen.h>
#include <string.h>
#include <poll.h>

#elif defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>
#else
#error Unsupported platform
#endif

typedef struct bresmon_dirmon_link_s {
	struct bresmon_dirmon_link_s* next;
	struct bresmon_dirmon_link_s* prev;
} bresmon_dirmon_link_t;

typedef struct bresmon_watch_link_s {
	struct bresmon_watch_link_s* next;
	struct bresmon_watch_link_s* prev;
} bresmon_watch_link_t;

typedef struct bresmon_dirmon_s {
	bresmon_dirmon_link_t link;
	bresmon_t* root;
	bresmon_watch_link_t watches;

#if defined(__linux__)
	int watchd;
#elif defined(_WIN32)
	// INVALID_HANDLE_VALUE once unwatched, while waiting for the cancelled
	// read to complete through the completion port
	HANDLE dir_handle;
	bool read_pending;
	OVERLAPPED overlapped;
	_Alignas(FILE_NOTIFY_INFORMATION) char notification_buf[sizeof(FILE_NOTIFY_INFORMATION) + MAX_PATH];
#endif
	char path[];
} bresmon_dirmon_t;

struct bresmon_s {
	bresmon_dirmon_link_t dirmons;

	void* memctx;

#if defined(__linux__)
	int inotifyfd;
#elif defined(_WIN32)
	HANDLE iocp;
	// Unwatched directory monitors whose cancelled read has not completed yet
	int num_closing_dirmons;
	// Watches whose file changed but is not yet known to be completely written
	int num_dirty_watches;
#endif
};

struct bresmon_watch_s {
	bresmon_watch_link_t link;

	int current_version;
	int latest_version;

	bresmon_dirmon_t* dirmon;
	bool directory;

	char* orignal_path;

	bresmon_callback_t callback;
	void* userdata;

#if defined(__linux__)
	char filename[];
#elif defined(_WIN32)
	// Set by a change notification and cleared once the write is known to be
	// complete
	bool dirty;
	ULONGLONG last_change_time;
	char* full_path;

	DWORD filename_len;
	wchar_t filename[];
#endif
};

#ifndef BRESMON_REALLOC
#	ifdef BLIB_REALLOC
#		define BRESMON_REALLOC BLIB_REALLOC
#	else
#		define BRESMON_REALLOC(ptr, size, ctx) bresmon_libc_realloc(ptr, size, ctx)
#		define BRESMON_USE_LIBC_REALLOC
#	endif
#endif

#ifdef BRESMON_USE_LIBC_REALLOC

#include <stdlib.h>

static inline void*
bresmon_libc_realloc(void* ptr, size_t size, void* ctx) {
	(void)ctx;
	if (size > 0) {
		return realloc(ptr, size);
	} else {
		free(ptr);
		return NULL;
	}
}

#endif

static inline void*
bresmon_malloc(size_t size, void* ctx) {
	return BRESMON_REALLOC(NULL, size, ctx);
}

static inline void
bresmon_free(void* ptr, void* ctx) {
	BRESMON_REALLOC(ptr, 0, ctx);
}

static inline char*
bresmon_strdup(const char* str, void* ctx) {
	size_t size = strlen(str) + 1;
	char* dup = bresmon_malloc(size, ctx);
	memcpy(dup, str, size);
	return dup;
}

#if defined(_WIN32)

#ifndef BRESMON_SETTLE_TIME_MS
#	define BRESMON_SETTLE_TIME_MS 100
#endif

// How often pending writes are checked for completion during a blocking wait
#define BRESMON_WIN32_POLL_INTERVAL_MS 10

// Queue an asynchronous read of the directory changes.
// It completes through the completion port with the dirmon as its key.
static inline void
bresmon_dirmon_read_changes(bresmon_dirmon_t* dirmon) {
	dirmon->overlapped = (OVERLAPPED){ 0 };
	dirmon->read_pending = ReadDirectoryChangesW(
		dirmon->dir_handle,
		dirmon->notification_buf,
		sizeof(dirmon->notification_buf),
		FALSE,
		FILE_NOTIFY_CHANGE_FILE_NAME
		| FILE_NOTIFY_CHANGE_LAST_WRITE,
		NULL,
		&dirmon->overlapped,
		NULL
	);
}

static inline void
bresmon_mark_dirty(bresmon_watch_t* watch) {
	if (!watch->dirty) {
		watch->dirty = true;
		++watch->dirmon->root->num_dirty_watches;
	}
	watch->last_change_time = GetTickCount64();
}

// A change notification only signals that a file is being written to, there is
// none for when the writer is done and closes it.
// Moreover, a single write can notify several times.
// Thus, a changed file is only reported once it has been quiet for a while and
// it can be opened while denying write access to others.
// The latter fails for as long as any writer still has the file open.
static inline int
bresmon_confirm_writes(bresmon_t* mon) {
	if (mon->num_dirty_watches == 0) { return 0; }

	int num_events = 0;
	ULONGLONG now = GetTickCount64();

	for (
		bresmon_dirmon_link_t* itr = mon->dirmons.next;
		itr != &mon->dirmons;
		itr = itr->next
	) {
		bresmon_dirmon_t* dirmon = (bresmon_dirmon_t*)((char*)itr - offsetof(bresmon_dirmon_t, link));

		for (
			bresmon_watch_link_t* watch_itr = dirmon->watches.next;
			watch_itr != &dirmon->watches;
			watch_itr = watch_itr->next
		) {
			bresmon_watch_t* watch = (bresmon_watch_t*)((char*)watch_itr - offsetof(bresmon_watch_t, link));
			if (!watch->dirty) { continue; }
			if (now - watch->last_change_time < (ULONGLONG)(BRESMON_SETTLE_TIME_MS)) { continue; }

			if (watch->directory) {
				watch->dirty = false;
				--mon->num_dirty_watches;
				++watch->latest_version;
				++num_events;
				continue;
			}

			// The handle is closed right away since it also prevents a writer
			// from opening the file.
			// Read access has to be requested, otherwise, the share mode is
			// not checked.
			HANDLE file = CreateFileA(
				watch->full_path,
				GENERIC_READ,
				FILE_SHARE_READ | FILE_SHARE_DELETE,
				NULL,
				OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL,
				NULL
			);
			bool changed = true;
			if (file != INVALID_HANDLE_VALUE) {
				CloseHandle(file);
			} else {
				DWORD error = GetLastError();
				if (
					error == ERROR_SHARING_VIOLATION
					// Pending deletion
					|| error == ERROR_ACCESS_DENIED
				) {
					// Still in use, check again later
					continue;
				} else if (
					error == ERROR_FILE_NOT_FOUND
					|| error == ERROR_PATH_NOT_FOUND
				) {
					// Deleted after the change
					changed = false;
				}
				// Otherwise, there is no telling, conservatively treat the
				// file as changed.
			}

			watch->dirty = false;
			--mon->num_dirty_watches;
			if (changed) {
				++watch->latest_version;
				++num_events;
			}
		}
	}

	return num_events;
}

#endif

bresmon_t*
bresmon_create(void* memctx) {
	bresmon_t* mon = bresmon_malloc(sizeof(bresmon_t), memctx);
	*mon = (bresmon_t){
		.dirmons = {
			.next = &mon->dirmons,
			.prev = &mon->dirmons,
		},
		.memctx = memctx,
#if defined(__linux__)
		.inotifyfd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC),
#elif defined(_WIN32)
		.iocp = CreateIoCompletionPort(
			INVALID_HANDLE_VALUE,
			NULL,
			0,
			1
		),
#endif
	};

	return mon;
}

void
bresmon_destroy(bresmon_t* mon) {
	while (mon->dirmons.next != &mon->dirmons) {
		bresmon_dirmon_t* dirmon = (bresmon_dirmon_t*)((char*)mon->dirmons.next - offsetof(bresmon_dirmon_t, link));
		if (dirmon->watches.next != &dirmon->watches) {
			bresmon_watch_t* watch = (bresmon_watch_t*)((char*)dirmon->watches.next - offsetof(bresmon_watch_t, link));
			bresmon_unwatch(watch);
		}
	}

#if defined(__linux__)
	close(mon->inotifyfd);
#elif defined(_WIN32)
	// Drain the cancelled reads so their dirmons get freed
	while (mon->num_closing_dirmons > 0) {
		bresmon_should_reload(mon, true);
	}
	CloseHandle(mon->iocp);
#endif

	bresmon_free(mon, mon->memctx);
}

static bresmon_watch_t*
bresmon_watch_path(
	bresmon_t* mon,
	const char* original_path,
	bool directory,
	bresmon_callback_t callback,
	void* userdata
) {
	size_t orignal_path_len = strlen(original_path);
	bresmon_watch_t* watch = NULL;

#if defined(__linux__)
	// This will always allocate with libc
	char* real_path = realpath(original_path, NULL);
	if (real_path == NULL) { return NULL; }
	char* real_path2 = bresmon_strdup(real_path, mon->memctx);

	char* dir_name = directory ? real_path : dirname(real_path);
	size_t dir_name_len = strlen(dir_name);

	const char* filename = directory ? "" : basename(real_path2);
	size_t filename_len = strlen(filename);

	bresmon_dirmon_t* dirmon = NULL;
	for (
		bresmon_dirmon_link_t* itr = mon->dirmons.next;
		itr != &mon->dirmons;
		itr = itr->next
	) {
		bresmon_dirmon_t* dirmon_itr = (bresmon_dirmon_t*)((char*)itr - offsetof(bresmon_dirmon_t, link));
		if (strcmp(dir_name, dirmon_itr->path) == 0) {
			dirmon = dirmon_itr;
			break;
		}
	}

	if (dirmon == NULL) {
		int watchd = inotify_add_watch(
			mon->inotifyfd,
			dir_name,
			IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE | IN_MOVED_FROM
		);

		if (watchd >= 0) {
			dirmon = bresmon_malloc(sizeof(bresmon_dirmon_t) + dir_name_len + 1, mon->memctx);
			*dirmon = (bresmon_dirmon_t){
				.root = mon,
				.watchd = watchd,
				.watches = {
					.next = &dirmon->watches,
					.prev = &dirmon->watches,
				},
			};
			memcpy(dirmon->path, dir_name, dir_name_len + 1);

			dirmon->link.next = mon->dirmons.next;
			mon->dirmons.next->prev = &dirmon->link;
			dirmon->link.prev = &mon->dirmons;
			mon->dirmons.next = &dirmon->link;
		}
	}

	if (dirmon != NULL) {
		watch = bresmon_malloc(
			sizeof(bresmon_watch_t)
			+ orignal_path_len + 1
			+ filename_len + 1,
			mon->memctx
		);
		*watch = (bresmon_watch_t){ 0 };
		memcpy(watch->filename, filename, filename_len + 1);
		watch->orignal_path = watch->filename + filename_len + 1;
		memcpy(watch->orignal_path, original_path, orignal_path_len + 1);
	}

	bresmon_free(real_path2, mon->memctx);
	free(real_path);
#elif defined(_WIN32)
	size_t path_buf_size = GetFullPathNameA(original_path, 0, NULL, NULL);
	char* filename;
	char* full_path = bresmon_malloc(path_buf_size + 1, mon->memctx);
	GetFullPathNameA(original_path, (int)path_buf_size, full_path, &filename);
	if (directory) {
		size_t full_path_len = strlen(full_path);
		if (full_path[full_path_len - 1] != '\\' && full_path[full_path_len - 1] != '/') {
			full_path[full_path_len++] = '\\';
			full_path[full_path_len] = '\0';
		}
		path_buf_size = full_path_len + 1;
		filename = full_path + full_path_len;
	}
	size_t dir_name_len = filename - full_path;

	const char* dir_name = full_path;
	// Temporarily terminate the directory part in place.
	// The filename is restored once the directory monitor has been located.
	char filename_first_char = *filename;
	*filename = '\0';
	bresmon_dirmon_t* dirmon = NULL;
	for (
		bresmon_dirmon_link_t* itr = mon->dirmons.next;
		itr != &mon->dirmons;
		itr = itr->next
	) {
		bresmon_dirmon_t* dirmon_itr = (bresmon_dirmon_t*)((char*)itr - offsetof(bresmon_dirmon_t, link));
		if (_stricmp(dir_name, dirmon_itr->path) == 0) {
			dirmon = dirmon_itr;
			break;
		}
	}

	if (dirmon == NULL) {
		HANDLE dir_handle = CreateFileA(
			dir_name,
			FILE_LIST_DIRECTORY,
			FILE_SHARE_DELETE | FILE_SHARE_READ | FILE_SHARE_WRITE,
			NULL,
			OPEN_EXISTING,
			FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
			NULL
		);
		if (dir_handle != INVALID_HANDLE_VALUE) {
			dirmon = bresmon_malloc(sizeof(bresmon_dirmon_t) + dir_name_len + 1, mon->memctx);
			*dirmon = (bresmon_dirmon_t){
				.root = mon,
				.watches = {
					.next = &dirmon->watches,
					.prev = &dirmon->watches,
				},
			};
			memcpy(dirmon->path, dir_name, dir_name_len + 1);

			dirmon->link.next = mon->dirmons.next;
			mon->dirmons.next->prev = &dirmon->link;
			dirmon->link.prev = &mon->dirmons;
			mon->dirmons.next = &dirmon->link;

			dirmon->dir_handle = dir_handle;
			CreateIoCompletionPort(dirmon->dir_handle, mon->iocp, (ULONG_PTR)dirmon, 1);
			bresmon_dirmon_read_changes(dirmon);
		}
	}

	*filename = filename_first_char;

	if (dirmon != NULL) {
		size_t filename_len = path_buf_size - 1 - dir_name_len;
		size_t wfilename_buf_len = MultiByteToWideChar(CP_UTF8, 0, filename, (int)(filename_len + 1), NULL, 0);
		watch = bresmon_malloc(
			sizeof(bresmon_watch_t)
			+ orignal_path_len + 1
			+ path_buf_size
			+ wfilename_buf_len * sizeof(wchar_t),
			mon->memctx
		);
		*watch = (bresmon_watch_t){ 0 };
		MultiByteToWideChar(CP_UTF8, 0, filename, (int)(filename_len + 1), watch->filename, (int)wfilename_buf_len);
		watch->filename_len = (int)(wfilename_buf_len - 1);
		watch->orignal_path = (char*)watch->filename + wfilename_buf_len * sizeof(wchar_t);
		memcpy(watch->orignal_path, original_path, orignal_path_len + 1);
		watch->full_path = watch->orignal_path + orignal_path_len + 1;
		memcpy(watch->full_path, full_path, path_buf_size);
	}

	bresmon_free(full_path, mon->memctx);
#endif

	if (watch != NULL) {
		watch->link.next = &dirmon->watches;
		watch->link.prev = dirmon->watches.prev;
		dirmon->watches.prev->next = &watch->link;
		dirmon->watches.prev = &watch->link;

		watch->dirmon = dirmon;
		watch->directory = directory;
		bresmon_set_watch_callback(watch, callback, userdata);

		return watch;
	} else {
		return NULL;
	}
}

bresmon_watch_t*
bresmon_watch(
	bresmon_t* mon,
	const char* file,
	bresmon_callback_t callback,
	void* userdata
) {
	return bresmon_watch_path(mon, file, false, callback, userdata);
}

bresmon_watch_t*
bresmon_watch_dir(
	bresmon_t* mon,
	const char* dir,
	bresmon_callback_t callback,
	void* userdata
) {
	return bresmon_watch_path(mon, dir, true, callback, userdata);
}

void
bresmon_set_watch_callback(bresmon_watch_t* watch, bresmon_callback_t callback, void* userdata) {
	if (watch == NULL) { return; }

	watch->callback = callback;
	watch->userdata = userdata;
}

void
bresmon_unwatch(bresmon_watch_t* watch) {
	if (watch == NULL) { return; }

	bresmon_t* mon = watch->dirmon->root;
	watch->link.prev->next = watch->link.next;
	watch->link.next->prev = watch->link.prev;

#if defined(_WIN32)
	if (watch->dirty) { --mon->num_dirty_watches; }
#endif

	bresmon_dirmon_t* dirmon = watch->dirmon;
	if (dirmon->watches.next == &dirmon->watches) {
		dirmon->link.next->prev = dirmon->link.prev;
		dirmon->link.prev->next = dirmon->link.next;
		bool free_dirmon = true;

#if defined(__linux__)
		inotify_rm_watch(mon->inotifyfd, dirmon->watchd);
#elif defined(_WIN32)
		CancelIo(dirmon->dir_handle);
		CloseHandle(dirmon->dir_handle);
		dirmon->dir_handle = INVALID_HANDLE_VALUE;
		if (dirmon->read_pending) {
			// The cancelled read still completes through the port with this
			// dirmon as its key.
			// Keep it allocated until bresmon_should_reload dequeues that
			// completion and frees it.
			++mon->num_closing_dirmons;
			free_dirmon = false;
		}
#endif

		if (free_dirmon) {
			bresmon_free(dirmon, mon->memctx);
		}
	}

	bresmon_free(watch, mon->memctx);
}

int
bresmon_should_reload(bresmon_t* mon, bool wait) {
	int num_events = 0;

#if defined(__linux__)
	if (wait) {
		struct pollfd pollfd = {
			.fd = mon->inotifyfd,
			.events = POLLIN,
		};
		poll(&pollfd, 1, -1);
	}

	_Alignas(struct inotify_event) char event_buf[sizeof(struct inotify_event) + NAME_MAX + 1];

	while (true) {
		ssize_t num_bytes_read = read(mon->inotifyfd, event_buf, sizeof(event_buf));

		if (num_bytes_read <= 0) {
			break;
		}

		for (
			char* event_itr = event_buf;
			event_itr - event_buf < num_bytes_read;
		) {
			struct inotify_event* event = (struct inotify_event*)event_itr;
			event_itr += sizeof(struct inotify_event) + event->len;

			for (
				bresmon_dirmon_link_t* itr = mon->dirmons.next;
				itr != &mon->dirmons;
				itr = itr->next
			) {
				bresmon_dirmon_t* dirmon = (bresmon_dirmon_t*)((char*)itr - offsetof(bresmon_dirmon_t, link));

				if (dirmon->watchd == event->wd) {
					for (
						bresmon_watch_link_t* watch_itr = dirmon->watches.next;
						watch_itr != &dirmon->watches;
						watch_itr = watch_itr->next
					) {
						bresmon_watch_t* watch = (bresmon_watch_t*)((char*)watch_itr - offsetof(bresmon_watch_t, link));
						if (
							watch->directory
								? event->len > 0 && (event->mask & IN_ISDIR) == 0
								: (event->mask & (IN_CLOSE_WRITE | IN_MOVED_TO)) != 0
									&& strcmp(watch->filename, event->name) == 0
						) {
							++watch->latest_version;
							++num_events;
						}
					}

					break;
				}
			}
		}
	}
#elif defined(_WIN32)
	OVERLAPPED_ENTRY overlapped_entry;
	ULONG num_entries = 0;
	bool dequeued_any = false;

	while (true) {
		DWORD timeout = 0;
		if (wait) {
			if (mon->num_dirty_watches > 0) {
				// Completion of a write has to be polled
				timeout = BRESMON_WIN32_POLL_INTERVAL_MS;
			} else if (!dequeued_any) {
				// Only wait for the initial event
				timeout = INFINITE;
			}
		}

		BOOL dequeued = GetQueuedCompletionStatusEx(
			mon->iocp,
			&overlapped_entry, 1,
			&num_entries,
			timeout,
			TRUE
		);

		if (!dequeued || num_entries == 0) {
			// No event
			num_events += bresmon_confirm_writes(mon);
			if (wait && num_events == 0 && mon->num_dirty_watches > 0) {
				// Keep waiting for the pending writes
				continue;
			} else {
				break;
			}
		}

		dequeued_any = true;
		if (overlapped_entry.lpOverlapped == NULL) {
			// Not one of ours
			continue;
		}

		bresmon_dirmon_t* dirmon = (bresmon_dirmon_t *)overlapped_entry.lpCompletionKey;
		dirmon->read_pending = false;

		if (dirmon->dir_handle == INVALID_HANDLE_VALUE) {
			// The read cancelled by bresmon_unwatch has completed, the dirmon
			// is no longer referenced by the port and can go
			--mon->num_closing_dirmons;
			bresmon_free(dirmon, mon->memctx);
			continue;
		}

		if (overlapped_entry.dwNumberOfBytesTransferred == 0) {
			// The notification buffer overflowed (or the read failed) and the
			// changes were lost.
			// Since there is no telling which files changed, conservatively
			// treat every watched file in the directory as changed.
			for (
				bresmon_watch_link_t* watch_itr = dirmon->watches.next;
				watch_itr != &dirmon->watches;
				watch_itr = watch_itr->next
			) {
				bresmon_watch_t* watch = (bresmon_watch_t*)((char*)watch_itr - offsetof(bresmon_watch_t, link));
				bresmon_mark_dirty(watch);
			}
		} else {
			for (
				FILE_NOTIFY_INFORMATION* notification_itr = (FILE_NOTIFY_INFORMATION*)dirmon->notification_buf;
				notification_itr != NULL;
				notification_itr = notification_itr->NextEntryOffset != 0
					? (FILE_NOTIFY_INFORMATION*)((char*)notification_itr + notification_itr->NextEntryOffset)
					: NULL
			) {
				// The file is gone.
				// This triggers a directory watch but not a file watch.
				bool removed = notification_itr->Action == FILE_ACTION_RENAMED_OLD_NAME
					|| notification_itr->Action == FILE_ACTION_REMOVED;

				for (
					bresmon_watch_link_t* watch_itr = dirmon->watches.next;
					watch_itr != &dirmon->watches;
					watch_itr = watch_itr->next
				) {
					bresmon_watch_t* watch = (bresmon_watch_t*)((char*)watch_itr - offsetof(bresmon_watch_t, link));
					if (watch->directory) {
						bresmon_mark_dirty(watch);
					} else if (
						!removed
						&& watch->filename_len == (notification_itr->FileNameLength / sizeof(wchar_t))
						// Windows filesystems are case-insensitive, like the
						// directory comparison in bresmon_watch
						&& _wcsnicmp(watch->filename, notification_itr->FileName, watch->filename_len) == 0
					) {
						bresmon_mark_dirty(watch);
					}
				}
			}
		}

		// Queue another read.
		// If this fails (e.g: the directory was deleted), no further
		// completion is expected for this dirmon.
		bresmon_dirmon_read_changes(dirmon);
	}
#endif

	return num_events;
}

int
bresmon_reload(bresmon_t* mon) {
	int num_reloads = 0;
	for (
		bresmon_dirmon_link_t* itr = mon->dirmons.next;
		itr != &mon->dirmons;
		itr = itr->next
	) {
		bresmon_dirmon_t* dirmon = (bresmon_dirmon_t*)((char*)itr - offsetof(bresmon_dirmon_t, link));
		for (
			bresmon_watch_link_t* watch_itr = dirmon->watches.next;
			watch_itr != &dirmon->watches;
			watch_itr = watch_itr->next
		) {
			bresmon_watch_t* watch = (bresmon_watch_t*)((char*)watch_itr - offsetof(bresmon_watch_t, link));

			if (watch->current_version != watch->latest_version) {
				++num_reloads;
				watch->current_version = watch->latest_version;
				if (watch->callback != NULL) {
					watch->callback(watch->orignal_path, watch->userdata);
				}
			}
		}
	}

	return num_reloads;
}

#endif
