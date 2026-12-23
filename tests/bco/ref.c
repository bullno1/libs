#include "shared.h"
#include "../../btest.h"

static btest_suite_t ref = {
	.name = "bco/ref",
	.init_per_test = init_per_test,
};

typedef struct { int damage; int kind; } strike_t;

bco_ref_type(strike_t, roll_ref, int strength);
bco_ref_type(void, step_ref, const char* tag, int n);
bco_ref_type(void, plain_ref);

bco_static(strike_t, light, int strength) {
	bco_begin
	trace("light:%d", bco_arg(strength));
	bco_yield();
	bco_return({ .damage = bco_arg(strength), .kind = 1 });
	bco_end
	trace("light:cleanup");
}

// Same signature as `light`, the argument is only named differently
bco_static(strike_t, heavy, int power) {
	bco_begin
	trace("heavy:%d", bco_arg(power));
	bco_yield();
	bco_yield();
	bco_return({ .damage = bco_arg(power) * 10, .kind = 2 });
	bco_end
	trace("heavy:cleanup");
}

bco_static(void, step, const char* tag, int n) {
	bco_begin
	trace("%s:%d", bco_arg(tag), bco_arg(n));
	bco_yield();
	bco_end
}

bco_static(void, no_args) {
	bco_begin
	trace("no_args");
	bco_end
}

BTEST(ref, host_spawns_and_reads_the_result_through_a_ref) {
	roll_ref roll = bco_ref(roll_ref, light);

	bco_spawn(coro_a(), roll, 3);
	BTEST_EXPECT(bco_result(coro_a(), roll) == NULL);

	drive(coro_a());

	strike_t* strike = bco_result(coro_a(), roll);
	BTEST_ASSERT(strike != NULL);
	BTEST_EXPECT_EQUAL("%d", strike->damage, 3);
	BTEST_EXPECT_EQUAL("%d", strike->kind, 1);
	BCO_EXPECT_TRACE("light:3 light:cleanup");
}

BTEST(ref, the_coroutine_is_picked_at_runtime) {
	roll_ref rolls[2];
	rolls[0] = bco_ref(roll_ref, light);
	rolls[1] = bco_ref(roll_ref, heavy);

	for (int i = 0; i < 2; ++i) {
		bco_spawn(coro_a(), rolls[i], 4);
		drive(coro_a());

		strike_t* strike = bco_result(coro_a(), rolls[i]);
		BTEST_ASSERT(strike != NULL);
		BTEST_EXPECT_EQUAL("%d", strike->kind, i + 1);
	}
	BCO_EXPECT_TRACE("light:4 light:cleanup heavy:4 heavy:cleanup");
}

// Refs travel as plain arguments and the caller provides everything else
bco_static(int, fighter, roll_ref roll, step_ref then, int strength) {
	bco_vars(strike_t strike;)
	bco_begin
	bco_call_result(strike, bco_arg(roll), bco_arg(strength));
	bco_call(bco_arg(then), "took", bco_var(strike).damage);
	bco_return(bco_var(strike).kind);
	bco_end
	trace("fighter:cleanup");
}

BTEST(ref, a_coroutine_calls_through_the_refs_it_was_given) {
	bco_spawn(coro_a(), fighter, bco_ref(roll_ref, heavy), bco_ref(step_ref, step), 2);
	drive(coro_a());

	int* kind = bco_result(coro_a(), fighter);
	BTEST_ASSERT(kind != NULL);
	BTEST_EXPECT_EQUAL("%d", *kind, 2);
	BCO_EXPECT_TRACE("heavy:2 heavy:cleanup took:20 fighter:cleanup");
}

bco_static(void, chooser, int want_heavy) {
	bco_vars(roll_ref chosen; strike_t strike;)
	bco_begin
	bco_var(chosen) = bco_arg(want_heavy) ? bco_ref(roll_ref, heavy) : bco_ref(roll_ref, light);
	bco_yield();  // A ref in a coroutine variable survives a suspension
	bco_call_result(strike, bco_var(chosen), 1);
	trace("chose:%d", bco_var(strike).kind);
	bco_end
}

