// The message registration lives in this unit
#define BENT_DEFINE_COMPONENTS
#include "shared.h"
#include "../../btest.h"

BENT_MSG(poke_msg) { int x; };

static btest_suite_t component = {
	.name = "bent/component",
	.init_per_test = init_per_test,
	.cleanup_per_test = cleanup_per_test,
};

BTEST(component, basic) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	BTEST_EXPECT(!bent_has(world, ent, basic_component));
	BTEST_EXPECT(bent_is_active(world, ent));

	void* ptr1 = bent_add(world, ent, basic_component, NULL);
	BTEST_EXPECT(ptr1 != NULL);
	void* ptr2 = bent_add(world, ent, basic_component, NULL);
	BTEST_EXPECT_EQUAL("%p", ptr1, ptr2);

	BTEST_EXPECT(bent_has(world, ent, basic_component));

	bent_destroy(world, ent);
	BTEST_EXPECT(!bent_has(world, ent, basic_component));
	BTEST_EXPECT(!bent_is_active(world, ent));
}

BTEST(component, add_remove) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);

	bent_add(world, ent, basic_component, NULL);
	BTEST_EXPECT(bent_has(world, ent, basic_component));

	bent_remove(world, ent, basic_component);
	BTEST_EXPECT(!bent_has(world, ent, basic_component));
}

BTEST(component, data_has_separate_storage) {
	bent_world_t* world = fixture.world;

	bent_t ent1 = bent_create(world);
	bent_t ent2 = bent_create(world);

	bent_add(world, ent1, basic_component, &(int){ 1 });
	bent_add(world, ent2, basic_component, &(int){ 2 });

	int data1 = *(int*)bent_get(world, ent1, basic_component);
	int data2 = *(int*)bent_get(world, ent2, basic_component);

	BTEST_EXPECT_EQUAL("%d", data1, 1);
	BTEST_EXPECT_EQUAL("%d", data2, 2);

	bent_destroy(world, ent1);
	data2 = *(int*)bent_get(world, ent2, basic_component);
	BTEST_EXPECT_EQUAL("%d", data2, 2);

	bent_t ent3 = bent_create(world);

	BTEST_EXPECT(!bent_has(world, ent3, basic_component));
	BTEST_EXPECT(!bent_has(world, ent3, basic_component2));

	bent_add(world, ent3, basic_component2, &(float) { 6.7f });

	BTEST_EXPECT(!bent_has(world, ent3, basic_component));
	BTEST_EXPECT(bent_has(world, ent3, basic_component2));

	data2 = *(int*)bent_get(world, ent2, basic_component);
	float data3 = *(float*)bent_get(world, ent3, basic_component2);

	BTEST_EXPECT_EQUAL("%d", data2, 2);
	BTEST_EXPECT_EQUAL("%f", data3, 6.7f);
}

BTEST(component, data_recycle_storage) {
	bent_world_t* world = fixture.world;

	bent_t ent1 = bent_create(world);
	bent_t ent2 = bent_create(world);
	(void)ent2;

	bent_destroy(world, ent1);
	bent_t ent3 = bent_create(world);

	BTEST_EXPECT_EQUAL("%d", ent1.index, ent3.index);
	BTEST_EXPECT(bent_is_active(world, ent3));
	BTEST_EXPECT(!bent_is_active(world, ent1));
}

BTEST(component, null_handle) {
	bent_world_t* world = fixture.world;

	bent_t null = { 0 };
	BTEST_EXPECT(!bent_is_active(world, null));
	BTEST_EXPECT(!bent_has(world, null, basic_component));
	BTEST_EXPECT(!bent_has(world, null, basic_component2));
	BTEST_EXPECT_EQUAL("%p", bent_add(world, null, basic_component2, NULL), NULL);
	BTEST_EXPECT_EQUAL("%p", bent_get(world, null, basic_component2), NULL);

	bent_destroy(world, null);
}

typedef struct component_with_callback_init_s component_with_callback_init_t;

typedef struct {
	component_with_callback_init_t* init_arg;
	bent_world_t* init_world;
} component_with_callback_t;

