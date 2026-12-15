#include "shared.h"
#include "../../btest.h"

#define GROUP_NUM_CORO 4
#define GROUP_MAX_MEMBERS 8

static struct {
	_Alignas(bco_align_t) char mem[GROUP_NUM_CORO][BCO_TEST_BUF_SIZE];
} group_fixture;

static bco_t*
coro_at(int index) {
	return (bco_t*)group_fixture.mem[index];
}

static void
group_init_per_test(void) {
	init_per_test();
	memset(group_fixture.mem, 0, sizeof(group_fixture.mem));
}

static btest_suite_t group = {
	.name = "bco/group",
	.init_per_test = group_init_per_test,
};

static int
collect(bco_group_t* group, bco_t** members) {
	int count = 0;
	for (
		bco_t* member = bco_group_next(group, NULL);
		member != NULL && count < GROUP_MAX_MEMBERS;
		member = bco_group_next(group, member)
	) {
		members[count++] = member;
	}
	return count;
}

#define EXPECT_MEMBERS(GROUP, ...) \
	do { \
		bco_t* expected[] = { __VA_ARGS__ }; \
		bco_t* actual[GROUP_MAX_MEMBERS]; \
		int num_expected = (int)(sizeof(expected) / sizeof(expected[0])); \
		int num_actual = collect((GROUP), actual); \
		BTEST_EXPECT_EQUAL("%d", num_expected, num_actual); \
		for (int i = 0; i < num_expected && i < num_actual; ++i) { \
			BTEST_EXPECT_EX(expected[i] == actual[i], "member %d is %p, expected %p", i, (void*)actual[i], (void*)expected[i]); \
		} \
	} while (0)

#define EXPECT_EMPTY(GROUP) \
	do { \
		bco_t* actual[GROUP_MAX_MEMBERS]; \
		BTEST_EXPECT_EQUAL("%d", 0, collect((GROUP), actual)); \
		BTEST_EXPECT((GROUP)->first == NULL); \
	} while (0)

static bco_spawn_opts_t
grouped(bco_group_t* group) {
	return (bco_spawn_opts_t){ .group = group };
}

bco_static(void, stepper, int id, int n) {
	bco_vars(int i;)
	bco_yield_points(STEP)
	bco_begin
	for (bco_var(i) = 0; bco_var(i) < bco_arg(n); ++bco_var(i)) {
		trace("%d:step%d", bco_arg(id), bco_var(i));
		bco_at(STEP) bco_yield();
	}
	bco_end
	trace("%d:cleanup", bco_arg(id));
}

bco_static(void, returner, int id) {
	bco_yield_points(BEFORE_RETURN)
	bco_begin
	trace("%d:enter", bco_arg(id));
	bco_at(BEFORE_RETURN) bco_yield();
	bco_return();
	trace("%d:unreachable", bco_arg(id));
	bco_end
	trace("%d:cleanup", bco_arg(id));
}

static int plain_yield_line;

bco_static(void, plain, int id) {
	bco_begin
	trace("%d:enter", bco_arg(id));
	plain_yield_line = __LINE__; bco_yield();
	trace("%d:after", bco_arg(id));
	bco_end
	trace("%d:cleanup", bco_arg(id));
}

BTEST(group, members_join_on_spawn_and_leave_on_completion) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);
	EXPECT_EMPTY(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 1);
	bco_spawn_ex(coro_at(1), &opts, stepper, 1, 1);
	bco_spawn_ex(coro_at(2), &opts, stepper, 2, 1);
	EXPECT_MEMBERS(&g, coro_at(2), coro_at(1), coro_at(0));

	drive(coro_at(1));
	EXPECT_MEMBERS(&g, coro_at(2), coro_at(0));

	drive(coro_at(2));
	EXPECT_MEMBERS(&g, coro_at(0));

	drive(coro_at(0));
	EXPECT_EMPTY(&g);
	BCO_EXPECT_TRACE("1:step0 1:cleanup 2:step0 2:cleanup 0:step0 0:cleanup");
}

BTEST(group, a_terminated_member_can_be_spawned_again) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 1);
	bco_spawn_ex(coro_at(1), &opts, stepper, 1, 1);
	drive(coro_at(0));
	EXPECT_MEMBERS(&g, coro_at(1));

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 1);
	EXPECT_MEMBERS(&g, coro_at(0), coro_at(1));
}

