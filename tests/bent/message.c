// The message registrations live in this unit
#define BENT_DEFINE_COMPONENTS
#include "shared.h"
#include "../../btest.h"

BENT_MSG(hit_msg) { bent_t source; int amount; };
BENT_MSG(echo_msg) { int depth; double value; };
BENT_MSG(unused_msg) { int x; };
BENT_MSG(tick_msg) { int turn; };
BENT_MSG(grow_msg) { int x; };
BENT_MSG(ask_msg) { int* answer; };
BENT_MSG(relay_ask_msg) { int x; };
BENT_MSG(reap_msg) { int x; };
BENT_MSG(twin_msg) { int x; };

// Nobody but the systems below know about these
BENT_TAG_COMP(chatty)
BENT_TAG_COMP(loud)
BENT_TAG_COMP(twin)
BENT_TAG_COMP(seed)

typedef struct {
	const char* sys;
	const char* msg;
	bent_t entity;
	int amount;
	int depth;
	double value;
} event_t;

static struct {
	event_t events[2048];
	int num_events;
} log;

static void
init_per_message_test(void) {
	memset(&log, 0, sizeof(log));
	init_per_test();
}

static btest_suite_t message = {
	.name = "bent/message",
	.init_per_test = init_per_message_test,
	.cleanup_per_test = cleanup_per_test,
};

static void
record(const char* sys, const char* msg, bent_t entity, int amount, int depth, double value) {
	BENT_ASSERT(log.num_events < (int)(sizeof(log.events) / sizeof(log.events[0])));
	log.events[log.num_events++] = (event_t){
		.sys = sys,
		.msg = msg,
		.entity = entity,
		.amount = amount,
		.depth = depth,
		.value = value,
	};
}

static int
count_echoes(int depth) {
	int count = 0;
	for (int i = 0; i < log.num_events; ++i) {
		const event_t* event = &log.events[i];
		if (strcmp(event->msg, "echo") == 0 && (depth == 0 || event->depth == depth)) {
			++count;
		}
	}
	return count;
}

// Index of the first matching event, -1 when there is none
static int
find_event(const char* sys, const char* msg) {
	for (int i = 0; i < log.num_events; ++i) {
		const event_t* event = &log.events[i];
		if (strcmp(event->sys, sys) == 0 && strcmp(event->msg, msg) == 0) {
			return i;
		}
	}
	return -1;
}

static int
count_events(const char* sys, const char* msg) {
	int count = 0;
	for (int i = 0; i < log.num_events; ++i) {
		const event_t* event = &log.events[i];
		if (
			(sys == NULL || strcmp(event->sys, sys) == 0)
			&& (msg == NULL || strcmp(event->msg, msg) == 0)
		) {
			++count;
		}
	}
	return count;
}

// hit_sys1: basic_component, handles hit {{{

static void
hit_sys1_on_hit(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const hit_msg_t* hit = msg;
	record("hit_sys1", "hit", entity, hit->amount, 0, 0.0);
}

static void
hit_sys1_on_tick(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const tick_msg_t* tick = msg;
	record("hit_sys1", "tick", entity, tick->turn, 0, 0.0);
}

BENT_DEFINE_SYS(hit_sys1) = {
	.require = BENT_COMP_LIST(&basic_component),
	.handlers = BENT_MSG_HANDLERS(
		{ &hit_msg, hit_sys1_on_hit },
		{ &tick_msg, hit_sys1_on_tick }
	),
};

// }}}

// hit_sys2: basic_component2, handles hit and echo {{{

static void
hit_sys2_on_hit(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const hit_msg_t* hit = msg;
	record("hit_sys2", "hit", entity, hit->amount, 0, 0.0);
}

static void
hit_sys2_on_echo(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const echo_msg_t* echo = msg;
	record("hit_sys2", "echo", entity, 0, echo->depth, echo->value);
}

static void
hit_sys2_on_tick(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const tick_msg_t* tick = msg;
	record("hit_sys2", "tick", entity, tick->turn, 0, 0.0);
}

