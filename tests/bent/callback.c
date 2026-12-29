// What an add or a remove callback can change, see bent_sys_def_t::add
// The registrations live in this unit
#define BENT_DEFINE_COMPONENTS
#include "shared.h"
#include "../../btest.h"

// Only the systems below know about this one.
// The part and the flag are the shared components: the test binary is at the
// limit of component types.
BENT_TAG_COMP(cb_owner)
#define cb_part basic_component
#define cb_flag basic_component2

BENT_MSG(cb_ping_msg) { int x; };

typedef struct {
	const char* sys;
	const char* what;
	bent_t entity;
} cb_event_t;

static struct {
	// What cb_maker_sys does from its add callback, when valid
	bool creates_part;
	bent_t gives_flag_to;
	bent_t takes_flag_from;
	bent_t gives_part_to;
	// What cb_part_sys does from its add callback, when valid
	bent_t part_gives_flag_to;
	bent_t part_pings;
	bent_t part_destroys;

	// What they saw
	bent_t part_created;
	bool destroyed_was_there_in_part;
	bool destroyed_was_there_in_maker;

	// Only during the tests below: the shared components are everywhere
	bool recording;
	cb_event_t events[256];
	int num_events;
} cb;

static void
cb_record(const char* sys, const char* what, bent_t entity) {
	if (!cb.recording) { return; }

	BENT_ASSERT(cb.num_events < (int)(sizeof(cb.events) / sizeof(cb.events[0])));
	cb.events[cb.num_events++] = (cb_event_t){ .sys = sys, .what = what, .entity = entity };
}

static int
cb_find(const char* sys, const char* what, bent_t entity) {
	for (int i = 0; i < cb.num_events; ++i) {
		const cb_event_t* event = &cb.events[i];
		if (
			strcmp(event->sys, sys) == 0
			&& strcmp(event->what, what) == 0
			&& bent_equal(event->entity, entity)
		) {
			return i;
		}
	}

	return -1;
}

static int
cb_count(const char* sys, const char* what, bent_t entity) {
	int count = 0;
	for (int i = 0; i < cb.num_events; ++i) {
		const cb_event_t* event = &cb.events[i];
		count += strcmp(event->sys, sys) == 0
			&& strcmp(event->what, what) == 0
			&& bent_equal(event->entity, entity);
	}

	return count;
}

static void
cb_owner1_add(void* userdata, bent_world_t* world, bent_t entity) {
	cb_record("owner1", "add", entity);
}

static void
cb_owner1_on_ping(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	cb_record("owner1", "ping", entity);
}

// Defined on either side of cb_maker_sys: one is notified before it and the
// other after it
BENT_DEFINE_SYS(cb_owner_sys1) = {
	.require = BENT_COMP_LIST(&cb_owner),
	.add = cb_owner1_add,
	.handlers = BENT_MSG_HANDLERS(
		{ &cb_ping_msg, cb_owner1_on_ping }
	),
};

// Changes other entities while the systems are being notified of its own
static void
cb_maker_add(void* userdata, bent_world_t* world, bent_t entity) {
	cb_record("maker", "add", entity);

	if (cb.creates_part) {
		cb.part_created = bent_create_from(world, BENT_PREFAB(BENT_COMP(cb_part)));
	}
	if (!bent_is_invalid(cb.gives_flag_to)) {
		bent_add(world, cb.gives_flag_to, cb_flag, NULL);
	}
	if (!bent_is_invalid(cb.takes_flag_from)) {
		bent_remove(world, cb.takes_flag_from, cb_flag);
	}
	if (!bent_is_invalid(cb.gives_part_to)) {
		bent_add(world, cb.gives_part_to, cb_part, NULL);
	}
	cb.destroyed_was_there_in_maker = bent_has(world, cb.part_destroys, cb_flag);

	cb_record("maker", "add_done", entity);
}

static void
cb_maker_on_ping(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	cb_record("maker", "ping", entity);
}

BENT_DEFINE_SYS(cb_maker_sys) = {
	.require = BENT_COMP_LIST(&cb_owner),
	.add = cb_maker_add,
	.handlers = BENT_MSG_HANDLERS(
		{ &cb_ping_msg, cb_maker_on_ping }
	),
};

static void
cb_owner2_add(void* userdata, bent_world_t* world, bent_t entity) {
	cb_record("owner2", "add", entity);
}

static void
cb_owner2_on_ping(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	cb_record("owner2", "ping", entity);
}

BENT_DEFINE_SYS(cb_owner_sys2) = {
	.require = BENT_COMP_LIST(&cb_owner),
	.add = cb_owner2_add,
	.handlers = BENT_MSG_HANDLERS(
		{ &cb_ping_msg, cb_owner2_on_ping }
	),
};

