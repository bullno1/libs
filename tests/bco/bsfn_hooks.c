// bco with its hooks mapped to bsfn.h, which is a passthrough here: the
// mapping a program uses in a build that is not reloadable.
// tests/bsfn/reload.c covers the same mapping across an actual reload.
#define BSFN_NO_RELOAD
#include "../../bsfn.h"
#define BCO_STATIC_INIT BSFN_STATIC_INIT
#define BCO_STATIC_BIND BSFN_STATIC_BIND
#include "../../bco.h"
#include "../../btest.h"

static btest_suite_t bsfn_hooks = {
	.name = "bco/bsfn_hooks",
};

bco_ref_type(int, twice_ref, int n);

bco_static(int, twice, int n) {
	bco_begin
	bco_yield();
	bco_return(bco_arg(n) * 2);
	bco_end
}

static const bco_weak_ref_type(twice_ref) weak_twice = BCO_WEAK_REF_INIT(twice_ref, twice);

BTEST(bsfn_hooks, spawn_by_name_and_by_weak_ref) {
	_Alignas(bco_align_t) char mem[512];
	bco_t* coro = (bco_t*)mem;

	bco_spawn(coro, twice, 4);
	while (bco_resume(coro) != BCO_TERMINATED) { }
	int* result = bco_result(coro, twice);
	BTEST_ASSERT(result != NULL);
	BTEST_EXPECT_EQUAL("%d", *result, 8);

	twice_ref strong = bco_weak_ref_resolve(weak_twice);
	bco_spawn(coro, strong, 5);
	while (bco_resume(coro) != BCO_TERMINATED) { }
	result = bco_result(coro, twice);
	BTEST_ASSERT(result != NULL);
	BTEST_EXPECT_EQUAL("%d", *result, 10);
}
