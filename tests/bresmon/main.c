#include "../../bresmon.h"
#include "../../btest.h"
#include <stdio.h>
#include <string.h>
#include <threads.h>

// Created in the working directory and removed after each test
#define TEST_FILE "bresmon_test.txt"

typedef struct {
	bresmon_t* mon;

	int num_reloads;
	const char* last_file;
	void* last_userdata;
} fixture_t;

static fixture_t fixture;

static void
write_file(const char* path, const char* content) {
	FILE* file = fopen(path, "wb");
	BTEST_ASSERT(file != NULL);
	fputs(content, file);
	fclose(file);
}

static void
init_per_test(void) {
	fixture = (fixture_t){ 0 };
	write_file(TEST_FILE, "v1");
	fixture.mon = bresmon_create(NULL);
}

static void
cleanup_per_test(void) {
	bresmon_destroy(fixture.mon);
	remove(TEST_FILE);
}

static btest_suite_t bresmon_ = {
	.name = "bresmon",
	.init_per_test = init_per_test,
	.cleanup_per_test = cleanup_per_test,
};

static void
on_reload(const char* file, void* userdata) {
	fixture.num_reloads += 1;
	fixture.last_file = file;
	fixture.last_userdata = userdata;
}

// Poll without blocking so a missing event fails the test instead of
// hanging it
static int
wait_for_events(int timeout_ms) {
	for (int elapsed = 0; elapsed < timeout_ms; elapsed += 10) {
		int num_events = bresmon_should_reload(fixture.mon, false);
		if (num_events > 0) { return num_events; }
		thrd_sleep(&(struct timespec){ .tv_nsec = 10 * 1000 * 1000 }, NULL);
	}

	return 0;
}

BTEST(bresmon_, reload_on_write) {
	static char userdata;
	bresmon_watch_t* watch = bresmon_watch(fixture.mon, TEST_FILE, on_reload, &userdata);
	BTEST_ASSERT(watch != NULL);

	// Nothing happened yet
	BTEST_EXPECT_EQUAL("%d", bresmon_should_reload(fixture.mon, false), 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 0);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 0);

	write_file(TEST_FILE, "v2");
	BTEST_ASSERT(wait_for_events(5000) > 0);

	// Callbacks are only invoked by bresmon_reload
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);
	BTEST_ASSERT(fixture.last_file != NULL);
	BTEST_EXPECT(strcmp(fixture.last_file, TEST_FILE) == 0);
	BTEST_EXPECT(fixture.last_userdata == &userdata);

	// A reload is only triggered once per change
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 0);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);

	bresmon_unwatch(watch);
}

BTEST(bresmon_, check) {
	bresmon_watch_t* watch = bresmon_watch(fixture.mon, TEST_FILE, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	write_file(TEST_FILE, "v2");
	int num_reloads = 0;
	for (int elapsed = 0; elapsed < 5000 && num_reloads == 0; elapsed += 10) {
		num_reloads = bresmon_check(fixture.mon, false);
		thrd_sleep(&(struct timespec){ .tv_nsec = 10 * 1000 * 1000 }, NULL);
	}
	BTEST_EXPECT_EQUAL("%d", num_reloads, 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);

	bresmon_unwatch(watch);
}

static void
on_reload2(const char* file, void* userdata) {
	(void)file;
	*(int*)userdata += 1;
}

BTEST(bresmon_, set_watch_callback) {
	bresmon_watch_t* watch = bresmon_watch(fixture.mon, TEST_FILE, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	int num_reloads2 = 0;
	bresmon_set_watch_callback(watch, on_reload2, &num_reloads2);

	write_file(TEST_FILE, "v2");
	BTEST_ASSERT(wait_for_events(5000) > 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 1);

	// Only the replacement is invoked
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 0);
	BTEST_EXPECT_EQUAL("%d", num_reloads2, 1);

	bresmon_unwatch(watch);
}

BTEST(bresmon_, unwatch) {
	bresmon_watch_t* watch = bresmon_watch(fixture.mon, TEST_FILE, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);
	bresmon_unwatch(watch);

	write_file(TEST_FILE, "v2");
	BTEST_EXPECT_EQUAL("%d", wait_for_events(200), 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 0);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 0);
}