// Reaches back for other entities from a callback that cb_maker_sys led to
static void
cb_part_add(void* userdata, bent_world_t* world, bent_t entity) {
	cb_record("part", "add", entity);

	if (!bent_is_invalid(cb.part_gives_flag_to)) {
		bent_add(world, cb.part_gives_flag_to, cb_flag, NULL);
	}
	if (!bent_is_invalid(cb.part_pings)) {
		cb_record("part", "ping_sent", cb.part_pings);
		bent_send(world, cb.part_pings, cb_ping_msg, { 0 });
	}
	if (!bent_is_invalid(cb.part_destroys)) {
		bent_destroy(world, cb.part_destroys);
		cb.destroyed_was_there_in_part = bent_has(world, cb.part_destroys, cb_flag);
	}
}

static void
cb_part_remove(void* userdata, bent_world_t* world, bent_t entity) {
	cb_record("part", "remove", entity);
}

BENT_DEFINE_SYS(cb_part_sys) = {
	.require = BENT_COMP_LIST(&cb_part),
	.add = cb_part_add,
	.remove = cb_part_remove,
};

static void
cb_flag_add(void* userdata, bent_world_t* world, bent_t entity) {
	cb_record("flag", "add", entity);
}

static void
cb_flag_remove(void* userdata, bent_world_t* world, bent_t entity) {
	cb_record("flag", "remove", entity);
}

BENT_DEFINE_SYS(cb_flag_sys) = {
	.require = BENT_COMP_LIST(&cb_flag),
	.add = cb_flag_add,
	.remove = cb_flag_remove,
};

static void
init_per_callback_test(void) {
	memset(&cb, 0, sizeof(cb));
	cb.recording = true;
	init_per_test();
}

static void
cleanup_per_callback_test(void) {
	// Nothing more to do for the callbacks of the entities going away
	memset(&cb, 0, sizeof(cb));
	cleanup_per_test();
}

static btest_suite_t callback = {
	.name = "bent/callback",
	.init_per_test = init_per_callback_test,
	.cleanup_per_test = cleanup_per_callback_test,
};

BTEST(callback, other_entities_change_on_the_spot) {
	bent_world_t* world = fixture.world;

	bent_t flagged = bent_create_from(world, BENT_PREFAB(BENT_COMP(cb_flag)));
	bent_t plain = bent_create(world);
	cb.creates_part = true;
	cb.gives_flag_to = plain;
	cb.takes_flag_from = flagged;

	int num_ignored = bent_test_num_ignored;
	bent_t owner = bent_create_from(world, BENT_PREFAB(BENT_COMP(cb_owner)));

	BTEST_EXPECT_EQUAL("%d", bent_test_num_ignored - num_ignored, 0);
	BTEST_EXPECT(bent_has(world, cb.part_created, cb_part));
	BTEST_EXPECT(bent_has(world, plain, cb_flag));
	BTEST_EXPECT(!bent_has(world, flagged, cb_flag));

	// The systems had been notified of each by the time the callback went on
	int begin = cb_find("maker", "add", owner);
	int end = cb_find("maker", "add_done", owner);
	int part_add = cb_find("part", "add", cb.part_created);
	int flag_add = cb_find("flag", "add", plain);
	int flag_remove = cb_find("flag", "remove", flagged);
	BTEST_ASSERT(begin >= 0 && end > begin);
	BTEST_EXPECT(begin < part_add && part_add < flag_add);
	BTEST_EXPECT(flag_add < flag_remove && flag_remove < end);
	BTEST_EXPECT_EQUAL("%d", cb_count("part", "add", cb.part_created), 1);
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "add", plain), 1);
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "remove", flagged), 1);

	// The rest were notified of the owner all the same
	BTEST_EXPECT_EQUAL("%d", cb_count("owner1", "add", owner), 1);
	BTEST_EXPECT_EQUAL("%d", cb_count("owner2", "add", owner), 1);
}

BTEST(callback, its_entity_is_out_of_reach_through_another) {
	bent_world_t* world = fixture.world;

	bent_t other = bent_create(world);
	bent_t owner = bent_create(world);
	cb.gives_part_to = other;
	cb.part_gives_flag_to = owner;

	int num_ignored = bent_test_num_ignored;
	bent_add(world, owner, cb_owner, NULL);

	// The callback for the other entity ran inside the one for the owner
	BTEST_EXPECT(bent_has(world, other, cb_part));
	BTEST_ASSERT_EQUAL("%d", bent_test_num_ignored - num_ignored, 1);
	BTEST_EXPECT(strcmp(bent_test_last_ignored, "bent_add") == 0);
	BTEST_EXPECT(!bent_has(world, owner, cb_flag));
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "add", owner), 0);

	// Once it is over, the same callback goes through
	bent_t another = bent_create_from(world, BENT_PREFAB(BENT_COMP(cb_part)));
	BTEST_EXPECT(bent_is_active(world, another));
	BTEST_EXPECT(bent_has(world, owner, cb_flag));
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "add", owner), 1);
	BTEST_EXPECT_EQUAL("%d", bent_test_num_ignored - num_ignored, 1);
}

