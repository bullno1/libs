// The message registration lives in this unit
#define BENT_DEFINE_COMPONENTS
#include "shared.h"
#include "../../btest.h"

static struct {
	bent_world_t* world;
	const bent_sys_def_t* def_backup;
} reload_fixture;

static inline void
init_per_reload_test(void) {
	memset(&reload_fixture, 0, sizeof(reload_fixture));

	bent_init(&reload_fixture.world, NULL);
	reload_fixture.def_backup = double_match_system.def;
}

static inline void
cleanup_per_reload_test(void) {
	double_match_system.def = reload_fixture.def_backup;
	bent_init(&reload_fixture.world, NULL);
	bent_cleanup(&reload_fixture.world);
	reload_fixture.world = NULL;
}

static btest_suite_t reload = {
	.name = "bent/reload",
	.init_per_test = init_per_reload_test,
	.cleanup_per_test = cleanup_per_reload_test,
};

typedef struct {
	int num_inits;
} reinit_data_t;

static void
count_init(void* userdata, bent_world_t* world) {
	reinit_data_t* sys = userdata;
	++sys->num_inits;
}

BENT_DEFINE_SYS(without_reinit) = {
	.size = sizeof(reinit_data_t),
	.init = count_init,
};

BENT_DEFINE_SYS(with_reinit) = {
	.size = sizeof(reinit_data_t),
	.init = count_init,
	.flags = BENT_SYS_ALLOW_REINIT,
};

BTEST(reload, reload_with_new_match) {
	bent_world_t* world = reload_fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);

	simple_system_t* sys = bent_get_sys_data(world, double_match_system);
	BTEST_EXPECT_EQUAL("%d", sys->num_adds, 0);
	BTEST_EXPECT_EQUAL("%d", sys->num_removes, 0);

	bent_sys_def_t new_def = *reload_fixture.def_backup;
	double_match_system.def = &new_def;

	// Reload
	new_def.require = BENT_COMP_LIST(&basic_component);
	bent_init(&world, NULL);
	sys = bent_get_sys_data(world, double_match_system);
	BTEST_EXPECT_EQUAL("%d", sys->num_adds, 1);
	BTEST_EXPECT_EQUAL("%d", sys->num_removes, 0);

	// System data persists between reload
	new_def.require = BENT_COMP_LIST(&basic_component2);
	bent_init(&world, NULL);
	sys = bent_get_sys_data(world, double_match_system);
	BTEST_EXPECT_EQUAL("%d", sys->num_adds, 1);
	BTEST_EXPECT_EQUAL("%d", sys->num_removes, 1);
}

// Sends to the last entity from every add callback, and handles what it sends
BENT_MSG(ping_msg) { int x; };

typedef struct {
	bent_t target;
	int num_adds;
	int num_pings;
	// How many entities it had been notified of at the first ping
	int num_adds_at_first_ping;
} pinger_t;

static void
pinger_add(void* userdata, bent_world_t* world, bent_t entity) {
	pinger_t* sys = userdata;
	++sys->num_adds;
	bent_send(world, sys->target, ping_msg, { 0 });
}

// Sends to the entity it is losing
static void
pinger_remove(void* userdata, bent_world_t* world, bent_t entity) {
	bent_send(world, entity, ping_msg, { 0 });
}

static void
pinger_on_ping(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	pinger_t* sys = userdata;
	if (sys->num_pings++ == 0) {
		sys->num_adds_at_first_ping = sys->num_adds;
	}
}

BENT_DEFINE_SYS(pinger) = {
	.size = sizeof(pinger_t),
	.require = BENT_COMP_LIST(&basic_component2),
	.add = pinger_add,
	.remove = pinger_remove,
	.handlers = BENT_MSG_HANDLERS(
		{ &ping_msg, pinger_on_ping }
	),
};

BTEST(reload, message_during_a_new_match) {
	bent_world_t* world = reload_fixture.world;

	bent_t first = bent_create(world);
	bent_add(world, first, basic_component, NULL);
	bent_t last = bent_create(world);
	bent_add(world, last, basic_component, NULL);

	pinger_t* sys = bent_get_sys_data(world, pinger);
	sys->target = last;
	BTEST_EXPECT_EQUAL("%d", sys->num_adds, 0);

	// Reload with a filter that both entities match
	const bent_sys_def_t* def_backup = pinger.def;
	bent_sys_def_t new_def = *def_backup;
	new_def.require = BENT_COMP_LIST(&basic_component);
	pinger.def = &new_def;
	bent_init(&world, NULL);
	sys = bent_get_sys_data(world, pinger);

	// The ping sent while the system was being notified of the first entity
	// did not reach it: it was yet to be notified of the last one
	BTEST_EXPECT_EQUAL("%d", sys->num_adds, 2);
	BTEST_EXPECT_EQUAL("%d", sys->num_pings, 1);
	BTEST_EXPECT_EQUAL("%d", sys->num_adds_at_first_ping, 2);

	pinger.def = def_backup;
	bent_init(&world, NULL);
}