BENT_DEFINE_SYS(hit_sys2) = {
	.require = BENT_COMP_LIST(&basic_component2),
	.handlers = BENT_MSG_HANDLERS(
		{ &hit_msg, hit_sys2_on_hit },
		{ &echo_msg, hit_sys2_on_echo },
		{ &tick_msg, hit_sys2_on_tick }
	),
};

// }}}

// relay_sys: broadcasts from inside a handler {{{

static void
relay_on_tick(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const tick_msg_t* tick = msg;
	record("relay", "tick", entity, tick->turn, 0, 0.0);
	if (tick->turn == 1) {
		bent_broadcast(world, tick_msg, { .turn = 2 });
	}
}

BENT_DEFINE_SYS(relay_sys) = {
	.require = BENT_COMP_LIST(&basic_component),
	.handlers = BENT_MSG_HANDLERS(
		{ &tick_msg, relay_on_tick }
	),
};

// }}}

// chatty_sys: sends from inside its handlers {{{

typedef struct {
	// Number of echoes sent per hit, at least 1
	int fanout;
	// Remove basic_component2 from the entity after sending the echoes, then
	// send one more
	bool remove_comp2;
} chatty_sys_t;

// The value of the echo sent after the removal
#define ECHO_AFTER_REMOVAL -1.0

static void
chatty_on_hit(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	chatty_sys_t* sys = userdata;
	const hit_msg_t* hit = msg;
	record("chatty", "hit", entity, hit->amount, 0, 0.0);

	int fanout = sys->fanout > 0 ? sys->fanout : 1;
	for (int i = 0; i < fanout; ++i) {
		echo_msg_t echo = bent_msg(echo_msg){ .depth = 1, .value = hit->amount + i * 0.5 };
		bent_send(world, entity, echo_msg, echo);
	}
	// How many echoes were delivered by the time the sends returned
	record("chatty", "sent", entity, count_echoes(0), 0, 0.0);

	if (sys->remove_comp2) {
		bent_remove(world, entity, basic_component2);
		bent_send(world, entity, echo_msg, { .depth = 3, .value = ECHO_AFTER_REMOVAL });
	}
}

static void
chatty_on_echo(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const echo_msg_t* echo = msg;
	record("chatty", "echo", entity, 0, echo->depth, echo->value);
	if (echo->depth < 3) {
		bent_send(world, entity, echo_msg, { .depth = echo->depth + 1, .value = echo->value });
		// How many of the next depth were delivered by the time the send returned
		record("chatty", "sent", entity, count_echoes(echo->depth + 1), echo->depth, echo->value);
	}
}

BENT_DEFINE_SYS(chatty_sys) = {
	.size = sizeof(chatty_sys_t),
	.require = BENT_COMP_LIST(&chatty),
	.handlers = BENT_MSG_HANDLERS(
		{ &hit_msg, chatty_on_hit },
		{ &echo_msg, chatty_on_echo }
	),
};

// }}}

// loud_sys: sends from its add callback {{{

static void
loud_add(void* userdata, bent_world_t* world, bent_t entity) {
	record("loud", "add", entity, 0, 0, 0.0);
	bent_send(world, entity, hit_msg, { .source = entity, .amount = 7 });
	record("loud", "add_done", entity, 0, 0, 0.0);
}

static void
loud_on_hit(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const hit_msg_t* hit = msg;
	record("loud", "hit", entity, hit->amount, 0, 0.0);
}

BENT_DEFINE_SYS(loud_sys) = {
	.require = BENT_COMP_LIST(&loud),
	.add = loud_add,
	.handlers = BENT_MSG_HANDLERS(
		{ &hit_msg, loud_on_hit }
	),
};

// }}}

// grow_sys: changes the entity from inside a handler {{{

static void
grow_on_grow(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	record("grow", "begin", entity, 0, 0, 0.0);
	bent_add(world, entity, loud, NULL);
	record("grow", "end", entity, 0, 0, 0.0);
}