BTEST(ref, a_ref_can_be_kept_in_a_coroutine_variable) {
	bco_spawn(coro_a(), chooser, 1);
	drive(coro_a());
	bco_spawn(coro_a(), chooser, 0);
	drive(coro_a());

	BCO_EXPECT_TRACE("heavy:1 heavy:cleanup chose:2 light:1 light:cleanup chose:1");
}

BTEST(ref, signature_without_arguments_or_result) {
	plain_ref plain = bco_ref(plain_ref, no_args);

	bco_spawn(coro_a(), plain);
	drive(coro_a());

	BCO_EXPECT_TRACE("no_args");
	BTEST_EXPECT_EQUAL("%d", bco_status(coro_a()), BCO_TERMINATED);
}

// The name of a coroutine is a ref itself, so both go through the same path
BTEST(ref, result_is_readable_by_name_or_by_ref) {
	roll_ref roll = bco_ref(roll_ref, light);

	bco_spawn(coro_a(), roll, 5);
	drive(coro_a());
	strike_t* by_name = bco_result(coro_a(), light);
	BTEST_ASSERT(by_name != NULL);
	BTEST_EXPECT_EQUAL("%d", by_name->damage, 5);

	bco_spawn(coro_b(), light, 6);
	drive(coro_b());
	strike_t* by_ref = bco_result(coro_b(), roll);
	BTEST_ASSERT(by_ref != NULL);
	BTEST_EXPECT_EQUAL("%d", by_ref->damage, 6);
}

BTEST(ref, spawn_ex_accepts_a_ref) {
	roll_ref roll = bco_ref(roll_ref, heavy);

	bco_spawn_ex(coro_a(), &(bco_spawn_opts_t){ .stack_size = 256 }, roll, 1);
	drive(coro_a());

	strike_t* strike = bco_result(coro_a(), roll);
	BTEST_ASSERT(strike != NULL);
	BTEST_EXPECT_EQUAL("%d", strike->damage, 10);
}

BTEST(ref, copy_taken_mid_call_completes_on_its_own) {
	bco_spawn(coro_a(), fighter, bco_ref(roll_ref, light), bco_ref(step_ref, step), 7);
	bco_resume(coro_a());  // light parked at its yield
	BCO_EXPECT_TRACE("light:7");

	bco_copy(coro_b(), coro_a());

	drive(coro_b());
	BCO_EXPECT_TRACE("light:7 light:cleanup took:7 fighter:cleanup");
	int* kind = bco_result(coro_b(), fighter);
	BTEST_ASSERT(kind != NULL);
	BTEST_EXPECT_EQUAL("%d", *kind, 1);
}

bco_static(void, patient, const char* tag, int n) {
	bco_yield_points(WAIT)
	bco_begin
	bco_at(WAIT) bco_yield();
	trace("%s:%d", bco_arg(tag), bco_arg(n));
	bco_end
}

bco_static(void, patient_caller, step_ref then) {
	bco_yield_points(WAIT_SUB)
	bco_begin
	bco_at(WAIT_SUB) bco_call(bco_arg(then), "sub", 1);
	bco_end
}

// An indirect call is one suspension like a direct one, so bco_at applies
BTEST(ref, indirect_call_is_relocatable) {
	bco_spawn(coro_a(), patient_caller, bco_ref(step_ref, patient));
	bco_resume(coro_a());
	BTEST_EXPECT(bco_reloadable(coro_a(), NULL));

	BTEST_EXPECT(bco_reload_begin(coro_a()));
	BTEST_EXPECT(bco_reload_end(coro_a()));

	drive(coro_a());
	BCO_EXPECT_TRACE("sub:1");
}

// Another ref type with the same signature
bco_ref_type(strike_t, attack_ref, int force);

BTEST(ref, a_ref_converts_to_a_ref_type_of_the_same_signature) {
	roll_ref roll = bco_ref(roll_ref, heavy);
	attack_ref attack = bco_ref(attack_ref, roll);

	bco_spawn(coro_a(), attack, 2);
	drive(coro_a());

	strike_t* strike = bco_result(coro_a(), heavy);
	BTEST_ASSERT(strike != NULL);
	BTEST_EXPECT_EQUAL("%d", strike->damage, 20);
}