struct component_with_callback_init_s {
	int value;
	bent_world_t* cleanup_world;
	// When valid, the entity the component is for: the init and the cleanup
	// try to change it, and the init sends it a message
	bent_t self;
};

static void
component_with_callback_init(bent_world_t* world, void* data_, void* arg) {
	component_with_callback_t* data = data_;
	data->init_world = world;
	data->init_arg = arg;
	data->init_arg->value = 1;

	bent_t self = data->init_arg->self;
	if (!bent_is_invalid(self)) {
		bent_add(world, self, basic_component2, NULL);
		bent_send(world, self, poke_msg, { 0 });
	}
}

static void
component_with_callback_cleanup(bent_world_t* world, void* data_) {
	component_with_callback_t* data = data_;
	data->init_arg->cleanup_world = world;
	data->init_arg->value = 2;

	bent_t self = data->init_arg->self;
	if (!bent_is_invalid(self)) {
		bent_remove(world, self, basic_component);
		bent_add(world, self, basic_component2, NULL);
	}
}

BENT_DEFINE_COMP(component_with_callback) = {
	.size = sizeof(component_with_callback_t),
	.init = component_with_callback_init,
	.cleanup = component_with_callback_cleanup,
	.flags = BENT_COMP_TRANSIENT,
};
BENT_DEFINE_COMP_ADDER_EX(component_with_callback, component_with_callback_t, component_with_callback_init_t)

typedef struct {
	int num_pokes;
} poke_counter_t;

static void
count_poke(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	poke_counter_t* sys = userdata;
	++sys->num_pokes;
}

// Has been notified of an entity by the time component_with_callback is
// added to it
BENT_DEFINE_SYS(poke_known_sys) = {
	.size = sizeof(poke_counter_t),
	.require = BENT_COMP_LIST(&basic_component),
	.handlers = BENT_MSG_HANDLERS(
		{ &poke_msg, count_poke }
	),
};

// Has not: it is notified of the component after its init
BENT_DEFINE_SYS(poke_new_sys) = {
	.size = sizeof(poke_counter_t),
	.require = BENT_COMP_LIST(&component_with_callback),
	.handlers = BENT_MSG_HANDLERS(
		{ &poke_msg, count_poke }
	),
};

BTEST(component, callback) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);

	component_with_callback_init_t arg = { .value = 3 };
	component_with_callback_t* comp = bent_add_component_with_callback(world, ent, &arg);
	BTEST_EXPECT_EQUAL("%p", (void*)comp->init_arg, (void*)&arg);
	BTEST_EXPECT_EQUAL("%p", (void*)comp->init_world, (void*)world);
	BTEST_EXPECT_EQUAL("%d", arg.value, 1);

	// Remove should invoke the callback
	bent_remove(world, ent, component_with_callback);
	BTEST_EXPECT_EQUAL("%d", arg.value, 2);
	BTEST_EXPECT_EQUAL("%p", (void*)arg.cleanup_world, (void*)world);
	arg.cleanup_world = NULL;

	// Add again to init again
	bent_add_component_with_callback(world, ent, &arg);
	BTEST_EXPECT_EQUAL("%d", arg.value, 1);

	// Destroy should invoke the callback
	bent_destroy(world, ent);
	BTEST_EXPECT_EQUAL("%d", arg.value, 2);
	BTEST_EXPECT_EQUAL("%p", (void*)arg.cleanup_world, (void*)world);
}

BTEST(component, init_cannot_change_its_entity) {
	bent_world_t* world = fixture.world;
	simple_system_t* both = bent_get_sys_data(world, double_match_system);
	poke_counter_t* known = bent_get_sys_data(world, poke_known_sys);
	poke_counter_t* new = bent_get_sys_data(world, poke_new_sys);
	bent_query_t both_query = bent_sys_query(world, double_match_system);

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);

	component_with_callback_init_t arg = { .self = ent };
	int num_ignored = bent_test_num_ignored;
	bent_add_component_with_callback(world, ent, &arg);

	// Ignored: the component was on its way in
	BTEST_ASSERT_EQUAL("%d", bent_test_num_ignored - num_ignored, 1);
	BTEST_EXPECT(strcmp(bent_test_last_ignored, "bent_add") == 0);
	BTEST_EXPECT(!bent_has(world, ent, basic_component2));
	BTEST_EXPECT_EQUAL("%d", both->num_adds, 0);
	BTEST_EXPECT_EQUAL("%d", (int)bent_query_count(world, both_query), 0);

	// The message went by what the systems had been notified of
	BTEST_EXPECT_EQUAL("%d", known->num_pokes, 1);
	BTEST_EXPECT_EQUAL("%d", new->num_pokes, 0);

	// From ordinary code it goes through, and the systems are notified once
	bent_add(world, ent, basic_component2, NULL);
	BTEST_EXPECT_EQUAL("%d", both->num_adds, 1);

	// While the argument is still there for the cleanup
	bent_destroy(world, ent);
}