BTEST(bresmon_, no_reload_while_writing) {
	bresmon_watch_t* watch = bresmon_watch(fixture.mon, TEST_FILE, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	FILE* file = fopen(TEST_FILE, "wb");
	BTEST_ASSERT(file != NULL);
	fputs("v2", file);
	fflush(file);

	// The writer still has the file open
	BTEST_EXPECT_EQUAL("%d", wait_for_events(500), 0);

	fputs("v2", file);
	fclose(file);
	BTEST_EXPECT(wait_for_events(5000) > 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);

	// The earlier notifications do not cause another reload
	BTEST_EXPECT_EQUAL("%d", wait_for_events(500), 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 0);

	bresmon_unwatch(watch);
}

BTEST(bresmon_, no_reload_on_delete) {
	bresmon_watch_t* watch = bresmon_watch(fixture.mon, TEST_FILE, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	remove(TEST_FILE);
	BTEST_EXPECT_EQUAL("%d", wait_for_events(500), 0);

	// Recreating the file does
	write_file(TEST_FILE, "v2");
	BTEST_EXPECT(wait_for_events(5000) > 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);

	bresmon_unwatch(watch);
}

BTEST(bresmon_, unwatch_while_writing) {
	bresmon_watch_t* watch = bresmon_watch(fixture.mon, TEST_FILE, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	FILE* file = fopen(TEST_FILE, "wb");
	BTEST_ASSERT(file != NULL);
	fputs("v2", file);
	fflush(file);
	BTEST_EXPECT_EQUAL("%d", wait_for_events(200), 0);

	bresmon_unwatch(watch);
	fclose(file);

	BTEST_EXPECT_EQUAL("%d", wait_for_events(200), 0);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 0);
}

#define BLIB_IMPLEMENTATION
#include "../../bresmon.h"

#ifdef _WIN32
#include <direct.h>
#define make_dir(path) _mkdir(path)
#define remove_dir(path) _rmdir(path)
#else
#include <sys/stat.h>
#include <unistd.h>
#define make_dir(path) mkdir(path, 0755)
#define remove_dir(path) rmdir(path)
#endif

#define TEST_DIR "bresmon_test_dir"
#define TEST_DIR_FILE TEST_DIR "/a.txt"
#define TEST_DIR_FILE2 TEST_DIR "/b.txt"
#define TEST_DIR_SUBDIR TEST_DIR "/sub"

static void
init_dir_test(void) {
	remove(TEST_DIR_FILE);
	remove(TEST_DIR_FILE2);
	remove_dir(TEST_DIR_SUBDIR);
	remove_dir(TEST_DIR);
	BTEST_ASSERT(make_dir(TEST_DIR) == 0);
}

static void
cleanup_dir_test(void) {
	remove(TEST_DIR_FILE);
	remove(TEST_DIR_FILE2);
	remove_dir(TEST_DIR_SUBDIR);
	remove_dir(TEST_DIR);
}

static int
reload_after_events(void) {
	if (wait_for_events(5000) == 0) { return 0; }
	thrd_sleep(&(struct timespec){ .tv_nsec = 50 * 1000 * 1000 }, NULL);
	bresmon_should_reload(fixture.mon, false);
	return bresmon_reload(fixture.mon);
}

BTEST(bresmon_, dir_reload_on_create_write_delete) {
	init_dir_test();
	static char userdata;
	bresmon_watch_t* watch = bresmon_watch_dir(fixture.mon, TEST_DIR, on_reload, &userdata);
	BTEST_ASSERT(watch != NULL);
	BTEST_EXPECT_EQUAL("%d", wait_for_events(200), 0);

	write_file(TEST_DIR_FILE, "v1");
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);
	BTEST_ASSERT(fixture.last_file != NULL);
	BTEST_EXPECT(strcmp(fixture.last_file, TEST_DIR) == 0);
	BTEST_EXPECT(fixture.last_userdata == &userdata);

	write_file(TEST_DIR_FILE, "v2");
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 2);

	remove(TEST_DIR_FILE);
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 3);

	BTEST_EXPECT_EQUAL("%d", wait_for_events(200), 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 0);

	bresmon_unwatch(watch);
	cleanup_dir_test();
}

