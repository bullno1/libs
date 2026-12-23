#include "../bco.h"
#include <stdio.h>
#include <stdlib.h>

// Note: Ignore the `//! [label]` markers, they are for for Doxygen
// They are pushed out of the way so you don't need to pay attention to them

//!                                                                             [bco_decl]
// Fordward declare a coroutine
bco_decl(void, subcoro, int i);
//!                                                                             [bco_decl]

//!                                                                             [bco]
// Define a coroutine inline
bco(void, test, int foo, int bar) {
//!                                                                             [bco_vars]
	// Optional local variables
	bco_vars(
		int i;
		void* scratch_buffer;
	)
//!                                                                             [bco_vars]
	// Mark the beginning of a coroutine block
	bco_begin

	bco_var(scratch_buffer) = malloc(1024);

	for (bco_var(i) = bco_arg(foo); bco_var(i) < bco_arg(bar); ++bco_var(i)) {
		// Calling another coroutine function
		bco_call(subcoro, bco_var(i));
		bco_yield(); // Return control to the caller
	}
//!                                                                             [bco_end]
	// Mark the end of a coroutine block
	bco_end

	// Code after bco_end will be executed even on `bco_terminate` as long
	// as the coroutine has started
	free(bco_var(scratch_buffer));
//!                                                                             [bco_end]
}
//!                                                                             [bco]

//!                                                                             [bco_impl]
// Implement a previously declared coroutine functgion
bco_impl(subcoro) {
	bco_begin
	bco_end
}
//!                                                                             [bco_impl]

//!                                                                             [bco_yield_points]
// A coroutine that can survive a hot reload of its code
bco(void, reloadable, int frames) {
	bco_vars(int i;)
	// Declare the stable names before bco_begin
	bco_yield_points(WAIT_FRAME, WAIT_SUB)
	bco_begin
	for (bco_var(i) = 0; bco_var(i) < bco_arg(frames); ++bco_var(i)) {
		// Suspend at a name instead of a line number: prefix the yield with bco_at
		bco_at(WAIT_FRAME) bco_yield();
	}
	// The same for waiting on a subcoroutine
	bco_at(WAIT_SUB) bco_call(subcoro, 0);
	bco_end
}
//!                                                                             [bco_yield_points]

//!                                                                             [bco_recv]
typedef struct { int damage; } hit_t;

// A coroutine that waits for values handed to it from the outside
bco(void, listener, int hp) {
	// A received value lands in a coroutine variable so it survives later suspensions
	bco_vars(hit_t hit;)
	bco_yield_points(WAIT_HIT)
	bco_begin
	while (bco_arg(hp) > 0) {
		// Suspend until a hit_t is handed over with bco_send
		bco_at(WAIT_HIT) bco_recv(hit_t, hit);
		bco_arg(hp) -= bco_var(hit).damage;
	}
	bco_end
}
//!                                                                             [bco_recv]

//!                                                                             [bco_self]
typedef struct { int code; } key_press_t;

// A host list of coroutines waiting for the next key press
static bco_t* key_waiters[8];
static int num_key_waiters;

bco(void, wait_for_key, int unused) {
	bco_vars(key_press_t key;)
	bco_begin
	// Register for one event right before waiting for it.
	// bco_self is the handle the host holds, even from within a subcoroutine.
	key_waiters[num_key_waiters++] = bco_self;
	bco_recv(key_press_t, key);
	printf("key %d\n", bco_var(key).code);
	bco_end
}
//!                                                                             [bco_self]

//!                                                                             [bco_return]
// A coroutine that returns a value declares its type like a C function
bco(hit_t, roll_hit, int strength) {
	bco_begin
	bco_yield();
	// Stored for the caller before the cleanup section runs.
	// A variable, an expression or a braced list all work.
	bco_return({ .damage = bco_arg(strength) * 2 });
	bco_end
}
//!                                                                             [bco_return]

//!                                                                             [bco_call_result]
bco(void, attack, int strength) {
	// The value lands in a coroutine variable, so the next call can use it
	bco_vars(hit_t hit;)
	bco_begin
	bco_call_result(hit, roll_hit, bco_arg(strength));
	bco_call(subcoro, bco_var(hit).damage);
	bco_end
}
//!                                                                             [bco_call_result]

//!                                                                             [bco_ref]
// Declare a ref type like a coroutine
bco_ref_type(hit_t, roll_fn, int strength);

// Another coroutine with that signature, the argument name does not have to match
bco(hit_t, roll_crit, int power) {
	bco_begin
	bco_return({ .damage = bco_arg(power) * 10 });
	bco_end
}

// A ref is an ordinary value: here the caller decides how the hit is rolled
bco(void, attack_with, roll_fn roll, int strength) {
	bco_vars(hit_t hit;)
	bco_begin
	// A ref is given the same way as a coroutine's name.
	// Nothing is bound to the ref, every argument is given here.
	bco_call_result(hit, bco_arg(roll), bco_arg(strength));
	bco_call(subcoro, bco_var(hit).damage);
	bco_end
}
//!                                                                             [bco_ref]

//!                                                                             [bco_weak_ref]
// A table at file scope can only hold weak refs
typedef struct {
	const char* name;
	bco_weak_ref_type(roll_fn) roll;
} move_t;

static const move_t moves[] = {
	{ .name = "hit", .roll = BCO_WEAK_REF_INIT(roll_fn, roll_hit) },
	{ .name = "crit", .roll = BCO_WEAK_REF_INIT(roll_fn, roll_crit) },
};

static void
use_move(bco_t* coro, const move_t* move, int strength) {
	// A weak ref cannot be spawned: resolve it when it is needed.
	// The strong ref is the one to keep if the coroutine is needed again later.
	roll_fn roll = bco_weak_ref_resolve(move->roll);
	bco_spawn(coro, roll, strength);
}
//!                                                                             [bco_weak_ref]