BENT_DEFINE_SYS(grow_sys) = {
	.require = BENT_COMP_LIST(&basic_component),
	.handlers = BENT_MSG_HANDLERS(
		{ &grow_msg, grow_on_grow }
	),
};

// }}}

// ask_sys: answers through the message, and asks from inside a handler {{{

static void
ask_on_ask(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	const ask_msg_t* ask = msg;
	*ask->answer = 42;
}

static void
ask_on_relay_ask(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	// On this stack frame: the answer has to be in before the send returns
	int answer = 0;
	bent_send(world, entity, ask_msg, { .answer = &answer });
	record("ask", "answer", entity, answer, 0, 0.0);
}

BENT_DEFINE_SYS(ask_sys) = {
	.require = BENT_COMP_LIST(&basic_component),
	.handlers = BENT_MSG_HANDLERS(
		{ &ask_msg, ask_on_ask },
		{ &relay_ask_msg, ask_on_relay_ask }
	),
};

// }}}

// reaper_sys: destroys the entity from inside a handler {{{

static void
reaper_on_reap(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	bent_destroy(world, entity);
	// Whether it is still there once the destruction returned
	record("reaper", "reaped", entity, bent_has(world, entity, basic_component), 0, 0.0);
}

BENT_DEFINE_SYS(reaper_sys) = {
	.require = BENT_COMP_LIST(&basic_component),
	.handlers = BENT_MSG_HANDLERS(
		{ &reap_msg, reaper_on_reap }
	),
};

// }}}

// twin_a_sys and twin_b_sys: both send from their add and remove callbacks {{{
// Whichever is registered first is notified first: in between, only one of
// them has been.

static void
twin_a_add(void* userdata, bent_world_t* world, bent_t entity) {
	record("twin_a", "add", entity, 0, 0, 0.0);
	bent_send(world, entity, twin_msg, { 0 });
}

static void
twin_a_remove(void* userdata, bent_world_t* world, bent_t entity) {
	record("twin_a", "remove", entity, 0, 0, 0.0);
	bent_send(world, entity, twin_msg, { 0 });
}

static void
twin_a_on_twin(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	record("twin_a", "twin", entity, 0, 0, 0.0);
}

BENT_DEFINE_SYS(twin_a_sys) = {
	.require = BENT_COMP_LIST(&twin),
	.add = twin_a_add,
	.remove = twin_a_remove,
	.handlers = BENT_MSG_HANDLERS(
		{ &twin_msg, twin_a_on_twin }
	),
};

static void
twin_b_add(void* userdata, bent_world_t* world, bent_t entity) {
	record("twin_b", "add", entity, 0, 0, 0.0);
	bent_send(world, entity, twin_msg, { 0 });
}

static void
twin_b_remove(void* userdata, bent_world_t* world, bent_t entity) {
	record("twin_b", "remove", entity, 0, 0, 0.0);
	bent_send(world, entity, twin_msg, { 0 });
}

static void
twin_b_on_twin(void* userdata, bent_world_t* world, bent_t entity, const void* msg) {
	record("twin_b", "twin", entity, 0, 0, 0.0);
}

BENT_DEFINE_SYS(twin_b_sys) = {
	.require = BENT_COMP_LIST(&twin),
	.add = twin_b_add,
	.remove = twin_b_remove,
	.handlers = BENT_MSG_HANDLERS(
		{ &twin_msg, twin_b_on_twin }
	),
};

// }}}

// seed_sys: from its add callback, tries to change its entity, by itself and
// through a handler {{{

typedef struct {
	void* added;
	bent_t sprout;
} seed_sys_t;

static void
seed_add(void* userdata, bent_world_t* world, bent_t entity) {
	seed_sys_t* sys = userdata;

	sys->added = bent_add(world, entity, basic_component2, NULL);
	sys->sprout = bent_create(world);
	// grow_sys adds a component from its handler, which runs in here
	bent_send(world, entity, grow_msg, { 0 });
}

BENT_DEFINE_SYS(seed_sys) = {
	.size = sizeof(seed_sys_t),
	.require = BENT_COMP_LIST(&seed),
	.add = seed_add,
};