BTEST(group, untracked_coroutines_are_not_members) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 1);
	bco_spawn(coro_at(1), stepper, 1, 1);
	bco_spawn_ex(coro_at(2), &(bco_spawn_opts_t){ .stack_size = 256 }, stepper, 2, 1);
	EXPECT_MEMBERS(&g, coro_at(0));

	drive(coro_at(1));
	drive(coro_at(2));
	EXPECT_MEMBERS(&g, coro_at(0));
}

BTEST(group, return_leaves_the_group) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 2);
	bco_spawn_ex(coro_at(1), &opts, returner, 1);
	bco_resume(coro_at(1));
	EXPECT_MEMBERS(&g, coro_at(1), coro_at(0));

	BTEST_EXPECT_EQUAL("%d", BCO_TERMINATED, bco_resume(coro_at(1)));
	EXPECT_MEMBERS(&g, coro_at(0));
	BCO_EXPECT_TRACE("1:enter 1:cleanup");
}

BTEST(group, terminate_leaves_the_group) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 2);
	bco_spawn_ex(coro_at(1), &opts, stepper, 1, 2);
	bco_spawn_ex(coro_at(2), &opts, stepper, 2, 2);

	bco_resume(coro_at(1));
	bco_terminate(coro_at(1));
	EXPECT_MEMBERS(&g, coro_at(2), coro_at(0));

	bco_terminate(coro_at(2));
	EXPECT_MEMBERS(&g, coro_at(0));

	bco_terminate(coro_at(0));
	EXPECT_EMPTY(&g);

	bco_terminate(coro_at(0));
	EXPECT_EMPTY(&g);
	BCO_EXPECT_TRACE("1:step0 1:cleanup");
}

BTEST(group, a_copy_joins_the_group_of_its_source) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 2);
	bco_spawn_ex(coro_at(1), &opts, stepper, 1, 2);
	bco_resume(coro_at(0));

	bco_copy(coro_at(2), coro_at(0));
	EXPECT_MEMBERS(&g, coro_at(2), coro_at(1), coro_at(0));

	bco_terminate(coro_at(0));
	EXPECT_MEMBERS(&g, coro_at(2), coro_at(1));

	drive(coro_at(2));
	EXPECT_MEMBERS(&g, coro_at(1));
	BCO_EXPECT_TRACE("0:step0 0:cleanup 0:step1 0:cleanup");

	bco_spawn(coro_at(0), stepper, 0, 1);
	bco_copy(coro_at(3), coro_at(0));
	EXPECT_MEMBERS(&g, coro_at(1));
}

BTEST(group, spawning_over_a_live_member_asserts) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 1);
	bco_test_tolerate_asserts = true;
	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 1);
	BTEST_EXPECT_EQUAL("%d", 1, bco_test_num_failed_asserts);
}

typedef void (*build_fn_t)(bco_t* coro, void* args);

static build_fn_t loser_build;

bco_decl_static(void, loser, int id, bco_t* victim);
bco_impl(loser) { loser_build(bco__coro, bco__args); }

bco_static(void, loser_v1, int id, bco_t* victim) {
	bco_yield_points(LOSE)
	bco_begin
	trace("%d:v1", bco_arg(id));
	bco_at(LOSE) bco_yield();
	bco_end
	trace("%d:v1-cleanup", bco_arg(id));
	if (bco_arg(victim) != NULL) { bco_terminate(bco_arg(victim)); }
}

bco_static(void, loser_v2, int id, bco_t* victim) {
	bco_yield_points(GONE)
	bco_begin
	bco_at(GONE) bco_yield();
	bco_end
	trace("%d:v2-cleanup", bco_arg(id));
	if (bco_arg(victim) != NULL) { bco_terminate(bco_arg(victim)); }
}

static void run_loser_v1(bco_t* coro, void* args) { loser_v1(coro, args); }
static void run_loser_v2(bco_t* coro, void* args) { loser_v2(coro, args); }

BTEST(group, begin_is_all_or_none) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 2);
	bco_spawn_ex(coro_at(1), &opts, plain, 1);
	bco_spawn_ex(coro_at(2), &opts, stepper, 2, 2);
	bco_resume(coro_at(0));
	bco_resume(coro_at(2));
	BTEST_EXPECT(bco_group_reloadable(&g, NULL));

	bco_resume(coro_at(1));
	bco_loc_t at = { 0 };
	BTEST_EXPECT(!bco_group_reloadable(&g, &at));
	BTEST_EXPECT(at.file != NULL && strcmp(at.file, __FILE__) == 0);
	BTEST_EXPECT_EQUAL("%d", plain_yield_line, at.line);

	BTEST_EXPECT(!bco_group_reload_begin(&g));

	drive(coro_at(0));
	drive(coro_at(1));
	drive(coro_at(2));
	EXPECT_EMPTY(&g);
	BCO_EXPECT_TRACE("0:step0 2:step0 1:enter 0:step1 0:cleanup 1:after 1:cleanup 2:step1 2:cleanup");
}

