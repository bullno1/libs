// An actual dlopen/dlclose reload: the same module source is built into two
// shared libraries (v1 and v2, see module/module.c) and the stable pointer
// obtained from v1 must reach the v2 code after a reload.
#include "../../bsfn.h"
#include "../../btest.h"
#include "module/module.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

static btest_suite_t bsfn_dl = {
	.name = "bsfn_reload",
};

typedef int (*version_fn_t)(void);
typedef version_fn_t (*entry_fn_t)(bsfn_ctx_t*);

// The modules sit next to the test executable
static bool
module_path(char* buf, size_t size, int variant) {
	char exe[512];
	ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
	if (len < 0) { return false; }
	exe[len] = '\0';
	char* slash = strrchr(exe, '/');
	if (slash == NULL) { return false; }
	*slash = '\0';
	int written = snprintf(buf, size, "%s/bsfn_module%d.so", exe, variant);
	return written > 0 && (size_t)written < size;
}

static entry_fn_t
load_module(void** lib, int variant) {
	char path[512];
	if (!module_path(path, sizeof(path), variant)) { return NULL; }
	*lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (*lib == NULL) {
		fprintf(stderr, "dlopen(%s): %s\n", path, dlerror());
		return NULL;
	}
	// Function pointers must be laundered through an integer to please ISO C
	return (entry_fn_t)(uintptr_t)dlsym(*lib, "module_entry");
}

BTEST(bsfn_dl, stable_across_dlopen) {
	bsfn_ctx_t* ctx = bsfn_ctx_create(NULL);
	BTEST_ASSERT(ctx != NULL);

	void* lib = NULL;
	entry_fn_t entry = load_module(&lib, 1);
	BTEST_ASSERT(entry != NULL);
	version_fn_t stable = entry(ctx);
	BTEST_ASSERT_EQUAL("%d", stable(), 1);
	BTEST_ASSERT_EQUAL("%d", dlclose(lib), 0);

	entry = load_module(&lib, 2);
	BTEST_ASSERT(entry != NULL);
	version_fn_t stable2 = entry(ctx);

	// Same stable pointer, new behavior
	BTEST_ASSERT(stable2 == stable);
	BTEST_ASSERT_EQUAL("%d", stable(), 2);

	// A permanently unloaded module can detach its stubs so a stale call
	// traps instead of jumping into unmapped memory (not exercised here as
	// it would abort the test).
	BTEST_ASSERT_EQUAL("%d", dlclose(lib), 0);

	bsfn_ctx_destroy(ctx);
}

typedef version_fn_t (*static_entry_fn_t)(void);
typedef const module_command_t* (*command_fn_t)(void);
typedef probe_ref (*probe_fn_t)(void);

static void*
module_symbol(void* lib, const char* name) {
	return dlsym(lib, name);
}

BTEST(bsfn_dl, static_bind_across_dlopen) {
	bsfn_ctx_t* ctx = bsfn_ctx_create(NULL);
	BTEST_ASSERT(ctx != NULL);

	void* lib = NULL;
	entry_fn_t entry = load_module(&lib, 1);
	BTEST_ASSERT(entry != NULL);
	version_fn_t stable = entry(ctx);
	static_entry_fn_t static_entry = (static_entry_fn_t)(uintptr_t)module_symbol(lib, "module_static_entry");
	BTEST_ASSERT(static_entry != NULL);

	// The slot at file scope was bound to the same stub as BSFN gives
	version_fn_t bound = static_entry();
	BTEST_ASSERT(bound == stable);
	BTEST_ASSERT_EQUAL("%d", bound(), 1);
	BTEST_ASSERT_EQUAL("%d", dlclose(lib), 0);

	entry = load_module(&lib, 2);
	BTEST_ASSERT(entry != NULL);
	entry(ctx);
	static_entry = (static_entry_fn_t)(uintptr_t)module_symbol(lib, "module_static_entry");
	BTEST_ASSERT(static_entry != NULL);

	BTEST_ASSERT(static_entry() == bound);
	BTEST_ASSERT_EQUAL("%d", bound(), 2);
	BTEST_ASSERT_EQUAL("%d", dlclose(lib), 0);

	bsfn_ctx_destroy(ctx);
}

// bco with BCO_STATIC_INIT and BCO_STATIC_BIND mapped to bsfn, see
// module/module.c.
// The coroutine is spawned from a strong ref and stays parked while the module
// is swapped for its second build.
BTEST(bsfn_dl, coroutine_ref_across_dlopen) {
	bsfn_ctx_t* ctx = bsfn_ctx_create(NULL);
	BTEST_ASSERT(ctx != NULL);

	_Alignas(bco_align_t) char mem_a[512];
	_Alignas(bco_align_t) char mem_b[512];
	bco_t* parked = (bco_t*)mem_a;
	bco_t* fresh = (bco_t*)mem_b;

	void* lib = NULL;
	entry_fn_t entry = load_module(&lib, 1);
	BTEST_ASSERT(entry != NULL);
	entry(ctx);
	command_fn_t command = (command_fn_t)(uintptr_t)module_symbol(lib, "module_command");
	probe_fn_t probe = (probe_fn_t)(uintptr_t)module_symbol(lib, "module_probe");
	BTEST_ASSERT(command != NULL && probe != NULL);

	// Resolved while the build it comes from is loaded, then kept
	probe_ref strong = bco_weak_ref_resolve(command()->probe);

	bco_spawn(fresh, strong, 10);
	while (bco_resume(fresh) != BCO_TERMINATED) { }
	int* result = bco_result(fresh, strong);
	BTEST_ASSERT(result != NULL);
	BTEST_ASSERT_EQUAL("%d", *result, 11);
	// The coroutine's own name is the same ref
	BTEST_ASSERT(bco_result(fresh, probe()) == result);

	bco_spawn(parked, strong, 20);
	BTEST_ASSERT_EQUAL("%d", bco_resume(parked), BCO_SUSPENDED);
	BTEST_ASSERT(bco_reloadable(parked, NULL));
	BTEST_ASSERT(bco_reload_begin(parked));
	BTEST_ASSERT_EQUAL("%d", dlclose(lib), 0);

	entry = load_module(&lib, 2);
	BTEST_ASSERT(entry != NULL);
	entry(ctx);
	command = (command_fn_t)(uintptr_t)module_symbol(lib, "module_command");
	probe = (probe_fn_t)(uintptr_t)module_symbol(lib, "module_probe");
	BTEST_ASSERT(command != NULL && probe != NULL);
	BTEST_ASSERT(bco_reload_end(parked));

	// The parked coroutine finishes in the new build
	while (bco_resume(parked) != BCO_TERMINATED) { }
	result = bco_result(parked, strong);
	BTEST_ASSERT(result != NULL);
	BTEST_ASSERT_EQUAL("%d", *result, 22);

	// The ref from before the reload spawns the new build
	bco_spawn(fresh, strong, 30);
	while (bco_resume(fresh) != BCO_TERMINATED) { }
	result = bco_result(fresh, strong);
	BTEST_ASSERT(result != NULL);
	BTEST_ASSERT_EQUAL("%d", *result, 32);

	// And is the ref that the new build resolves to
	probe_ref again = bco_weak_ref_resolve(command()->probe);
	BTEST_ASSERT(bco_result(fresh, again) == result);
	BTEST_ASSERT(bco_result(fresh, probe()) == result);

	BTEST_ASSERT_EQUAL("%d", dlclose(lib), 0);
	bsfn_ctx_destroy(ctx);
}
