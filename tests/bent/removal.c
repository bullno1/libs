// A removed component stays, data included, until every system has been told.
// Meanwhile its entity cannot change again, see bent_refuse_change.
// The registrations live in this unit
#define BENT_DEFINE_COMPONENTS
#include "shared.h"
#include "../../btest.h"

// Written into the data by cleanup so that a read after it is caught
#define POISON -1000

typedef struct { int value; } tracked_t;

static int num_tracked_cleanups;
// When valid, the cleanup marks it as an orphan
static bent_t cleanup_target;

BENT_DECLARE_COMP(orphan)

static void
tracked_cleanup(bent_world_t* world, void* data) {
	++num_tracked_cleanups;
	((tracked_t*)data)->value = POISON;
	bent_add(world, cleanup_target, orphan, NULL);
}

BENT_DEFINE_COMP(tracked) = {
	.size = sizeof(tracked_t),
	.cleanup = tracked_cleanup,
	.flags = BENT_COMP_TRANSIENT,
};

// Only the systems below know about these
BENT_TAG_COMP(partner)
BENT_TAG_COMP(orphan)

BENT_MSG(strip_msg) { bool partner_too; bool add_back; };

// The same request as a component: stripper_sys serves it from its add
// callback, where changes of its entity are ignored
typedef struct { bool partner_too; bool add_back; } strip_order_t;

BENT_DEFINE_COMP(strip_order) = {
	.size = sizeof(strip_order_t),
	.flags = BENT_COMP_TRANSIENT,
};

typedef struct {
	int num_adds;
	int num_removes;
	// What the last remove callback saw
	bool saw_tracked;
	bool saw_partner;
	int value_seen;
	// What whoever removed it saw right after removing
	bool still_has_after_remove;
	void* added_back;
} removal_sys_t;

static void
removal_sys_add(void* userdata, bent_world_t* world, bent_t entity) {
	removal_sys_t* sys = userdata;
	++sys->num_adds;
}

static void
removal_sys_remove(void* userdata, bent_world_t* world, bent_t entity) {
	removal_sys_t* sys = userdata;
	++sys->num_removes;
	sys->saw_tracked = bent_has(world, entity, tracked);
	sys->saw_partner = bent_has(world, entity, partner);
	tracked_t* data = bent_get(world, entity, tracked);
	sys->value_seen = data != NULL ? data->value : 0;
}

static void
strip(removal_sys_t* sys, bent_world_t* world, bent_t entity, bool partner_too, bool add_back) {
	bent_remove(world, entity, tracked);
	// Again: nothing more happens
	bent_remove(world, entity, tracked);
	sys->still_has_after_remove = bent_has(world, entity, tracked)
		&& bent_get(world, entity, tracked) != NULL;

	if (partner_too) {
		bent_remove(world, entity, partner);
	}
	if (add_back) {
		sys->added_back = bent_add(world, entity, tracked, &(tracked_t){ .value = 99 });
	}
}

static void
tracked_pair_on_strip(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const strip_msg_t* request = msg;
	strip(userdata, world, entity, request->partner_too, request->add_back);
}

// Needs both: its remove callback should still see both
BENT_DEFINE_SYS(tracked_pair_sys) = {
	.size = sizeof(removal_sys_t),
	.require = BENT_COMP_LIST(&tracked, &partner),
	.add = removal_sys_add,
	.remove = removal_sys_remove,
	.handlers = BENT_MSG_HANDLERS(
		{ &strip_msg, tracked_pair_on_strip }
	),
};

// What it sees is reported to tracked_pair_sys, like the handler does
static void
stripper_add(void* userdata, bent_world_t* world, bent_t entity) {
	const strip_order_t* order = bent_get(world, entity, strip_order);
	strip(
		bent_get_sys_data(world, tracked_pair_sys),
		world, entity,
		order->partner_too, order->add_back
	);
}

BENT_DEFINE_SYS(stripper_sys) = {
	.require = BENT_COMP_LIST(&strip_order),
	.add = stripper_add,
};

// Marks the entity from its remove callback
static void
orphan_maker_remove(void* userdata, bent_world_t* world, bent_t entity) {
	removal_sys_remove(userdata, world, entity);
	bent_add(world, entity, orphan, NULL);
}

BENT_DEFINE_SYS(orphan_maker_sys) = {
	.size = sizeof(removal_sys_t),
	.require = BENT_COMP_LIST(&tracked),
	.remove = orphan_maker_remove,
};

// Can never match: orphan is not added while tracked is on its way out
BENT_DEFINE_SYS(tracked_orphan_sys) = {
	.size = sizeof(removal_sys_t),
	.require = BENT_COMP_LIST(&tracked, &orphan),
	.add = removal_sys_add,
	.remove = removal_sys_remove,
};

static void
init_per_removal_test(void) {
	num_tracked_cleanups = 0;
	cleanup_target = BENT_INVALID;
	bent_test_tolerate_asserts = false;
	bent_test_num_failed_asserts = 0;
	init_per_test();
}

static void
cleanup_per_removal_test(void) {
	cleanup_per_test();
	bent_test_tolerate_asserts = false;
}

static btest_suite_t removal = {
	.name = "bent/removal",
	.init_per_test = init_per_removal_test,
	.cleanup_per_test = cleanup_per_removal_test,
};

static bent_t
make_pair(bent_world_t* world) {
	bent_t ent = bent_create(world);
	bent_add(world, ent, tracked, &(tracked_t){ .value = 7 });
	bent_add(world, ent, partner, NULL);
	return ent;
}