// }}}

BTEST(message, delivered_to_matching_systems) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);

	// Matches nothing yet
	bent_send(world, ent, hit_msg, { .amount = 1 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 0);

	bent_add(world, ent, basic_component, NULL);
	bent_send(world, ent, hit_msg, { .source = ent, .amount = 2 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 1);
	BTEST_EXPECT(strcmp(log.events[0].sys, "hit_sys1") == 0);
	BTEST_EXPECT(strcmp(log.events[0].msg, "hit") == 0);
	BTEST_EXPECT(bent_equal(log.events[0].entity, ent));
	BTEST_EXPECT_EQUAL("%d", log.events[0].amount, 2);

	bent_add(world, ent, basic_component2, NULL);
	bent_send(world, ent, hit_msg, { .amount = 3 });
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys1", "hit"), 2);
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys2", "hit"), 1);
	BTEST_EXPECT_EQUAL("%d", log.num_events, 3);

	// A message nobody handles
	bent_send(world, ent, unused_msg, { .x = 1 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 3);

	// Only systems that handle the type are called, matching is not enough
	bent_send(world, ent, echo_msg, { .depth = 1 });
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys2", "echo"), 1);
	BTEST_EXPECT_EQUAL("%d", log.num_events, 4);

	bent_destroy(world, ent);
	bent_send(world, ent, hit_msg, { .amount = 4 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 4);
}

BTEST(message, value_form) {
	bent_world_t* world = fixture.world;

	bent_t a = bent_create(world);
	bent_t b = bent_create(world);
	bent_add(world, a, basic_component, NULL);
	bent_add(world, b, basic_component2, NULL);

	// The same message sent to both sides of a pair
	hit_msg_t hit = bent_msg(hit_msg){ .source = a, .amount = 9 };
	bent_send(world, a, hit_msg, hit);
	bent_send(world, b, hit_msg, hit);

	BTEST_EXPECT_EQUAL("%d", log.num_events, 2);
	BTEST_EXPECT(strcmp(log.events[0].sys, "hit_sys1") == 0);
	BTEST_EXPECT(bent_equal(log.events[0].entity, a));
	BTEST_EXPECT(strcmp(log.events[1].sys, "hit_sys2") == 0);
	BTEST_EXPECT(bent_equal(log.events[1].entity, b));
	BTEST_EXPECT_EQUAL("%d", log.events[1].amount, 9);
}

BTEST(message, nested_sends_are_delivered_at_once) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component2, NULL);
	bent_add(world, ent, chatty, NULL);

	// The hit: hit_sys2 and chatty_sys.
	// chatty_sys answers with an echo of depth 1 -> hit_sys2 and chatty_sys,
	// which sends depth 2, etc.
	bent_send(world, ent, hit_msg, { .amount = 4 });

	BTEST_EXPECT_EQUAL("%d", count_events(NULL, "hit"), 2);
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys2", "echo"), 3);
	BTEST_EXPECT_EQUAL("%d", count_events("chatty", "echo"), 3);

	// A send returns once everything that follows from it is delivered
	BTEST_EXPECT_EQUAL("%d", count_events("chatty", "sent"), 3);
	for (int i = 0; i < log.num_events; ++i) {
		const event_t* event = &log.events[i];
		if (strcmp(event->msg, "sent") != 0) { continue; }

		if (event->depth == 0) {
			// Sent from the hit: the whole chain
			BTEST_EXPECT_EQUAL("%d", event->amount, 6);
		} else {
			// Sent from an echo: the next depth, to both systems
			BTEST_EXPECT_EQUAL("%d", event->amount, 2);
		}
	}
	for (int i = 0; i < log.num_events; ++i) {
		const event_t* event = &log.events[i];
		if (strcmp(event->msg, "echo") != 0) { continue; }

		// Read from the sender's stack frame
		BTEST_EXPECT_EQUAL("%f", event->value, 4.0);
	}
}

BTEST(message, many_nested_sends) {
	bent_world_t* world = fixture.world;
	chatty_sys_t* chatty_data = bent_get_sys_data(world, chatty_sys);
	chatty_data->fanout = 100;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component2, NULL);
	bent_add(world, ent, chatty, NULL);

	bent_send(world, ent, hit_msg, { .amount = 1 });

	// 100 echoes per depth, 3 depths, 2 systems each
	BTEST_EXPECT_EQUAL("%d", count_events(NULL, "echo"), 100 * 3 * 2);

	// One chain after another, each done before the next is sent
	int num_echoes = 0;
	for (int i = 0; i < log.num_events; ++i) {
		const event_t* event = &log.events[i];
		if (strcmp(event->msg, "echo") != 0) { continue; }

		BTEST_EXPECT_EQUAL("%f", event->value, 1.0 + (num_echoes / 6) * 0.5);
		++num_echoes;
	}
}