BTEST(component, init_cannot_change_an_entity_being_created) {
	bent_world_t* world = fixture.world;
	simple_system_t* both = bent_get_sys_data(world, double_match_system);
	poke_counter_t* known = bent_get_sys_data(world, poke_known_sys);
	poke_counter_t* new = bent_get_sys_data(world, poke_new_sys);
	bent_query_t both_query = bent_sys_query(world, double_match_system);

	// An init is not given its entity.
	// The handle of the next one is that of the last one destroyed, a
	// generation later.
	bent_t probe = bent_create(world);
	bent_destroy(world, probe);
	bent_t next = { .index = probe.index, .gen = probe.gen + 2 };

	int num_ignored = bent_test_num_ignored;
	bent_t ent = bent_create_from(world, BENT_PREFAB(
		BENT_COMP(basic_component),
		BENT_COMP(component_with_callback, { .self = next })
	));
	BTEST_ASSERT(bent_equal(ent, next));

	// Ignored: the entity was being put together
	BTEST_ASSERT_EQUAL("%d", bent_test_num_ignored - num_ignored, 1);
	BTEST_EXPECT(strcmp(bent_test_last_ignored, "bent_add") == 0);
	BTEST_EXPECT(!bent_has(world, ent, basic_component2));
	BTEST_EXPECT_EQUAL("%d", both->num_adds, 0);
	BTEST_EXPECT_EQUAL("%d", (int)bent_query_count(world, both_query), 0);

	// No system had been notified of the entity
	BTEST_EXPECT_EQUAL("%d", known->num_pokes, 0);
	BTEST_EXPECT_EQUAL("%d", new->num_pokes, 0);

	// While the argument is still there for the cleanup
	bent_destroy(world, ent);
}

BTEST(component, cleanup_cannot_change_an_entity_being_destroyed) {
	bent_world_t* world = fixture.world;
	simple_system_t* both = bent_get_sys_data(world, double_match_system);
	bent_query_t both_query = bent_sys_query(world, double_match_system);

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);
	component_with_callback_init_t arg = { 0 };
	bent_add_component_with_callback(world, ent, &arg);

	// Only the cleanup tries
	arg.self = ent;
	int num_ignored = bent_test_num_ignored;
	bent_destroy(world, ent);

	// A removal and an addition, both ignored: the entity was on its way out
	BTEST_EXPECT(!bent_is_active(world, ent));
	BTEST_EXPECT_EQUAL("%d", arg.value, 2);
	BTEST_ASSERT_EQUAL("%d", bent_test_num_ignored - num_ignored, 2);
	BTEST_EXPECT(strcmp(bent_test_last_ignored, "bent_add") == 0);
	BTEST_EXPECT_EQUAL("%d", both->num_adds, 0);
	BTEST_EXPECT_EQUAL("%d", both->num_removes, 0);
	// Nothing of it is left in a query
	BTEST_EXPECT_EQUAL("%d", (int)bent_query_count(world, both_query), 0);
}

BTEST(component, stable_pointers) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	int* ptr = bent_add(world, ent, basic_component, &(int){ 42 });

	// Force the component storage to grow many times
	for (int i = 0; i < 100000; ++i) {
		bent_t other = bent_create(world);
		bent_add(world, other, basic_component, &(int){ i });
	}

	BTEST_EXPECT_EQUAL("%p", (void*)ptr, bent_get(world, ent, basic_component));
	BTEST_EXPECT_EQUAL("%d", *ptr, 42);
}