BTEST(group, end_terminates_a_member_whose_point_is_gone) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	loser_build = run_loser_v1;
	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 2);
	bco_spawn_ex(coro_at(1), &opts, loser, 1, NULL);
	bco_spawn_ex(coro_at(2), &opts, stepper, 2, 2);
	bco_spawn_ex(coro_at(3), &opts, stepper, 3, 2);
	bco_resume(coro_at(0));
	bco_resume(coro_at(1));
	bco_resume(coro_at(2));

	BTEST_EXPECT(bco_group_reload_begin(&g));
	loser_build = run_loser_v2;
	BTEST_EXPECT(!bco_group_reload_end(&g));

	EXPECT_MEMBERS(&g, coro_at(3), coro_at(2), coro_at(0));
	BTEST_EXPECT_EQUAL("%d", BCO_TERMINATED, bco_status(coro_at(1)));

	drive(coro_at(0));
	drive(coro_at(2));
	drive(coro_at(3));
	EXPECT_EMPTY(&g);
	BCO_EXPECT_TRACE(
		"0:step0 1:v1 2:step0 1:v2-cleanup 0:step1 0:cleanup 2:step1 2:cleanup 3:step0 3:step1 3:cleanup"
	);
}

BTEST(group, end_continues_past_a_member_terminated_by_a_cleanup) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	loser_build = run_loser_v1;
	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 2);
	bco_spawn_ex(coro_at(1), &opts, stepper, 1, 2);
	bco_spawn_ex(coro_at(2), &opts, loser, 2, coro_at(1));
	bco_resume(coro_at(0));
	bco_resume(coro_at(2));

	BTEST_EXPECT(bco_group_reload_begin(&g));
	loser_build = run_loser_v2;
	BTEST_EXPECT(!bco_group_reload_end(&g));

	EXPECT_MEMBERS(&g, coro_at(0));
	BTEST_EXPECT_EQUAL("%d", BCO_TERMINATED, bco_status(coro_at(1)));

	drive(coro_at(0));
	EXPECT_EMPTY(&g);
	BCO_EXPECT_TRACE("0:step0 2:v1 2:v2-cleanup 0:step1 0:cleanup");
}

BTEST(group, end_moves_the_members_to_a_moved_group) {
	bco_group_t old_group_storage = { 0 };
	bco_group_t* old_group = &old_group_storage;
	bco_spawn_opts_t opts = grouped(old_group);

	loser_build = run_loser_v1;
	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 2);
	bco_spawn_ex(coro_at(1), &opts, stepper, 1, 2);
	bco_spawn_ex(coro_at(2), &opts, loser, 2, NULL);
	bco_resume(coro_at(0));
	bco_resume(coro_at(1));
	bco_resume(coro_at(2));

	BTEST_EXPECT(bco_group_reload_begin(old_group));
	bco_group_t new_group;
	memcpy(&new_group, old_group, sizeof(new_group));
	memset(old_group, 0x5A, sizeof(*old_group));
	loser_build = run_loser_v2;
	BTEST_EXPECT(!bco_group_reload_end(&new_group));
	EXPECT_MEMBERS(&new_group, coro_at(1), coro_at(0));

	bco_terminate(coro_at(1));
	EXPECT_MEMBERS(&new_group, coro_at(0));

	drive(coro_at(0));
	EXPECT_EMPTY(&new_group);
	BCO_EXPECT_TRACE("0:step0 1:step0 2:v1 2:v2-cleanup 1:cleanup 0:step1 0:cleanup");
}

BTEST(group, a_not_started_member_survives_a_reload) {
	bco_group_t g = { 0 };
	bco_spawn_opts_t opts = grouped(&g);

	bco_spawn_ex(coro_at(0), &opts, stepper, 0, 1);
	BTEST_EXPECT(bco_group_reload_begin(&g));
	BTEST_EXPECT(bco_group_reload_end(&g));
	EXPECT_MEMBERS(&g, coro_at(0));

	drive(coro_at(0));
	EXPECT_EMPTY(&g);
	BCO_EXPECT_TRACE("0:step0 0:cleanup");
}