BTEST(message, handler_decides_who_else_receives) {
	bent_world_t* world = fixture.world;
	chatty_sys_t* chatty_data = bent_get_sys_data(world, chatty_sys);
	chatty_data->remove_comp2 = true;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component2, NULL);
	bent_add(world, ent, chatty, NULL);

	bent_send(world, ent, hit_msg, { .amount = 1 });

	// The chain of echoes was sent before the removal: hit_sys2 received it.
	// The one sent after did not reach it: the removal was notified on the spot.
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys2", "echo"), 3);
	BTEST_EXPECT_EQUAL("%d", count_events("chatty", "echo"), 4);
	for (int i = 0; i < log.num_events; ++i) {
		const event_t* event = &log.events[i];
		if (strcmp(event->sys, "hit_sys2") != 0) { continue; }

		BTEST_EXPECT(event->value != ECHO_AFTER_REMOVAL);
	}

	// It received the hit itself if it comes before chatty_sys, and not at
	// all otherwise
	int chatty_hit = find_event("chatty", "hit");
	int hit_sys2_hit = find_event("hit_sys2", "hit");
	BTEST_EXPECT(hit_sys2_hit < chatty_hit);
	BTEST_EXPECT(!bent_has(world, ent, basic_component2));
}

BTEST(message, send_from_add_callback) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);
	bent_add(world, ent, loud, NULL);

	// The message went out before the add callback was over.
	// hit_sys1 has known the entity for long, loud_sys since this callback
	// started.
	BTEST_ASSERT_EQUAL("%d", log.num_events, 4);
	BTEST_EXPECT(strcmp(log.events[0].msg, "add") == 0);
	BTEST_EXPECT(strcmp(log.events[3].msg, "add_done") == 0);
	BTEST_EXPECT_EQUAL("%d", count_events("loud", "hit"), 1);
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys1", "hit"), 1);
	BTEST_EXPECT_EQUAL("%d", log.events[1].amount, 7);
	BTEST_EXPECT_EQUAL("%d", log.events[2].amount, 7);
}

BTEST(message, not_sent_before_add) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, twin, NULL);

	// Each twin sends from its add callback.
	// The first to be notified sends when the other is yet to be: only itself
	// receives. The second sends to both.
	int a_add = find_event("twin_a", "add");
	int b_add = find_event("twin_b", "add");
	const char* first = a_add < b_add ? "twin_a" : "twin_b";
	const char* second = a_add < b_add ? "twin_b" : "twin_a";
	BTEST_EXPECT_EQUAL("%d", count_events(first, "twin"), 2);
	BTEST_EXPECT_EQUAL("%d", count_events(second, "twin"), 1);
	BTEST_EXPECT(find_event(second, "twin") > find_event(second, "add"));
	BTEST_EXPECT_EQUAL("%d", log.num_events, 5);

	// From ordinary code, both have been notified
	bent_send(world, ent, twin_msg, { 0 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 7);
}