BTEST(callback, message_from_a_callback_it_led_to) {
	bent_world_t* world = fixture.world;

	bent_t other = bent_create(world);
	bent_t owner = bent_create(world);
	cb.gives_part_to = other;
	cb.part_pings = owner;

	bent_add(world, owner, cb_owner, NULL);

	// Sent while the systems were being notified of two entities.
	// It went by how far they had got with the owner: to the one before
	// cb_maker_sys and to cb_maker_sys, not to the one after it.
	int sent = cb_find("part", "ping_sent", owner);
	BTEST_ASSERT(sent >= 0);
	BTEST_EXPECT_EQUAL("%d", cb_count("maker", "ping", owner), 1);
	bool owner1_was_notified = cb_find("owner1", "add", owner) < sent;
	bool owner2_was_notified = cb_find("owner2", "add", owner) < sent;
	BTEST_EXPECT(owner1_was_notified != owner2_was_notified);
	BTEST_EXPECT_EQUAL("%d", cb_count("owner1", "ping", owner), (int)owner1_was_notified);
	BTEST_EXPECT_EQUAL("%d", cb_count("owner2", "ping", owner), (int)owner2_was_notified);
}

BTEST(callback, destroy_waits_for_the_outermost) {
	bent_world_t* world = fixture.world;

	bent_t doomed = bent_create_from(world, BENT_PREFAB(BENT_COMP(cb_flag)));
	bent_t other = bent_create(world);
	bent_t owner = bent_create(world);
	cb.gives_part_to = other;
	cb.part_destroys = doomed;

	bent_add(world, owner, cb_owner, NULL);

	// Not when the callback for the other entity was over, nor when
	// cb_maker_sys had done with the owner: when every system had
	BTEST_EXPECT(cb.destroyed_was_there_in_part);
	BTEST_EXPECT(cb.destroyed_was_there_in_maker);
	BTEST_EXPECT(!bent_is_active(world, doomed));
	int removed = cb_find("flag", "remove", doomed);
	BTEST_EXPECT(removed > cb_find("maker", "add_done", owner));
	BTEST_EXPECT(removed > cb_find("owner1", "add", owner));
	BTEST_EXPECT(removed > cb_find("owner2", "add", owner));
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "remove", doomed), 1);
}

BTEST(callback, while_loaded_entities_are_matched) {
	bent_world_t* world = fixture.world;

	bent_t filler = { .index = 0, .gen = 1 };
	bent_t first = { .index = 1, .gen = 1 };
	bent_t second = { .index = 2, .gen = 1 };
	bent_t third = { .index = 3, .gen = 1 };

	bent_begin_load(world);
	BTEST_ASSERT(bent_reserve(world, filler));
	BTEST_ASSERT(bent_reserve(world, first));
	BTEST_ASSERT(bent_reserve(world, second));
	BTEST_ASSERT(bent_reserve(world, third));
	bent_restore(world, first, cb_owner);
	bent_restore(world, second, cb_part);
	bent_restore(world, third, cb_part);
	bent_restore(world, third, cb_flag);

	// The callback for the first one changes the second and creates a part.
	// The callback for that part destroys the third.
	cb.creates_part = true;
	cb.gives_flag_to = second;
	cb.part_destroys = third;
	int num_ignored = bent_test_num_ignored;
	bent_end_load(world);

	BTEST_EXPECT_EQUAL("%d", bent_test_num_ignored - num_ignored, 0);

	// Created after the loaded ones: notified once, on the spot
	bent_t created = cb.part_created;
	BTEST_ASSERT(bent_is_active(world, created));
	BTEST_EXPECT(created.index > third.index);
	BTEST_EXPECT_EQUAL("%d", cb_count("part", "add", created), 1);
	BTEST_EXPECT(cb_find("part", "add", created) < cb_find("maker", "add_done", first));

	// Changed before its turn: notified once, with what it had by then
	BTEST_EXPECT(bent_has(world, second, cb_flag));
	BTEST_EXPECT_EQUAL("%d", cb_count("part", "add", second), 1);
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "add", second), 1);
	BTEST_EXPECT(cb_find("flag", "add", second) > cb_find("maker", "add_done", first));

	// Destroyed before its turn: never notified
	BTEST_EXPECT(!bent_is_active(world, third));
	BTEST_EXPECT_EQUAL("%d", cb_count("part", "add", third), 0);
	BTEST_EXPECT_EQUAL("%d", cb_count("part", "remove", third), 0);
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "add", third), 0);
	BTEST_EXPECT_EQUAL("%d", cb_count("flag", "remove", third), 0);
}