BTEST(reload, message_during_a_lost_match) {
	bent_world_t* world = reload_fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component2, NULL);

	pinger_t* sys = bent_get_sys_data(world, pinger);
	BTEST_EXPECT_EQUAL("%d", sys->num_pings, 0);

	// Reload with a filter that the entity does not match
	const bent_sys_def_t* def_backup = pinger.def;
	bent_sys_def_t new_def = *def_backup;
	new_def.require = BENT_COMP_LIST(&basic_component);
	pinger.def = &new_def;
	bent_init(&world, NULL);
	sys = bent_get_sys_data(world, pinger);

	// The ping sent from the remove callback reached the system: it had not
	// returned
	BTEST_EXPECT_EQUAL("%d", sys->num_pings, 1);

	// Now it has
	bent_send(world, ent, ping_msg, { 0 });
	BTEST_EXPECT_EQUAL("%d", sys->num_pings, 1);

	pinger.def = def_backup;
	bent_init(&world, NULL);
}

typedef struct {
	bent_t target;
	bent_t made;
	int num_adds;
	int num_target_adds;
} granter_t;

static void
granter_add(void* userdata, bent_world_t* world, bent_t entity) {
	granter_t* sys = userdata;
	++sys->num_adds;
	if (bent_equal(entity, sys->target)) {
		++sys->num_target_adds;
	} else if (!bent_is_invalid(sys->target)) {
		bent_add(world, sys->target, basic_component, NULL);
		sys->made = bent_create(world);
	}
}

BENT_DEFINE_SYS(granter) = {
	.size = sizeof(granter_t),
	.require = BENT_COMP_LIST(&basic_component2),
	.add = granter_add,
};

BTEST(reload, change_during_a_new_match_is_ignored) {
	bent_world_t* world = reload_fixture.world;

	bent_t first = bent_create(world);
	bent_add(world, first, basic_component, NULL);
	bent_t last = bent_create(world);

	granter_t* sys = bent_get_sys_data(world, granter);
	sys->target = last;

	// Reload with a filter that the first entity matches.
	// From its add callback, the system tries to make the last one match too
	// and to create one: here not even another entity can change.
	const bent_sys_def_t* def_backup = granter.def;
	bent_sys_def_t new_def = *def_backup;
	new_def.require = BENT_COMP_LIST(&basic_component);
	granter.def = &new_def;
	int num_ignored = bent_test_num_ignored;
	bent_init(&world, NULL);
	sys = bent_get_sys_data(world, granter);

	BTEST_ASSERT_EQUAL("%d", bent_test_num_ignored - num_ignored, 2);
	BTEST_EXPECT(strcmp(bent_test_last_ignored, "bent_create") == 0);
	BTEST_EXPECT(bent_is_invalid(sys->made));
	BTEST_EXPECT(!bent_has(world, last, basic_component));
	BTEST_EXPECT_EQUAL("%d", sys->num_adds, 1);
	BTEST_EXPECT_EQUAL("%d", sys->num_target_adds, 0);

	// From ordinary code it goes through, and the system is told once
	bent_add(world, last, basic_component, NULL);
	BTEST_EXPECT_EQUAL("%d", sys->num_adds, 2);
	BTEST_EXPECT_EQUAL("%d", sys->num_target_adds, 1);

	granter.def = def_backup;
	bent_init(&world, NULL);
}

BTEST(reload, reinit) {
	bent_world_t* world = reload_fixture.world;

	reinit_data_t* sys_without_reinit = bent_get_sys_data(world, without_reinit);
	reinit_data_t* sys_with_reinit = bent_get_sys_data(world, with_reinit);
	BTEST_EXPECT_EQUAL("%d", sys_without_reinit->num_inits, 1);
	BTEST_EXPECT_EQUAL("%d", sys_with_reinit->num_inits, 1);

	bent_init(&world, NULL);
	sys_without_reinit = bent_get_sys_data(world, without_reinit);
	sys_with_reinit = bent_get_sys_data(world, with_reinit);
	BTEST_EXPECT_EQUAL("%d", sys_without_reinit->num_inits, 1);
	BTEST_EXPECT_EQUAL("%d", sys_with_reinit->num_inits, 2);
}