int main(int argc, const char* argv[]) {
//!                                                                             [bco_spawn]
//!                                                                             [bco_align_t]
	// The library does not manage memory
	// The user needs to hand it a properly aligned buffer
	_Alignas(bco_align_t) char bco_buf[1024];
	bco_t* coro = (void*)bco_buf;
//!                                                                             [bco_align_t]
	bco_spawn(coro, test, 2, 3);
//!                                                                             [bco_spawn]

	// The coroutine can be run until completion
	while (bco_status(coro) != BCO_TERMINATED) { bco_resume(coro); }

	// Or terminated early
	bco_terminate(coro);

//!                                                                             [bco_reloadable]
	bco_spawn(coro, reloadable, 3);
	bco_resume(coro);
	// Before swapping code: every coroutine must be parked at a named point
	bco_loc_t blocker;
	if (bco_reloadable(coro, &blocker)) {
		bco_reload_begin(coro);
		// ... unload the old code, load the new one, fix up function pointers ...
		bco_reload_end(coro);
	} else {
		// Points at the bco_yield, bco_join or bco_call that needs a bco_at prefix
		fprintf(stderr, "%s:%d: plain yield blocks reload\n", blocker.file, blocker.line);
	}
	bco_terminate(coro);
//!                                                                             [bco_reloadable]

//!                                                                             [bco_send]
	bco_spawn(coro, listener, 10);
	// Run it up to its bco_recv: a coroutine that has not started is not waiting
	bco_resume(coro);
	// Accepted only while the coroutine is parked at a matching bco_recv
	if (bco_send(coro, hit_t, { .damage = 4 })) {
		bco_resume(coro);  // Picks the value up and runs to the next bco_recv
	}
	// An existing variable works too
	hit_t hit = { .damage = 6 };
	bco_send(coro, hit_t, hit);
	bco_resume(coro);
	bco_terminate(coro);
//!                                                                             [bco_send]

//!                                                                             [bco_self_host]
	bco_spawn(coro, wait_for_key, 0);
	bco_resume(coro);  // Registers itself and parks at the receive
	// A key press: broadcast to everyone waiting for one, then clear the list.
	// An entry whose coroutine has since been terminated just refuses the send.
	for (int i = 0; i < num_key_waiters; ++i) {
		bco_send(key_waiters[i], key_press_t, { .code = 32 });
	}
	num_key_waiters = 0;
	bco_resume(coro);
//!                                                                             [bco_self_host]

//!                                                                             [bco_result]
	bco_spawn(coro, roll_hit, 3);
	while (bco_status(coro) != BCO_TERMINATED) { bco_resume(coro); }
	// NULL if the coroutine ended without a value
	hit_t* rolled = bco_result(coro, roll_hit);
	if (rolled != NULL) { printf("damage %d\n", rolled->damage); }
//!                                                                             [bco_result]

//!                                                                             [bco_ref_host]
	// Any coroutine with the same return and argument types can be referred to
	roll_fn rolls[2];
	rolls[0] = bco_ref(roll_fn, roll_hit);
	rolls[1] = bco_ref(roll_fn, roll_crit);
	bco_spawn(coro, attack_with, rolls[1], 3);
	while (bco_status(coro) != BCO_TERMINATED) { bco_resume(coro); }

	// The host can spawn through a ref too, and read what the coroutine returned
	bco_spawn(coro, rolls[0], 3);
	while (bco_status(coro) != BCO_TERMINATED) { bco_resume(coro); }
	hit_t* ref_rolled = bco_result(coro, rolls[0]);
	if (ref_rolled != NULL) { printf("damage %d\n", ref_rolled->damage); }
//!                                                                             [bco_ref_host]

	use_move(coro, &moves[1], 3);
	while (bco_status(coro) != BCO_TERMINATED) { bco_resume(coro); }

//!                                                                             [bco_mem_size]
	// The coroutine can be heap-allocated
	bco_t* heap_coro = malloc(bco_mem_size(512));
//!                                                                             [bco_spawn_ex]
	// Tell the library the stack size so it can catch an overflow
	bco_spawn_ex(heap_coro, &(bco_spawn_opts_t){ .stack_size = 512 }, test, 2, 3);
//!                                                                             [bco_spawn_ex]
	while (bco_status(heap_coro) != BCO_TERMINATED) { bco_resume(heap_coro); }
	// Just remember to free it once you are done
	free(heap_coro);
//!                                                                             [bco_mem_size]

//!                                                                             [bco_group]
	static bco_group_t group = { 0 };
	const bco_spawn_opts_t grouped = { .stack_size = 512, .group = &group };
	// The storage of a member starts zeroed, which reads as terminated
	bco_t* member = calloc(1, bco_mem_size(grouped.stack_size));
	bco_spawn_ex(member, &grouped, reloadable, 3);
	bco_resume(member);

	// The host reloads every member at once instead of keeping its own list
	bco_loc_t group_blocker;
	if (bco_group_reload_begin(&group)) {
		// ... unload the old code, load the new one, fix up function pointers ...
		bco_group_reload_end(&group);
	} else if (!bco_group_reloadable(&group, &group_blocker)) {
		fprintf(stderr, "%s:%d: plain yield blocks reload\n", group_blocker.file, group_blocker.line);
	}

	for (bco_t* it = bco_group_next(&group, NULL); it != NULL; it = bco_group_next(&group, it)) {
		printf("member %p is %d\n", (void*)it, (int)bco_status(it));
	}

	// A member leaves the group when it terminates, and must do so before its storage is freed
	bco_terminate(member);
	free(member);
//!                                                                             [bco_group]
}
