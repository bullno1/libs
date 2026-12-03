#include "shared.h"
#include "../../btest.h"

static btest_suite_t stack = {
	.name = "bco/stack",
	.init_per_test = init_per_test,
};

#define STACK_BIG_VARS 128

static char* stack_deepest;

bco_static(void, stack_big, int rounds) {
	bco_vars(
		char payload[STACK_BIG_VARS];
		int i;
	)
	bco_begin
	stack_deepest = (char*)&bco_var(i) + sizeof(bco_var(i));
	for (bco_var(i) = 0; bco_var(i) < bco_arg(rounds); ++bco_var(i)) {
		bco_var(payload)[bco_var(i)] = (char)bco_var(i);
		bco_yield();
	}
	bco_end
}

bco_static(void, stack_caller, int rounds) {
	bco_begin
	trace("before");
	bco_yield();
	bco_call(stack_big, bco_arg(rounds));
	trace("after");
	bco_end
}

static int
failed_asserts_with_stack(size_t stack_size) {
	bco_test_num_failed_asserts = 0;
	bco_test_tolerate_asserts = true;
	bco_spawn_ex(coro_a(), &(bco_spawn_opts_t){ .stack_size = stack_size }, stack_caller, 2);
	drive(coro_a());
	bco_test_tolerate_asserts = false;
	return bco_test_num_failed_asserts;
}

BTEST(stack, no_size_means_no_check) {
	bco_test_tolerate_asserts = true;
	bco_spawn(coro_a(), stack_caller, 2);
	drive(coro_a());
	bco_test_tolerate_asserts = false;

	BTEST_EXPECT_EQUAL("%d", bco_status(coro_a()), BCO_TERMINATED);
	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 0);
}

BTEST(stack, null_options_mean_no_check) {
	bco_test_tolerate_asserts = true;
	bco_spawn_ex(coro_a(), NULL, stack_caller, 2);
	drive(coro_a());
	bco_test_tolerate_asserts = false;

	BTEST_EXPECT_EQUAL("%d", bco_status(coro_a()), BCO_TERMINATED);
	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 0);
}

BTEST(stack, a_chain_that_fits_is_not_flagged) {
	BTEST_EXPECT_EQUAL("%d", failed_asserts_with_stack(BCO_TEST_BUF_SIZE / 2), 0);
	BCO_EXPECT_TRACE("before after");
}

BTEST(stack, overflow_is_caught_where_the_subcoroutine_is_called) {
	bco_test_tolerate_asserts = true;
	bco_spawn_ex(coro_a(), &(bco_spawn_opts_t){ .stack_size = STACK_BIG_VARS }, stack_caller, 2);
	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 0);

	bco_resume(coro_a());
	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 0);

	bco_resume(coro_a());
	bco_test_tolerate_asserts = false;
	BTEST_EXPECT(bco_test_num_failed_asserts > 0);
}

BTEST(stack, the_limit_is_exact) {
	size_t needed = 1;
	while (needed < BCO_TEST_BUF_SIZE / 2 && failed_asserts_with_stack(needed) > 0) { ++needed; }

	BTEST_EXPECT_EQUAL("%zu", needed, (size_t)(stack_deepest - fixture.mem_a) - bco_mem_size(0));
	for (size_t size = needed; size < needed + 64; ++size) {
		BTEST_EXPECT_EQUAL("%d", failed_asserts_with_stack(size), 0);
	}
}

BTEST(stack, a_copy_keeps_the_limit) {
	bco_test_tolerate_asserts = true;
	bco_spawn_ex(coro_a(), &(bco_spawn_opts_t){ .stack_size = STACK_BIG_VARS }, stack_caller, 2);
	bco_resume(coro_a());
	bco_copy(coro_b(), coro_a());
	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 0);

	bco_resume(coro_b());
	bco_test_tolerate_asserts = false;
	BTEST_EXPECT(bco_test_num_failed_asserts > 0);
}

BTEST(stack, respawn_takes_the_new_size) {
	BTEST_EXPECT(failed_asserts_with_stack(STACK_BIG_VARS) > 0);

	bco_test_num_failed_asserts = 0;
	bco_test_tolerate_asserts = true;
	bco_spawn(coro_a(), stack_caller, 2);
	drive(coro_a());
	bco_test_tolerate_asserts = false;
	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 0);
}