BTEST(ref, a_ref_made_in_place_is_spawned) {
	bco_spawn(coro_a(), bco_ref(roll_ref, light), 8);
	drive(coro_a());

	strike_t* strike = bco_result(coro_a(), light);
	BTEST_ASSERT(strike != NULL);
	BTEST_EXPECT_EQUAL("%d", strike->damage, 8);
}

typedef struct {
	const char* name;
	bco_weak_ref_type(roll_ref) roll;
} move_t;

// A weak ref is a constant, so a table of them needs no setup
static const move_t moves[] = {
	{ .name = "light", .roll = BCO_WEAK_REF_INIT(roll_ref, light) },
	{ .name = "heavy", .roll = BCO_WEAK_REF_INIT(roll_ref, heavy) },
};

static bco_weak_ref_type(plain_ref) weak_plain = BCO_WEAK_REF_INIT(plain_ref, no_args);

// Checked when compiling: a test of two sizes is a constant condition, which
// MSVC refuses (C4127)
_Static_assert(
	sizeof(bco_weak_ref_type(roll_ref)) == sizeof(void*),
	"A weak ref is as small as a pointer"
);
_Static_assert(
	sizeof(roll_ref) == sizeof(void (*)(void)),
	"A strong ref is as small as a pointer to function"
);

BTEST(ref, weak_ref_resolves_to_the_coroutine_it_was_made_from) {
	for (int i = 0; i < 2; ++i) {
		roll_ref roll = bco_weak_ref_resolve(moves[i].roll);

		bco_spawn(coro_a(), roll, 3);
		drive(coro_a());

		strike_t* strike = bco_result(coro_a(), roll);
		BTEST_ASSERT(strike != NULL);
		BTEST_EXPECT_EQUAL("%d", strike->kind, i + 1);
	}
	BCO_EXPECT_TRACE("light:3 light:cleanup heavy:3 heavy:cleanup");

	// Reading by name only passes when the resolved ref is the name's ref
	bco_spawn(coro_a(), bco_weak_ref_resolve(moves[1].roll), 1);
	drive(coro_a());
	BTEST_EXPECT(bco_result(coro_a(), heavy) != NULL);
}

BTEST(ref, weak_ref_without_arguments_or_result) {
	bco_spawn(coro_a(), bco_weak_ref_resolve(weak_plain));
	drive(coro_a());

	BCO_EXPECT_TRACE("no_args");
}

bco_static(void, resolver, const move_t* move, int strength) {
	bco_vars(roll_ref roll; strike_t strike;)
	bco_begin
	bco_var(roll) = bco_weak_ref_resolve(bco_arg(move)->roll);
	bco_yield();  // The resolved ref is what a coroutine keeps
	bco_call_result(strike, bco_var(roll), bco_arg(strength));
	trace("%s:%d", bco_arg(move)->name, bco_var(strike).damage);
	bco_end
}

BTEST(ref, a_coroutine_calls_what_a_weak_ref_resolves_to) {
	bco_spawn(coro_a(), resolver, &moves[1], 2);
	drive(coro_a());

	BCO_EXPECT_TRACE("heavy:2 heavy:cleanup heavy:20");
}

BTEST(ref, spawning_what_a_zeroed_weak_ref_resolves_to_is_caught) {
	bco_weak_ref_type(roll_ref) none = { 0 };

	bco_test_tolerate_asserts = true;
	bco_spawn(coro_a(), bco_weak_ref_resolve(none), 1);
	bco_test_tolerate_asserts = false;

	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 1);
}

BTEST(ref, spawning_a_zeroed_ref_is_caught) {
	roll_ref none = { 0 };

	bco_test_tolerate_asserts = true;
	bco_spawn(coro_a(), none, 1);
	bco_test_tolerate_asserts = false;

	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 1);
}

// Having the same signature is not enough: the ref must be to the coroutine
// that was spawned.
BTEST(ref, result_through_a_ref_to_another_coroutine_is_caught) {
	roll_ref other = bco_ref(roll_ref, heavy);

	bco_spawn(coro_a(), light, 1);
	drive(coro_a());

	bco_test_tolerate_asserts = true;
	strike_t* wrong = bco_result(coro_a(), other);
	bco_test_tolerate_asserts = false;
	(void)wrong;

	BTEST_EXPECT_EQUAL("%d", bco_test_num_failed_asserts, 1);
}