BTEST(message, not_sent_after_remove) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, twin, NULL);
	memset(&log, 0, sizeof(log));

	bent_remove(world, ent, twin);

	// Each twin sends from its remove callback, which has not returned: it
	// receives what it sends.
	// The first to be notified sends when the other is yet to be: the other
	// receives too. The second sends when the first is done: it does not.
	int a_remove = find_event("twin_a", "remove");
	int b_remove = find_event("twin_b", "remove");
	const char* first = a_remove < b_remove ? "twin_a" : "twin_b";
	const char* second = a_remove < b_remove ? "twin_b" : "twin_a";
	BTEST_EXPECT_EQUAL("%d", count_events(first, "twin"), 1);
	BTEST_EXPECT_EQUAL("%d", count_events(second, "twin"), 2);
	BTEST_EXPECT(find_event(first, "twin") < find_event(second, "remove"));
	BTEST_EXPECT(find_event(second, "twin") < find_event(second, "remove"));
	BTEST_EXPECT_EQUAL("%d", log.num_events, 5);

	bent_send(world, ent, twin_msg, { 0 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 5);
}

BTEST(message, handler_changes_from_a_callback_are_ignored) {
	bent_world_t* world = fixture.world;
	seed_sys_t* seed_data = bent_get_sys_data(world, seed_sys);

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);
	int num_ignored = bent_test_num_ignored;
	bent_add(world, ent, seed, NULL);

	// Neither the add callback nor the handler it reached changed the entity
	BTEST_EXPECT(seed_data->added == NULL);
	BTEST_EXPECT(!bent_has(world, ent, basic_component2));
	BTEST_EXPECT(!bent_has(world, ent, loud));
	BTEST_EXPECT_EQUAL("%d", bent_test_num_ignored - num_ignored, 2);
	// A new entity is another matter
	BTEST_EXPECT(bent_is_active(world, seed_data->sprout));
	// The handler did run
	BTEST_EXPECT(find_event("grow", "begin") >= 0);
	BTEST_EXPECT_EQUAL("%d", count_events("loud", "add"), 0);

	// The same handler reached from ordinary code goes through
	bent_send(world, ent, grow_msg, { 0 });
	BTEST_EXPECT(bent_has(world, ent, loud));
	BTEST_EXPECT_EQUAL("%d", count_events("loud", "add"), 1);
	BTEST_EXPECT_EQUAL("%d", bent_test_num_ignored - num_ignored, 2);
}

BTEST(message, handler_changes_are_notified_at_once) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);

	bent_send(world, ent, grow_msg, { 0 });

	// loud_sys was notified of the component from inside the handler
	int begin = find_event("grow", "begin");
	int end = find_event("grow", "end");
	int add = find_event("loud", "add");
	int add_done = find_event("loud", "add_done");
	BTEST_EXPECT(begin >= 0 && end >= 0 && add >= 0 && add_done >= 0);
	BTEST_EXPECT(begin < add);
	BTEST_EXPECT(add_done < end);
	BTEST_EXPECT_EQUAL("%d", end, log.num_events - 1);
}

BTEST(message, answered_through_the_message) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);

	int answer = 0;
	bent_send(world, ent, ask_msg, { .answer = &answer });
	BTEST_EXPECT_EQUAL("%d", answer, 42);

	// The same from inside a handler
	bent_send(world, ent, relay_ask_msg, { 0 });
	BTEST_ASSERT_EQUAL("%d", count_events("ask", "answer"), 1);
	BTEST_EXPECT_EQUAL("%d", log.events[find_event("ask", "answer")].amount, 42);
}

BTEST(message, destroy_from_a_handler) {
	bent_world_t* world = fixture.world;

	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);

	bent_send(world, ent, reap_msg, { 0 });

	// Gone by the time bent_destroy returned to the handler
	BTEST_ASSERT_EQUAL("%d", count_events("reaper", "reaped"), 1);
	BTEST_EXPECT_EQUAL("%d", log.events[find_event("reaper", "reaped")].amount, 0);
	BTEST_EXPECT(!bent_is_active(world, ent));
}