BTEST(bresmon_, dir_reload_on_rename) {
	init_dir_test();
	write_file(TEST_FILE, "v1");
	bresmon_watch_t* watch = bresmon_watch_dir(fixture.mon, TEST_DIR, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	BTEST_ASSERT(rename(TEST_FILE, TEST_DIR_FILE) == 0);
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);

	BTEST_ASSERT(rename(TEST_DIR_FILE, TEST_FILE) == 0);
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 2);

	bresmon_unwatch(watch);
	cleanup_dir_test();
}

BTEST(bresmon_, dir_coalesces_changes) {
	init_dir_test();
	bresmon_watch_t* watch = bresmon_watch_dir(fixture.mon, TEST_DIR, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	write_file(TEST_DIR_FILE, "v1");
	write_file(TEST_DIR_FILE2, "v1");
	remove(TEST_DIR_FILE);
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);

	bresmon_unwatch(watch);
	cleanup_dir_test();
}

BTEST(bresmon_, dir_ignores_subdirectories) {
	init_dir_test();
	bresmon_watch_t* watch = bresmon_watch_dir(fixture.mon, TEST_DIR, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);

	BTEST_ASSERT(make_dir(TEST_DIR_SUBDIR) == 0);
	write_file(TEST_DIR_SUBDIR "/x.txt", "v1");
	remove(TEST_DIR_SUBDIR "/x.txt");
	remove_dir(TEST_DIR_SUBDIR);
	BTEST_EXPECT_EQUAL("%d", wait_for_events(500), 0);
	BTEST_EXPECT_EQUAL("%d", bresmon_reload(fixture.mon), 0);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 0);

	bresmon_unwatch(watch);
	cleanup_dir_test();
}

BTEST(bresmon_, dir_and_file_watch_share_directory) {
	init_dir_test();
	write_file(TEST_DIR_FILE, "v1");
	int num_file_reloads = 0;
	bresmon_watch_t* file_watch = bresmon_watch(fixture.mon, TEST_DIR_FILE, on_reload2, &num_file_reloads);
	BTEST_ASSERT(file_watch != NULL);
	bresmon_watch_t* dir_watch = bresmon_watch_dir(fixture.mon, TEST_DIR, on_reload, NULL);
	BTEST_ASSERT(dir_watch != NULL);

	write_file(TEST_DIR_FILE, "v2");
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 2);
	BTEST_EXPECT_EQUAL("%d", num_file_reloads, 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 1);

	remove(TEST_DIR_FILE);
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", num_file_reloads, 1);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 2);

	bresmon_unwatch(dir_watch);
	write_file(TEST_DIR_FILE2, "v1");
	BTEST_EXPECT_EQUAL("%d", wait_for_events(200), 0);

	write_file(TEST_DIR_FILE, "v3");
	BTEST_EXPECT_EQUAL("%d", reload_after_events(), 1);
	BTEST_EXPECT_EQUAL("%d", num_file_reloads, 2);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 2);

	bresmon_unwatch(file_watch);
	cleanup_dir_test();
}

BTEST(bresmon_, dir_unwatch) {
	init_dir_test();
	bresmon_watch_t* watch = bresmon_watch_dir(fixture.mon, TEST_DIR, on_reload, NULL);
	BTEST_ASSERT(watch != NULL);
	bresmon_unwatch(watch);

	write_file(TEST_DIR_FILE, "v1");
	BTEST_EXPECT_EQUAL("%d", wait_for_events(200), 0);
	BTEST_EXPECT_EQUAL("%d", fixture.num_reloads, 0);
	cleanup_dir_test();
}
