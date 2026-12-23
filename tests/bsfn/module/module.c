// Built twice, with -DBSFN_MODULE_VARIANT=1 and =2, to simulate two versions
// of the same hot-reloadable module.
// The implementation is deliberately compiled into the module as well as the
// host: the duplicated code operates on the shared registry.
#define BSFN_IMPLEMENTATION
#include "../../../bsfn.h"

// bco with its entry points kept stable by bsfn
#define BCO_STATIC_INIT BSFN_STATIC_INIT
#define BCO_STATIC_BIND BSFN_STATIC_BIND
#define BCO_IMPLEMENTATION
#include "module.h"

#ifndef BSFN_MODULE_VARIANT
#define BSFN_MODULE_VARIANT 0
#endif

static int
version(void) {
	return BSFN_MODULE_VARIANT;
}

// A stable pointer in an object at file scope
static struct {
	const char* name;
	int (*fn)(void);
} static_entry = {
	.name = "version",
	.fn = BSFN_STATIC_INIT(version),
};
BSFN_STATIC_BIND(static_entry.fn, version);

int (*module_entry(bsfn_ctx_t* ctx))(void) {
	bsfn_bind(ctx);
	return BSFN(version);
}

int (*module_static_entry(void))(void) {
	return static_entry.fn;
}

bco_static(int, probe, int base) {
	bco_yield_points(WAIT)
	bco_begin
	bco_at(WAIT) bco_yield();
	bco_return(bco_arg(base) + BSFN_MODULE_VARIANT);
	bco_end
}

// A weak ref only lives as long as this build of the module
static const module_command_t command = {
	.name = "probe",
	.probe = BCO_WEAK_REF_INIT(probe_ref, probe),
};

const module_command_t*
module_command(void) {
	return &command;
}

// The strong ref of the coroutine's own name, converted
probe_ref
module_probe(void) {
	return bco_ref(probe_ref, probe);
}