BTEST(removal, from_ordinary_code) {
	bent_world_t* world = fixture.world;
	removal_sys_t* pair = bent_get_sys_data(world, tracked_pair_sys);
	bent_t ent = make_pair(world);

	bent_remove(world, ent, tracked);

	BTEST_EXPECT_EQUAL("%d", pair->num_removes, 1);
	BTEST_EXPECT(pair->saw_tracked);
	BTEST_EXPECT_EQUAL("%d", pair->value_seen, 7);
	// All done by the time it returns
	BTEST_EXPECT(!bent_has(world, ent, tracked));
	BTEST_EXPECT(bent_get(world, ent, tracked) == NULL);
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 1);
}

BTEST(removal, from_a_handler) {
	bent_world_t* world = fixture.world;
	removal_sys_t* pair = bent_get_sys_data(world, tracked_pair_sys);
	bent_t ent = make_pair(world);

	bent_send(world, ent, strip_msg, { 0 });

	// A handler is ordinary code when its sender is: all done by the time
	// the removal returned to it
	BTEST_EXPECT(!pair->still_has_after_remove);
	// The remove callback still saw it, data included
	BTEST_EXPECT_EQUAL("%d", pair->num_removes, 1);
	BTEST_EXPECT(pair->saw_tracked);
	BTEST_EXPECT_EQUAL("%d", pair->value_seen, 7);

	BTEST_EXPECT(!bent_has(world, ent, tracked));
	BTEST_EXPECT(bent_has(world, ent, partner));
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 1);
}

BTEST(removal, ignored_from_a_callback) {
	bent_world_t* world = fixture.world;
	removal_sys_t* pair = bent_get_sys_data(world, tracked_pair_sys);
	bent_t ent = make_pair(world);
	void* data = bent_get(world, ent, tracked);

	int num_ignored = bent_test_num_ignored;
	bent_add(world, ent, strip_order, &(strip_order_t){ .partner_too = true, .add_back = true });

	// Three removals, none happened
	BTEST_ASSERT_EQUAL("%d", bent_test_num_ignored - num_ignored, 3);
	BTEST_EXPECT(strcmp(bent_test_last_ignored, "bent_remove") == 0);
	BTEST_EXPECT(pair->still_has_after_remove);
	BTEST_EXPECT_EQUAL("%d", pair->num_removes, 0);
	BTEST_EXPECT(bent_has(world, ent, tracked));
	BTEST_EXPECT(bent_has(world, ent, partner));
	BTEST_EXPECT_EQUAL("%d", ((tracked_t*)data)->value, 7);
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 0);
	BTEST_EXPECT_EQUAL("%d", count_query(world, bent_sys_query(world, tracked_pair_sys)), 1);

	// Asking for a component that is there is no change: it is answered
	BTEST_EXPECT(pair->added_back == data);
}

BTEST(removal, add_from_remove_callback_is_ignored) {
	bent_world_t* world = fixture.world;
	removal_sys_t* maker = bent_get_sys_data(world, orphan_maker_sys);
	removal_sys_t* never = bent_get_sys_data(world, tracked_orphan_sys);

	bent_t ent = bent_create(world);
	bent_add(world, ent, tracked, &(tracked_t){ .value = 3 });
	int num_ignored = bent_test_num_ignored;
	bent_remove(world, ent, tracked);

	BTEST_EXPECT_EQUAL("%d", maker->num_removes, 1);
	BTEST_EXPECT_EQUAL("%d", maker->value_seen, 3);
	BTEST_EXPECT(!bent_has(world, ent, tracked));
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 1);

	BTEST_ASSERT_EQUAL("%d", bent_test_num_ignored - num_ignored, 1);
	BTEST_EXPECT(strcmp(bent_test_last_ignored, "bent_add") == 0);
	BTEST_EXPECT(!bent_has(world, ent, orphan));
	BTEST_EXPECT_EQUAL("%d", never->num_adds, 0);
	BTEST_EXPECT_EQUAL("%d", never->num_removes, 0);
	BTEST_EXPECT_EQUAL("%d", count_query(world, bent_sys_query(world, tracked_orphan_sys)), 0);
}

BTEST(removal, change_from_the_cleanup) {
	bent_world_t* world = fixture.world;
	bent_t removed = make_pair(world);
	bent_t destroyed = make_pair(world);
	bent_t bystander = bent_create(world);

	// The cleanup of a removed component is still part of the removal: its
	// entity cannot change
	cleanup_target = removed;
	bent_remove(world, removed, tracked);
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 1);
	BTEST_EXPECT(!bent_has(world, removed, orphan));

	// Another entity can
	bent_add(world, removed, tracked, &(tracked_t){ .value = 7 });
	cleanup_target = bystander;
	bent_remove(world, removed, tracked);
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 2);
	BTEST_EXPECT(bent_has(world, bystander, orphan));
	bent_remove(world, bystander, orphan);

	// The cleanup of a destroyed entity comes after everyone has been told
	bent_destroy(world, destroyed);
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 3);
	BTEST_EXPECT(bent_has(world, bystander, orphan));

	cleanup_target = BENT_INVALID;
}

BTEST(removal, then_destroy) {
	bent_world_t* world = fixture.world;
	removal_sys_t* pair = bent_get_sys_data(world, tracked_pair_sys);
	bent_t ent = make_pair(world);
	bent_t other = make_pair(world);

	bent_remove(world, ent, tracked);
	bent_destroy(world, ent);
	bent_destroy(world, other);

	// Once each, whichever way it goes
	BTEST_EXPECT_EQUAL("%d", pair->num_removes, 2);
	BTEST_EXPECT_EQUAL("%d", pair->value_seen, 7);
	BTEST_EXPECT_EQUAL("%d", num_tracked_cleanups, 2);
}