BTEST(message, not_delivered_while_loading) {
	bent_world_t* world = fixture.world;

	bent_begin_load(world);
	bent_t ent = { .index = 0, .gen = 1 };
	BTEST_EXPECT(bent_reserve(world, ent));
	bent_restore(world, ent, basic_component);

	bent_send(world, ent, hit_msg, { .amount = 1 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 0);

	bent_end_load(world);
	bent_send(world, ent, hit_msg, { .amount = 1 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 1);
}

BTEST(message, no_handlers) {
	bent_world_t* world = fixture.world;

	// double_match_system has no handlers and must be skipped
	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);
	bent_add(world, ent, basic_component2, NULL);
	BTEST_EXPECT(bent_match(world, double_match_system, ent));

	bent_send(world, ent, unused_msg, { .x = 1 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 0);
}

BTEST(message, broadcast_reaches_every_handler) {
	bent_world_t* world = fixture.world;

	// No entity exists, matching is not involved
	bent_broadcast(world, tick_msg, { .turn = 5 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 3);
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys1", "tick"), 1);
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys2", "tick"), 1);
	BTEST_EXPECT_EQUAL("%d", count_events("relay", "tick"), 1);
	// In registration order, with an invalid entity
	BTEST_EXPECT(strcmp(log.events[0].sys, "hit_sys1") == 0);
	BTEST_EXPECT(strcmp(log.events[1].sys, "hit_sys2") == 0);
	BTEST_EXPECT(strcmp(log.events[2].sys, "relay") == 0);
	for (int i = 0; i < log.num_events; ++i) {
		BTEST_EXPECT(bent_is_invalid(log.events[i].entity));
		BTEST_EXPECT_EQUAL("%d", log.events[i].amount, 5);
	}

	// Only systems that handle the type are called
	bent_broadcast(world, unused_msg, { .x = 1 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 3);

	// The value form
	tick_msg_t tick = bent_msg(tick_msg){ .turn = 6 };
	bent_broadcast(world, tick_msg, tick);
	BTEST_EXPECT_EQUAL("%d", log.num_events, 6);
	BTEST_EXPECT_EQUAL("%d", log.events[log.num_events - 1].amount, 6);
}

BTEST(message, broadcast_ignores_matching) {
	bent_world_t* world = fixture.world;

	// Entities that match some handlers' systems and not others change nothing
	bent_t ent = bent_create(world);
	bent_add(world, ent, basic_component, NULL);
	bent_broadcast(world, tick_msg, { .turn = 5 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 3);
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys2", "tick"), 1);
	BTEST_EXPECT(bent_is_invalid(log.events[0].entity));

	// And a send to the entity still matches as usual: hit_sys1 and relay
	bent_send(world, ent, tick_msg, { .turn = 7 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 5);
	BTEST_EXPECT_EQUAL("%d", count_events("hit_sys2", "tick"), 1);
	BTEST_EXPECT(bent_equal(log.events[log.num_events - 1].entity, ent));
}

BTEST(message, nested_broadcast_is_delivered_at_once) {
	bent_world_t* world = fixture.world;

	// Turn 1 goes to the three handlers, the relay broadcasts turn 2 from
	// inside its handler: all three receive it before the relay's handler is
	// over, whoever is yet to receive turn 1
	bent_broadcast(world, tick_msg, { .turn = 1 });
	BTEST_ASSERT_EQUAL("%d", log.num_events, 6);
	int relay = find_event("relay", "tick");
	BTEST_EXPECT_EQUAL("%d", log.events[relay].amount, 1);
	for (int i = 1; i <= 3; ++i) {
		BTEST_EXPECT_EQUAL("%d", log.events[relay + i].amount, 2);
	}
	BTEST_EXPECT_EQUAL("%d", count_events("relay", "tick"), 2);
}

BTEST(message, broadcast_not_delivered_while_loading) {
	bent_world_t* world = fixture.world;

	bent_begin_load(world);
	bent_broadcast(world, tick_msg, { .turn = 4 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 0);
	bent_end_load(world);

	bent_broadcast(world, tick_msg, { .turn = 4 });
	BTEST_EXPECT_EQUAL("%d", log.num_events, 3);
}
