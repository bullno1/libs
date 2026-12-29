// vim: set foldmethod=marker foldlevel=0:
#ifndef BENTITY_H
#define BENTITY_H

/**
 * @file
 * @brief Entity component system with automatic registration and hot reloading suppport.
 *
 * Components and systems are automatically registered with the help of @ref autolist.h.
 * When a hot reload solution such as [remodule](https://github.com/bullno1/remodule),
 * is used changes to component or system definitions will be detected and the
 * system will be updated automatically.
 *
 * @remarks Not all properites can be hot-reloaded.
 *     They will be clearly marked as such in the following sections.
 *
 * ## Queries
 *
 * A @ref bent_query "query" is the list of every live entity that has all of
 * some components and none of some others, kept up to date by the world.
 *
 * Use @ref BENT_FOREACH_MATCH to walk the matching entities without
 * registering a system.
 *
 * ## Prefabs
 *
 * A @ref BENT_PREFAB is a list of components with their initializers.
 * @ref bent_create_from creates an entity from a prefab in one go: systems
 * are notified once, after every component is added. Their
 * @ref bent_sys_def_t::add "add" callbacks see the complete entity.
 * A prefab kept at file scope can be created from repeatedly.
 * @ref bent_add_from applies a prefab to an existing entity.
 *
 * Example:
 * @snippet samples/bent.c bent_create_from
 *
 * ## Serialization
 *
 * The library does not pick a format.
 * It exposes helpers so the host can use any serialization method:
 *
 * - @ref bent_handles and @ref bent_load_handles save and restore the entity
 *   handles, so a @ref bent_t stored inside a component is valid again after
 *   a load.
 * - @ref BENT_FOREACH_SAVED_COMP, @ref BENT_FOREACH_WITH and
 *   @ref bent_count_with enumerate what to write.
 * - @ref bent_begin_load, @ref bent_reserve, @ref bent_restore and
 *   @ref bent_end_load rebuild a world.
 *   Systems are not notified until @ref bent_end_load, so their callbacks only
 *   ever see complete entities.
 *
 * Each component type declares how it takes part through
 * @ref bent_comp_def_t::serialize or @ref BENT_COMP_TRANSIENT.
 * A component with data that declares nothing is a mistake and
 * @ref bent_unserializable_comp reports it.
 * A tag component is saved by presence alone.
 *
 * ## Messages
 *
 * A message is a plain struct sent to an entity.
 * It is delivered immediately to every system that has a
 * @ref bent_sys_def_t::handlers "handler" for it and
 * @ref bent_match "matches" the entity.
 * The sender does not know who is interested.
 *
 * @ref BENT_MSG declares a message type, @ref bent_msg constructs one and
 * @ref bent_send delivers it.
 * @ref bent_broadcast delivers a message that is about no entity in
 * particular to every system that handles it.
 *
 * A system would only receive a message about an entity after its
 * @ref bent_sys_def_t::add "add" callback and before its
 * @ref bent_sys_def_t::remove "remove" callback fot the same entity.
 *
 * Example:
 * @snippet samples/bent.c BENT_MSG
 */

#include "autolist.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <limits.h>
#include <string.h>

// Customization {{{

#ifndef BENT_API
#define BENT_API
#endif

/*! Customizable index type */
#ifndef BENT_INDEX_TYPE
#define BENT_INDEX_TYPE uint32_t
#endif

/*! Customizable bitmask type */
#ifndef BENT_MASK_TYPE
#define BENT_MASK_TYPE uint32_t
#endif

/*! Customizable log function */
#ifndef BENT_LOG
#define BENT_LOG(...)
#endif

/*! Customizable log function for a call that was ignored. Defaults to BENT_LOG */
#ifndef BENT_WARN
#define BENT_WARN BENT_LOG
#endif

/*! Customizable assert function */
#ifndef BENT_ASSERT
#include <assert.h>
#define BENT_ASSERT assert
#endif

/**
 * Maximum number of component types.
 *
 * This must be defined at compile-time and is **not** hot reloadable.
 */
#ifndef BENT_MAX_NUM_COMPONENT_TYPES
#define BENT_MAX_NUM_COMPONENT_TYPES 32
#endif

/**
 * How deep @ref BENT_PREFAB_BASE may nest.
 *
 * A prefab that includes itself, directly or through another, is caught by
 * an assertion at this depth instead of running forever.
 */
#ifndef BENT_PREFAB_MAX_DEPTH
#define BENT_PREFAB_MAX_DEPTH 16
#endif

/**
 * Type of the context passed to serialization callbacks.
 *
 * The library never touches it.
 * Set it to the serialization library's context type, e.g: `bsv_ctx_t`, so
 * that callbacks do not need a cast.
 */
#ifndef BENT_SERIALIZE_CTX
#define BENT_SERIALIZE_CTX void
#endif

// }}}

// Core {{{

/*! An invalid handle */
#define BENT_INVALID ((bent_t){ 0 })

/*! Handle to an entity world */
typedef struct bent_world_s bent_world_t;

/*! Index type used in the library */
typedef BENT_INDEX_TYPE bent_index_t;

/*! Bitmask type used in the library */
typedef BENT_MASK_TYPE bent_mask_t;

/**
 * Entity handle
 *
 * Each handle has a generation counter so using a stale handle belonging to
 * a destroyed entity is safe.
 *
 * An entity handle can also be zero-initialized.
 * In which case, it will be considered stale.
 *
 * Handles survive a save and load unchanged.
 *
 * Functions will behave in a sensible way when given a stale handle:
 *
 * * (Redundant) destruction of the entity as well as addition or removal of components become noop.
 * * The destroyed entity is considered to contain no components.
 * * Data retrieval just return `NULL`.
 * * The destroyed entity will never @ref bent_match "match" any system,
 *   even those without any @ref bent_sys_def_t::require "requirements".
 */
typedef struct {
	/// @cond INTERNAL
	bent_index_t index;
	bent_index_t gen;
	/// @endcond
} bent_t;

// }}}

// Component and system declaration {{{

// Serialization types {{{

/*! Serialization context, see @ref BENT_SERIALIZE_CTX */
typedef BENT_SERIALIZE_CTX bent_serialize_ctx_t;

/**
 * Serialization callback for a component or a system.
 *
 * Called in both directions, the direction is known to the context.
 * On read, `data` is zeroed storage and this callback is the constructor:
 * @ref bent_comp_def_t::init is not called.
 *
 * @param ctx the context the host's serializer passes along
 * @param data the component's or system's data
 * @return whether serialization succeeded
 */
typedef bool (*bent_serialize_fn_t)(bent_serialize_ctx_t* ctx, void* data);

// }}}

// Messaging types {{{

/**
 * Registration of a message type.
 *
 * Its address is the identity of the message type.
 *
 * @see BENT_MSG
 */
typedef struct {
	/*! Name of the message type */
	const char* name;
} bent_msg_reg_t;

/**
 * Message handler.
 *
 * @param userdata system's data
 * @param world the world this system belongs to
 * @param entity the matching entity the message was sent to, or an invalid
 *     handle for a @ref bent_broadcast
 * @param msg the message, cast it to the message's struct type
 *
 * @see bent_send
 * @see bent_broadcast
 */
typedef void (*bent_msg_fn_t)(
	void* userdata,
	bent_world_t* world,
	bent_t entity,
	const void* msg
);

/**
 * An entry in a system's message handler list.
 *
 * @see BENT_MSG_HANDLERS
 */
typedef struct {
	/*! The message type's registration */
	bent_msg_reg_t* msg;
	/*! The handler */
	bent_msg_fn_t fn;
} bent_msg_handler_t;

// }}}

// Query types {{{

/**
 * Handle to a query, see @ref bent_query.
 *
 * A zero-initialized handle is the empty query: it matches nothing.
 * Handles are owned by the world and stay valid for its lifetime, across
 * hot reloads.
 */
typedef struct {
	/// @cond INTERNAL
	bent_index_t id;
	/// @endcond
} bent_query_t;

// }}}

// Declaration types {{{

/**
 * Component behaviour flags.
 *
 * @see bent_comp_def_t::flags
 */
typedef enum {
	/**
	 * Data is neither saved nor restored.
	 */
	BENT_COMP_TRANSIENT = 1 << 0,
} bent_comp_flags_t;

/**
 * Component type definition.
 *
 * @see BENT_DEFINE_COMP
 */
typedef struct {
	/**
	 * Size of the data for this component.
	 *
	 * If not specified it will be treated as 0.
	 * In which case, no extra storage is allocated.
	 * This component can be used purely for "tagging".
	 *
	 * @remarks This property is **not** hot reloadable.
	 */
	size_t size;

	/**
	 * Optional initialization callback for this component.
	 *
	 * If this is omitted, the default behavior is as follow:
	 *
	 * * If `arg` is `NULL`, the component's data will be zero-ed.
	 * * If `arg` is not `NULL`, `arg` will be `memcpy`-ed into the component.
	 *
	 * The entity this component is added to cannot be modified inside this
	 * callback, see @ref bent_sys_def_t::add.
	 *
	 * @param world the world for this component
	 * @param comp the component data
	 * @param arg the argument passed to @ref bent_add
	 */
	void (*init)(bent_world_t* world, void* comp, void* arg);

	/**
	 * Optional initialization callback for this component.
	 *
	 * If this is omitted, nothing will be done upon destruction.
	 * Take note that the component's storage memory is owned by the library and
	 * it can be recycled.
	 *
	 * The entity this component belongs to cannot be modified inside this
	 * callback, see @ref bent_sys_def_t::add.
	 */
	void (*cleanup)(bent_world_t* world, void* comp);

	/**
	 * Component behaviour flags.
	 *
	 * A bitwise OR of values from @ref bent_comp_flags_t.
	 */
	uint32_t flags;

	/**
	 * Optional serialization callback.
	 *
	 * A component with data must have exactly one of this or
	 * @ref BENT_COMP_TRANSIENT, see bent_comp_save_mode().
	 */
	bent_serialize_fn_t serialize;

	/**
	 * The name the component type was defined with.
	 *
	 * It is `NULL` until a world has been initialized.
	 */
	const char* name;
} bent_comp_def_t;

/**
 * A handle to a component's registration.
 *
 * @see BENT_DECLARE_COMP
 */
typedef struct {
	/*! Reference to the corresponding component definition */
	const bent_comp_def_t* def;

#ifndef DOXYGEN
	bent_index_t id;
#endif
} bent_comp_reg_t;

/**
 * System behavior flags.
 *
 * @see bent_sys_def_t::flags.
 */
typedef enum {
	/**
	 * Whether this system's @ref bent_sys_def_t::init callback can be called
	 * on reload.
	 */
	BENT_SYS_ALLOW_REINIT      = 1 << 0,

	/**
	 * When set, this system will not keep an internal entity list.
	 *
	 * No @ref bent_query "query" is created for it.
	 * @ref bent_sys_query returns the empty query and so does the `query`
	 * argument of @ref bent_sys_def_t::update.
	 */
	BENT_SYS_NO_ENTITY_LIST    = 1 << 1,
} bent_sys_flags_t;

/**
 * System definition.
 *
 * @see BENT_DEFINE_SYS
 */
typedef struct {
	/**
	 * Size of the data for this system.
	 *
	 * If not specified it will be treated as 0.
	 * In which case, no extra storage is allocated.
	 *
	 * @remarks This property is **not** hot reloadable.
	 */
	size_t size;

	/**
	 * The update mask for this system.
	 *
	 * Defaults to 0.
	 * In which case, @ref bent_run will never invoke this system's @ref bent_sys_def_t::update.
	 *
	 * @see bent_run
	 */
	bent_mask_t update_mask;

	/**
	 * Null-terminated list of required components.
	 *
	 * Defaults to an empty list which will match all entities.
	 *
	 * An entity must have all of the listed components to be processed by this system.
	 *
	 * @see BENT_COMP_LIST
	 *
	 * @remarks If both this and @ref bent_sys_def_t::exclude are `NULL`, this system
	 * will not match any entities.
	 */
	bent_comp_reg_t** require;

	/**
	 * Null-terminated list of required components.
	 *
	 * Defaults to an empty list which will match all entities.
	 *
	 * An entity must have none of the listed components to be processed by this system.
	 *
	 * @see BENT_COMP_LIST
	 *
	 * @remarks If both this and @ref bent_sys_def_t::require are `NULL`, this system
	 * will not match any entities.
	 */
	bent_comp_reg_t** exclude;

	/**
	 * System behaviour flags.
	 *
	 * A bitwise OR of values from @ref bent_sys_flags_t.
	 */
	uint32_t flags;

	/**
	 * Optional initialization callback.
	 *
	 * This may be called multiple times if @ref bent_sys_def_t::flags contains @ref BENT_SYS_ALLOW_REINIT.
	 *
	 * @param userdata pointer to a data buffer with the size given in @ref bent_sys_def_t::size
	 * @param world the world this system belongs to
	 *
	 * @see bent_init
	 */
	void (*init)(void* userdata, bent_world_t* world);

	/**
	 * Optional post-initialization callback.
	 *
	 * Unlike bent_sys_def_t::init, this will always be called after every system has finished initialization.
	 * This allows a dependent system to make queries to another system.
	 * The @ref BENT_SYS_ALLOW_REINIT flag has no effect.
	 *
	 * @param userdata pointer to a data buffer with the size given in @ref bent_sys_def_t::size
	 * @param world the world this system belongs to
	 *
	 * @see bent_init
	 */
	void (*post_init)(void* userdata, bent_world_t* world);

	/**
	 * Optional cleanup callback.
	 *
	 * @param userdata pointer to a data buffer with the size given in @ref bent_sys_def_t::size
	 * @param world the world this system belongs to
	 *
	 * @see bent_cleanup
	 */
	void (*cleanup)(void* userdata, bent_world_t* world);

	/**
	 * Optional addition callback.
	 *
	 * This will be called when an entity matches the criteria given in
	 * @ref bent_sys_def_t::require and @ref bent_sys_def_t::exclude.
	 *
	 * The entity cannot be modified inside this callback.
	 * @ref bent_add, @ref bent_add_from and @ref bent_remove all become no-op
	 * and log a warning with @ref BENT_WARN.
	 *
	 * After a hot reload that changed the matching criteria, this is called for
	 * every existing entity that now matches.
	 * During this period, the entire world is frozen: @ref bent_create,
	 * @ref bent_create_from and @ref bent_reserve all become no-op regardless
	 * of which entity they target.
	 *
	 * @param userdata system's data
	 * @param world the world this system belongs to
	 * @param entity id of the matching entity
	 *
	 * @see bent_add
	 * @see bent_remove
	 */
	void (*add)(void* userdata, bent_world_t* world, bent_t entity);

	/**
	 * Optional removal callback.
	 *
	 * This will be called when an entity no longer matches the criteria given in
	 * @ref bent_sys_def_t::require and @ref bent_sys_def_t::exclude or when
	 * a matching entity is destroyed.
	 *
	 * A removed component is still visible at this point: @ref bent_has returns
	 * true and @ref bent_get returns its data.
	 *
	 * The entity cannot be changed inside this callback, see
	 * @ref bent_sys_def_t::add.
	 *
	 * @param userdata system's data
	 * @param world the world this system belongs to
	 * @param entity id of the matching entity
	 *
	 * @see bent_add
	 * @see bent_remove
	 * @see bent_destroy
	 */
	void (*remove)(void* userdata, bent_world_t* world, bent_t entity);

	/**
	 * Optional update callback.
	 *
	 * This will be called by @ref bent_run when a matching update mask is provided.
	 *
	 * @param userdata system's data
	 * @param world the world this system belongs to
	 * @param update_mask the value passed to @ref bent_run
	 * @param query the matching entities, see @ref BENT_FOREACH_QUERY.
	 *     The empty query with @ref BENT_SYS_NO_ENTITY_LIST.
	 *
	 * @see bent_run
	 */
	void (*update)(
		void* userdata,
		bent_world_t* world,
		bent_mask_t update_mask,
		bent_query_t query
	);

	/**
	 * Optional serialization callback for the system's data.
	 *
	 * Unlike components, a system without one is simply not saved: its data
	 * is assumed to be derived and rebuilt in @ref bent_sys_def_t::init.
	 */
	bent_serialize_fn_t serialize;

	/**
	 * Optional null-terminated list of message handlers.
	 *
	 * When a message is sent to an entity that this system @ref bent_match "matches",
	 * the corresponding handler will be called.
	 * This only happens if the system is aware of the entity:
	 * after its @ref bent_sys_def_t::add starts and before its @ref bent_sys_def_t::remove
	 * returns for the same entity.
	 *
	 * @see BENT_MSG_HANDLERS
	 * @see bent_send
	 */
	bent_msg_handler_t* handlers;
} bent_sys_def_t;

/**
 * A handle to a system's registration.
 *
 * All members should be considered opaque.
 */
typedef struct {
	/*! Reference to the corresponding system definition */
	const bent_sys_def_t* def;

#ifndef DOXYGEN
	bent_index_t id;
#endif
} bent_sys_reg_t;

// }}}

// Basic declaration macros {{{

/**
 * Forward-declare a component type.
 *
 * This should be used in a header file.
 * It will declare a variable of type @ref bent_comp_reg_t.
 *
 * @param NAME name of the component type
 */
#define BENT_DECLARE_COMP(NAME) \
	extern bent_comp_reg_t NAME;

/**
 * Define a component type
 *
 * This must be followed with an initializer list for the type @ref bent_comp_def_t.
 *
 * @param NAME name of the component type
 *
 * Example:
 *
 * @snippet samples/bent.c BENT_DEFINE_COMP
 *
 * @hideinitializer
 */
#define BENT_DEFINE_COMP(NAME) \
	extern bent_comp_def_t BENT__COMP_DEF_NAME(NAME); \
	bent_comp_reg_t NAME = { .def = &BENT__COMP_DEF_NAME(NAME) }; \
	AUTOLIST_ADD_ENTRY(bent__components, NAME, NAME) \
	bent_comp_def_t BENT__COMP_DEF_NAME(NAME)

/**
 * Forward-declare a system.
 *
 * This should be used in a header file.
 * It will declare a variable of type @ref bent_sys_reg_t.
 *
 * @param NAME name of the system
 */
#define BENT_DECLARE_SYS(NAME) \
	extern bent_sys_reg_t NAME;

/**
 * Define a system.
 *
 * This must be followed with an initializer list for the type @ref bent_sys_def_t.
 *
 * @param NAME name of the system
 *
 * Example:
 * @snippet samples/bent.c BENT_DEFINE_SYS
 *
 * @hideinitializer
 */
#define BENT_DEFINE_SYS(NAME) \
	extern bent_sys_def_t BENT__SYS_DEF_NAME(NAME); \
	bent_sys_reg_t NAME = { .def = &BENT__SYS_DEF_NAME(NAME) }; \
	AUTOLIST_ADD_ENTRY(bent__systems, NAME, NAME) \
	bent_sys_def_t BENT__SYS_DEF_NAME(NAME)

/**
 * Helper for a null-terminated component list.
 *
 * To be used inside a @ref bent_sys_def_t.
 */
#define BENT_COMP_LIST(...) (bent_comp_reg_t*[]){ __VA_ARGS__, 0 }

/**
 * Helper for a null-terminated message handler list.
 *
 * To be used inside a @ref bent_sys_def_t.
 * Each entry is a `{ &message, handler }` pair, see @ref bent_msg_handler_t.
 */
#define BENT_MSG_HANDLERS(...) (bent_msg_handler_t[]){ __VA_ARGS__, { 0 } }

// }}}

// Helper macros {{{

// Dual use {{{

#ifndef BENT_DEFINE_COMPONENTS

/**
 * Dual use helper for a POD component.
 *
 * In a header file, it will forward-declare the component and define inline
 * helpers.
 *
 * In a single source file, define `BENT_DEFINE_COMPONENTS` and include this
 * header to implement the component registration.
 *
 * `ACCESS` selects the typed helpers the header defines:
 *
 * | `ACCESS` | `bent_add_<NAME>` and `bent_get_<NAME>` return            |
 * |----------|-----------------------------------------------------------|
 * | `RW`     | `TYPE*`                                                   |
 * | `RO`     | `const TYPE*`                                             |
 *
 * `RO` is for a component that only one system may write to.
 * The owning system defines `bent_get_mut_<NAME>` in its own source file with
 * @ref BENT_DEFINE_COMP_MUT_GETTER, so no other unit can obtain a mutable
 * pointer through the typed helpers.
 * This is only a compile-time convention: @ref bent_get still returns `void*`.
 *
 * `SAVE` selects how the component takes part in a save, as reported by
 * @ref bent_comp_save_mode.
 *
 * | `SAVE`           | Effect                                               |
 * |------------------|------------------------------------------------------|
 * | `UNSERIALIZABLE` | No choice is made, saving fails                      |
 * | `TRANSIENT`      | @ref BENT_COMP_TRANSIENT                             |
 * | `SERIALIZED`     | The host implements `bent_serialize_NAME`, see below |
 *
 * With `SERIALIZED`, the header declares
 * `bool bent_serialize_NAME(bent_serialize_ctx_t* ctx, TYPE* comp)` and the
 * defining unit wires it to @ref bent_comp_def_t::serialize.
 * The host implements it in any source file, with external linkage, using
 * @ref BENT_SERIALIZER as the function head.
 *
 * Both `ACCESS` and `SAVE` are bare tokens and are never macro-expanded.
 *
 * Example:
 *
 * @snippet samples/bent_pod/components.h BENT_POD_COMP_EX
 *
 * And the serialization callback, in any source file:
 *
 * @snippet samples/bent_pod/main.c BENT_SERIALIZER
 *
 * A read-only component:
 *
 * @snippet samples/bent_pod/components.h BENT_POD_COMP_EX_RO
 *
 * And in its owning system's source file:
 *
 * @snippet samples/bent_pod/movement.c BENT_DEFINE_COMP_MUT_GETTER
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 * @param ACCESS `RW` or `RO`
 * @param SAVE `UNSERIALIZABLE`, `TRANSIENT` or `SERIALIZED`
 *
 * @see BENT_POD_COMP
 */
#define BENT_POD_COMP_EX(NAME, TYPE, ACCESS, SAVE) \
	typedef TYPE bent__comp_type_##NAME; \
	BENT_DECLARE_COMP(NAME) \
	BENT__COMP_ACCESS_##ACCESS(NAME, TYPE, TYPE) \
	BENT__COMP_SAVE_DECL_##SAVE(NAME, TYPE)

/**
 * Dual use helper for a component with a custom initializer.
 *
 * This is similar to @ref BENT_POD_COMP_EX but a custom initializer is required.
 *
 * In a header file, it will forward-declare the component and define inline
 * helpers.
 *
 * In a single source file, define `BENT_DEFINE_COMPONENTS` and include this
 * header to implement the component registration.
 *
 * To implement the initializer, use @ref BENT_INITIALIZER as the function head.
 *
 * Example:
 *
 * @code{.c}
 * // In a header file
 * typedef struct { int current, max; } health_t;
 *
 * BENT_CUSTOM_COMP_EX(health, health_t, health_t, RO, TRANSIENT)
 *
 * // In any source file
 * BENT_INITIALIZER(health) {
 *     *comp = (health_t){ 0 };
 *     if (arg != NULL) {
 *         // In the argument, `current` is an offset from `max`
 *         comp->max = arg->max;
 *         comp->current = arg->max + arg->current;
 *     }
 * }
 *
 * // Starts at 10 out of 10
 * bent_add_health(world, entity, &(health_t){ .max = 10 });
 * @endcode
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 * @param ARG_TYPE type of the initializer's argument
 * @param ACCESS `RW` or `RO`
 * @param SAVE `UNSERIALIZABLE`, `TRANSIENT` or `SERIALIZED`
 *
 * @see BENT_CUSTOM_COMP
 * @see BENT_TRANSIENT_CUSTOM_COMP
 * @see BENT_INITIALIZER
 */
#define BENT_CUSTOM_COMP_EX(NAME, TYPE, ARG_TYPE, ACCESS, SAVE) \
	typedef TYPE bent__comp_type_##NAME; \
	BENT_DECLARE_COMP(NAME) \
	BENT__COMP_ACCESS_##ACCESS(NAME, TYPE, ARG_TYPE) \
	BENT_INITIALIZER(NAME); \
	BENT__COMP_SAVE_DECL_##SAVE(NAME, TYPE)

/**
 * Dual use helper for tag component.
 *
 * In a header file, it will forward-declare the component and define inline
 * helpers.
 *
 * In a single source file, define `BENT_DEFINE_COMPONENTS` and include this
 * header to implement the component registration.
 */
#define BENT_TAG_COMP(NAME) \
	BENT_DECLARE_COMP(NAME) \
	BENT_DEFINE_TAG_COMP_ADDER(NAME)

#else

#define BENT_POD_COMP_EX(NAME, TYPE, ACCESS, SAVE) \
	typedef TYPE bent__comp_type_##NAME; \
	BENT_DECLARE_COMP(NAME) \
	BENT__COMP_ACCESS_##ACCESS(NAME, TYPE, TYPE) \
	BENT__COMP_SAVE_DECL_##SAVE(NAME, TYPE) \
	BENT__COMP_SAVE_DEF_##SAVE(NAME, TYPE) \
	BENT_DEFINE_COMP(NAME) = { \
		.size = sizeof(TYPE), \
		BENT__COMP_SAVE_INIT_##SAVE(NAME, TYPE) \
	};

#define BENT_CUSTOM_COMP_EX(NAME, TYPE, ARG_TYPE, ACCESS, SAVE) \
	typedef TYPE bent__comp_type_##NAME; \
	BENT_DECLARE_COMP(NAME) \
	BENT__COMP_ACCESS_##ACCESS(NAME, TYPE, ARG_TYPE) \
	BENT_INITIALIZER(NAME); \
	static void bent__init_thunk_##NAME(bent_world_t* world, void* comp, void* arg) { \
		bent_init_##NAME(world, comp, arg); \
	} \
	BENT__COMP_SAVE_DECL_##SAVE(NAME, TYPE) \
	BENT__COMP_SAVE_DEF_##SAVE(NAME, TYPE) \
	BENT_DEFINE_COMP(NAME) = { \
		.size = sizeof(TYPE), \
		.init = bent__init_thunk_##NAME, \
		BENT__COMP_SAVE_INIT_##SAVE(NAME, TYPE) \
	};

#define BENT_TAG_COMP(NAME) BENT_DEFINE_TAG_COMP(NAME)

#endif

/**
 * Dual use helper for a mutable POD component that made no save choice.
 *
 * Same as `BENT_POD_COMP_EX(NAME, TYPE, RW, UNSERIALIZABLE)`.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 *
 * @see BENT_POD_COMP_EX
 */
#define BENT_POD_COMP(NAME, TYPE) BENT_POD_COMP_EX(NAME, TYPE, RW, UNSERIALIZABLE)

/// Same as `BENT_POD_COMP_EX(NAME, TYPE, RW, TRANSIENT)`
#define BENT_TRANSIENT_POD_COMP(NAME, TYPE) BENT_POD_COMP_EX(NAME, TYPE, RW, TRANSIENT)

/**
 * Dual use helper for a mutable component with a custom initializer that
 * made no save choice.
 *
 * Same as `BENT_CUSTOM_COMP_EX(NAME, TYPE, ARG_TYPE, RW, UNSERIALIZABLE)`.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 * @param ARG_TYPE type of the initializer's argument
 *
 * @see BENT_CUSTOM_COMP_EX
 */
#define BENT_CUSTOM_COMP(NAME, TYPE, ARG_TYPE) \
	BENT_CUSTOM_COMP_EX(NAME, TYPE, ARG_TYPE, RW, UNSERIALIZABLE)

/// Same as `BENT_CUSTOM_COMP_EX(NAME, TYPE, ARG_TYPE, RW, TRANSIENT)`
#define BENT_TRANSIENT_CUSTOM_COMP(NAME, TYPE, ARG_TYPE) \
	BENT_CUSTOM_COMP_EX(NAME, TYPE, ARG_TYPE, RW, TRANSIENT)

// }}}

// Definition helpers {{{

/**
 * Define a component type, whose data is a POD (plain old data)
 *
 * Also define the add and get helpers.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 *
 * Example:
 *
 * @snippet samples/bent.c BENT_DEFINE_POD_COMP
 */
#define BENT_DEFINE_POD_COMP(NAME, TYPE) \
	BENT_DEFINE_COMP(NAME) = { .size = sizeof(TYPE) };

/**
 * Define a transient component.
 *
 * This is similar to @ref BENT_DEFINE_POD_COMP but the component is never saved.
 */
#define BENT_DEFINE_TRANSIENT_COMP(NAME, TYPE) \
	BENT_DEFINE_COMP(NAME) = { .size = sizeof(TYPE), .flags = BENT_COMP_TRANSIENT };

/**
 * Define a component type with zero size.
 */
#define BENT_DEFINE_TAG_COMP(NAME) \
	BENT_DEFINE_COMP(NAME) = { .size = 0 };

// }}}

// Getter and Adder {{{

/**
 * Define a type-safe helper function to retrieve a component for writing.
 *
 * The helper is named `bent_get_mut_<NAME>` so it can coexist with the
 * read-only `bent_get_<NAME>` from @ref BENT_DEFINE_COMP_CONST_GETTER.
 *
 * Put it in the source file of the one system allowed to write the component
 * so that no other translation unit can obtain a mutable pointer through the
 * typed helpers.
 *
 * For each component type, this can only be used in a single translation unit.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 *
 * @see BENT_POD_COMP_EX
 */
#define BENT_DEFINE_COMP_MUT_GETTER(NAME, TYPE) \
	extern const char* const bent__mut_getter_##NAME; \
	const char* const bent__mut_getter_##NAME = __FILE__; \
	static inline TYPE* bent_get_mut_##NAME(bent_world_t* world, bent_t entity) { \
		return bent_get(world, entity, NAME); \
	}

/**
 * Define a type-safe helper function to retrieve a component.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 */
#define BENT_DEFINE_COMP_GETTER(NAME, TYPE) \
	static inline TYPE* bent_get_##NAME(bent_world_t* world, bent_t entity) { \
		return bent_get(world, entity, NAME); \
	}

/**
 * Define a type-safe helper function to retrieve a component as read-only.
 *
 * This is the same as @ref BENT_DEFINE_COMP_GETTER but it returns a const
 * pointer.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 *
 * @see BENT_POD_COMP_EX
 */
#define BENT_DEFINE_COMP_CONST_GETTER(NAME, TYPE) \
	static inline const TYPE* bent_get_##NAME(bent_world_t* world, bent_t entity) { \
		return bent_get(world, entity, NAME); \
	}

/**
 * Define a type-safe helper function to add a component.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 */
#define BENT_DEFINE_COMP_ADDER(NAME, TYPE) \
	BENT_DEFINE_COMP_ADDER_EX(NAME, TYPE, TYPE)

/**
 * Define a type-safe helper function to add a component.
 *
 * This also defines `NAME_arg_t` as an alias of `ARG_TYPE` so that
 * @ref BENT_COMP can construct the argument without naming its type.
 *
 * @param NAME name of the component type
 * @param COMP_TYPE type of the component's data
 * @param ARG_TYPE type of the constructor argument
 */
#define BENT_DEFINE_COMP_ADDER_EX(NAME, COMP_TYPE, ARG_TYPE) \
	typedef ARG_TYPE NAME##_arg_t; \
	static inline COMP_TYPE* bent_add_##NAME(bent_world_t* world, bent_t entity, ARG_TYPE* arg) { \
		return bent_add(world, entity, NAME, arg); \
	}

/**
 * Same as @ref BENT_DEFINE_COMP_ADDER but the helper returns a `const` pointer.
 *
 * @param NAME name of the component type
 * @param TYPE type of the component's data
 *
 * @see BENT_POD_COMP_EX
 */
#define BENT_DEFINE_COMP_CONST_ADDER(NAME, TYPE) \
	BENT_DEFINE_COMP_CONST_ADDER_EX(NAME, TYPE, TYPE)

/**
 * Same as @ref BENT_DEFINE_COMP_ADDER_EX but the helper returns a `const`
 * pointer.
 *
 * @param NAME name of the component type
 * @param COMP_TYPE type of the component's data
 * @param ARG_TYPE type of the constructor argument
 *
 * @see BENT_POD_COMP_EX
 */
#define BENT_DEFINE_COMP_CONST_ADDER_EX(NAME, COMP_TYPE, ARG_TYPE) \
	typedef ARG_TYPE NAME##_arg_t; \
	static inline const COMP_TYPE* bent_add_##NAME(bent_world_t* world, bent_t entity, ARG_TYPE* arg) { \
		return bent_add(world, entity, NAME, arg); \
	}

/**
 * Define a type-safe helper function to add a tag component (zero-sized).
 *
 * @param NAME name of the component type
 */
#define BENT_DEFINE_TAG_COMP_ADDER(NAME) \
	static inline void bent_add_##NAME(bent_world_t* world, bent_t entity) { \
		bent_add(world, entity, NAME, NULL); \
	}

// }}}

// }}}

// }}}

// Basic functions {{{

/**
 * Intialize an entity world.
 *
 * This function may be called multiple times in the case of hot reloading.
 * All callbacks and system's or component's properties will be automatically
 * updated.
 *
 * @param world_ptr pointer to a world
 * @param memctx memory allocator context
 * @return Whether this is the first initialization.
 *     The application can used the value to load initial data.
 */
BENT_API bool
bent_init(bent_world_t** world_ptr, void* memctx);

/**
 * Clean up an entity world.
 *
 * All entities will be destroyed and all memory will be freed.
 * Calling this on a `NULL` pointer is safe.
 *
 * @param world_ptr pointer to a world
 */
BENT_API void
bent_cleanup(bent_world_t** world_ptr);

/**
 * Retrieves the memory context of a world.
 *
 * This allows systems to use the same memory allocator as the world.
 *
 * @param world the world
 */
BENT_API void*
bent_memctx(bent_world_t* world);

/**
 * Create a new empty entity
 *
 * @param world the world
 * @return a new entity handle, or an invalid one when the world is frozen,
 *     see @ref bent_sys_def_t::add
 *
 * @see bent_t
 */
BENT_API bent_t
bent_create(bent_world_t* world);

/**
 * Destroy an existing entity
 *
 * If this is called during an @ref bent_run "update", the destruction will be
 * deferred until the update has finished.
 *
 * If this is called from an @ref bent_sys_def_t::add "add" or a
 * @ref bent_sys_def_t::remove "remove" callback, the destruction will be
 * deferred until every system has been notified of the change that led to the
 * callback.
 *
 * From a @ref bent_sys_def_t::handlers "message handler", it depends on where
 * @ref bent_send is called since messages are always delivered immediately.
 *
 * @param world the world
 * @param entity an entity handle
 *
 * @see bent_is_active
 */
BENT_API void
bent_destroy(bent_world_t* world, bent_t entity);

/**
 * Check whether an entity is flagged for destruction
 *
 * @param world the world
 * @param entity an entity handle
 * @return whether this entity is flagged for destruction
 *
 * @see bent_destroy
 */
BENT_API bool
bent_is_active(bent_world_t* world, bent_t entity);

/**
 * Add a component to an entity
 *
 * If the entity already has this component, this is noop.
 * The existing component data is returned.
 *
 * While the entity is in the middle of another change, this would become
 * noop, see @ref bent_sys_def_t::add.
 *
 * @param world the world
 * @param entity an entity handle
 * @param comp a component's registration handle
 * @param arg argument to pass to @ref bent_comp_def_t::init
 * @return component data, or `NULL` when nothing was added
 *
 * @remarks The returned pointer remains valid until the component is removed
 *     from the entity or the entity is destroyed.
 *     Component storage is never relocated.
 *
 * Example:
 *
 * @snippet samples/bent.c bent_add
 *
 * @see BENT_DEFINE_COMP
 * @see BENT_DECLARE_COMP
 * @see BENT_DEFINE_COMP_ADDER
 */
BENT_API void*
bent_add(bent_world_t* world, bent_t entity, bent_comp_reg_t comp, void* arg);

/**
 * Remove a component from an entity
 *
 * If the entity does not have this component, this is noop.
 *
 * The entity keeps the component until every system has been notified about
 * the removal.
 *
 * While the entity is in the middle of another change, nothing is removed,
 * see @ref bent_sys_def_t::add.
 *
 * @param world the world
 * @param entity an entity handle
 * @param comp a component's registration handle
 *
 * @see BENT_DEFINE_COMP
 * @see BENT_DECLARE_COMP
 * @see bent_sys_def_t::remove
 */
BENT_API void
bent_remove(bent_world_t* world, bent_t entity, bent_comp_reg_t comp);

/**
 * Retrieve a component's data from an entity
 *
 * @param world the world
 * @param entity an entity handle
 * @param comp a component's registration handle
 * @return component's data or `NULL` if the entity does not have this component
 *
 * @remarks If the component has a zero size, this will always return `NULL`.
 *     For "tag" components, use @ref bent_has instead.
 *     The returned pointer remains valid until the component is removed
 *     from the entity or the entity is destroyed.
 *
 * @see BENT_DEFINE_COMP_GETTER
 */
BENT_API void*
bent_get(bent_world_t* world, bent_t entity, bent_comp_reg_t comp);

/**
 * Check whether an entity has a component
 *
 * @param world the world
 * @param entity an entity handle
 * @param comp a component's registration handle
 * @return whether the entity has the component
 */
BENT_API bool
bent_has(bent_world_t* world, bent_t entity, bent_comp_reg_t comp);

/**
 * Retrieve a system's private data
 *
 * Typically, this should only be called by the same system.
 *
 * @param world the world
 * @param sys a system's registration handle
 * @return the system's private data
 *
 * @see bent_sys_def_t::init
 * @see bent_sys_def_t::size
 */
BENT_API void*
bent_get_sys_data(bent_world_t* world, bent_sys_reg_t sys);

/**
 * Retrieve a system's name
 *
 * @param world the world
 * @param sys a system's registration handle
 * @return the system's name
 */
BENT_API const char*
bent_get_sys_name(bent_world_t* world, bent_sys_reg_t sys);

/**
 * Check whther a system may process an entity
 *
 * @param world the world
 * @param sys a system's registration handle
 * @param entity an entity handle
 * @return whether the entity matches a system's requirement
 *
 * @see bent_sys_def_t::require
 * @see bent_sys_def_t::exclude
 */
BENT_API bool
bent_match(bent_world_t* world, bent_sys_reg_t sys, bent_t entity);

/*! Check whether two entity handles are equal */
static inline bool
bent_equal(bent_t lhs, bent_t rhs) {
	return lhs.index == rhs.index && lhs.gen == rhs.gen;
}

/*! Check whether a handle is invalid */
static inline bool
bent_is_invalid(bent_t entity) {
	return (entity.gen & 1) == 0;
}

/**
 * Run all systems matching the update mask
 *
 * A system can be registered with an @ref bent_sys_def_t::update_mask "update mask"
 * along with an @ref bent_sys_def_t::update "update callback".
 * When this function is called, only the systems whose update mask shares at
 * least a single bit with the given `update_mask` will have its update callback
 * invoked.
 * This allow the application to selectively call a subset of systems and force
 * an order among them.
 *
 * For example, it might be desirable to perform all logic updates first before rendering.
 * In this case, one may set `LOGIC_MASK = 1 << 0` and `RENDER_MASK = 1 << 1`.
 * `bent_run(world, LOGIC_MASK)` will only invoke systems whose `update_mask` contains this bit.
 * The same goes for `bent_run(world, RENDER_MASK)`.
 *
 * A system whose `update_mask = LOGIC_MASK | RENDER_MASK` will be invoked in both cases.
 *
 * @param world the world
 * @param update_mask an update mask
 *
 * @see bent_sys_def_t::update_mask
 * @see bent_sys_def_t::update
 */
BENT_API void
bent_run(bent_world_t* world, bent_mask_t update_mask);

/**
 * Destroy every entity, running all cleanup callbacks.
 *
 * Must not be called from within @ref bent_run.
 *
 * @param world the world
 */
BENT_API void
bent_clear(bent_world_t* world);

// }}}

// Serialization {{{

/**
 * A system iterator.
 *
 * @see BENT_FOREACH_SYS
 */
typedef struct {
	/*! Name of the system */
	const char* name;
	/*! The registration handle */
	bent_sys_reg_t sys;
} bent_sys_itr_t;

/**
 * A component type iterator.
 *
 * @see BENT_FOREACH_COMP
 */
typedef struct {
	/*! Name of the component type */
	const char* name;
	/*! The registration handle */
	bent_comp_reg_t comp;
} bent_comp_itr_t;

/**
 * How a component type takes part in a save.
 *
 * @see bent_comp_save_mode()
 */
typedef enum {
	/*! Has data but made no choice, or made contradicting ones. Saving must fail. */
	BENT_COMP_SAVE_INVALID,
	/*! Not in the file at all, see @ref BENT_COMP_TRANSIENT */
	BENT_COMP_SAVE_NONE,
	/*! A tag: the list of entities that have it */
	BENT_COMP_SAVE_PRESENCE,
	/*! The list of entities, each followed by whatever @ref bent_comp_def_t::serialize writes */
	BENT_COMP_SAVE_CALLBACK,
} bent_comp_save_t;

/**
 * Saved entity handles.
 *
 * Valid until the next call that creates or destroys an entity.
 *
 * @see bent_handles
 * @see bent_load_handles
 */
typedef struct {
	/*! Number of slots */
	bent_index_t len;
	/*! One generation per slot */
	const bent_index_t* gens;
} bent_handles_t;

/**
 * The data type of a component declared with @ref BENT_POD_COMP_EX.
 *
 * @param NAME name of the component type
 *
 * @see BENT_SERIALIZER
 */
#define BENT_COMP_TYPE(NAME) bent__comp_type_##NAME

/**
 * Head of the serialization callback of a component declared with
 * @ref BENT_POD_COMP_EX.
 *
 * It expands to `bool bent_serialize_NAME(bent_serialize_ctx_t* ctx, TYPE* comp)`
 * where `TYPE` is the type given to @ref BENT_POD_COMP_EX.
 *
 * Example:
 *
 * @snippet samples/bent_pod/main.c BENT_SERIALIZER
 *
 * @param NAME name of the component type
 *
 * @see bent_serialize_fn_t
 * @see BENT_COMP_TYPE
 */
#define BENT_SERIALIZER(NAME) \
	bool bent_serialize_##NAME(bent_serialize_ctx_t* ctx, BENT_COMP_TYPE(NAME)* comp)

/**
 * Head of the initialization callback of a component declared with
 * @ref BENT_CUSTOM_COMP_EX.
 *
 * It expands to `void bent_init_NAME(bent_world_t* world, TYPE* comp, const ARG_TYPE* arg)`
 * where `TYPE` and `ARG_TYPE` are the types given to
 * @ref BENT_CUSTOM_COMP_EX.
 *
 * `comp` is storage that may have been used before and is not zeroed.
 *
 * `arg` is what was given to @ref bent_add, as is, so it can be `NULL`.
 *
 * Example:
 *
 * @code{.c}
 * BENT_INITIALIZER(health) {
 *     *comp = (health_t){ 0 };
 *     if (arg != NULL) {
 *         comp->max = arg->max;
 *         comp->current = arg->max + arg->current;
 *     }
 * }
 * @endcode
 *
 * @param NAME name of the component type
 *
 * @see bent_comp_def_t::init
 * @see BENT_COMP_TYPE
 */
#define BENT_INITIALIZER(NAME) \
	void bent_init_##NAME(bent_world_t* world, BENT_COMP_TYPE(NAME)* comp, const NAME##_arg_t* arg)

/**
 * Iterate over each component type.
 *
 * @param ITR name of the iterator variable of type @ref bent_comp_itr_t
 *
 * Example:
 * @snippet samples/bent.c BENT_FOREACH_COMP
 *
 * @hideinitializer
 */
#define BENT_FOREACH_COMP(ITR) \
	AUTOLIST_FOREACH(bent__itr, bent__components) \
		for ( \
			bent_comp_itr_t ITR = { \
				.name = bent__itr->name, \
				.comp = *(const bent_comp_reg_t*)bent__itr->value_addr, \
			}; \
			ITR.name != NULL; \
			ITR.name = NULL \
		)

/**
 * Iterate over each component type that appears in a save.
 *
 * That is every type whose bent_comp_save_mode() is at least
 * @ref BENT_COMP_SAVE_PRESENCE, in registration order.
 *
 * @param ITR name of the iterator variable of type @ref bent_comp_itr_t
 *
 * @hideinitializer
 */
#define BENT_FOREACH_SAVED_COMP(ITR) \
	BENT_FOREACH_COMP(ITR) \
		if (bent_comp_save_mode(ITR.comp.def) < BENT_COMP_SAVE_PRESENCE) {} else

/**
 * Iterate over each system.
 *
 * @param ITR name of the iterator variable of type @ref bent_sys_itr_t
 *
 * Example:
 * @snippet samples/bent.c BENT_FOREACH_SYS
 *
 * @hideinitializer
 */
#define BENT_FOREACH_SYS(ITR) \
	AUTOLIST_FOREACH(bent__itr, bent__systems) \
		for ( \
			bent_sys_itr_t ITR = { \
				.name = bent__itr->name, \
				.sys = *(const bent_sys_reg_t*)bent__itr->value_addr, \
			}; \
			ITR.name != NULL; \
			ITR.name = NULL \
		)
/**
 * Iterate every live entity of a world, in index order.
 *
 * Destroying the current entity inside the loop is safe.
 * Entities created inside the loop may or may not be visited.
 *
 * @param VAR name of the variable of type @ref bent_t
 * @param WORLD the world
 *
 * @hideinitializer
 */
#define BENT_FOREACH_LIVE(VAR, WORLD) \
	for ( \
		bent_t VAR = bent__next_live((WORLD), 0); \
		!bent_is_invalid(VAR); \
		VAR = bent__next_live((WORLD), VAR.index + 1) \
	)

/**
 * Iterate every live entity that has a component, in index order.
 *
 * @param VAR name of the variable of type @ref bent_t
 * @param WORLD the world
 * @param COMP a component's registration handle
 *
 * @hideinitializer
 */
#define BENT_FOREACH_WITH(VAR, WORLD, COMP) \
	for ( \
		bent_t VAR = bent__next_with((WORLD), (COMP), 0); \
		!bent_is_invalid(VAR); \
		VAR = bent__next_with((WORLD), (COMP), VAR.index + 1) \
	)

#define BENT_FOREACH_SAVED(VAR, WORLD) \
	for ( \
		bent_t VAR = bent__next_saved((WORLD), 0); \
		!bent_is_invalid(VAR); \
		VAR = bent__next_saved((WORLD), VAR.index + 1) \
	)

/**
 * The state of every entity handle, see @ref bent_handles_t.
 *
 * @param world the world
 */
BENT_API bent_handles_t
bent_handles(bent_world_t* world);

/**
 * Replace the entity handles of an empty world with saved ones.
 *
 * Every entity that was alive at save time is alive again, empty, with the
 * same handle.
 * Every handle that was stale stays stale.
 * Outside of a load, systems that match an empty entity are notified.
 *
 * @param world the world, must have no entity, see @ref bent_clear
 * @param handles the saved handles
 * @return whether memory could be allocated
 */
BENT_API bool
bent_load_handles(bent_world_t* world, bent_handles_t handles);

/**
 * Zero-copy variant of @ref bent_load_handles.
 *
 * Returns a buffer of @p len generations for the host to fill, then
 * @ref bent_load_handles_end must be called.
 * Returns `NULL` if memory could not be allocated.
 *
 * @param world the world, must have no entity
 * @param len number of slots
 */
BENT_API bent_index_t*
bent_load_handles_begin(bent_world_t* world, bent_index_t len);

/*! Finish a @ref bent_load_handles_begin */
BENT_API void
bent_load_handles_end(bent_world_t* world);

/**
 * Make a specific handle alive, as an empty entity.
 *
 * For loading a file that was saved without @ref bent_handles.
 * Does nothing if the handle is already alive.
 * Fails if the handle is null, if its slot is taken by another generation,
 * if memory could not be allocated or inside a hot reload,
 * see @ref bent_sys_def_t::add.
 *
 * Without the saved handles, the generations of slots that were free at save
 * time are lost, so a stale handle stored in the file can come back to life
 * once its slot is reused.
 *
 * @param world the world
 * @param entity the handle
 * @return whether the entity is alive
 */
BENT_API bool
bent_reserve(bent_world_t* world, bent_t entity);

/**
 * Begin loading a world.
 *
 * Until @ref bent_end_load, systems are not notified of anything.
 * This lets the loader restore an entity one component at a time while
 * every system callback still only sees complete entities.
 *
 * @param world the world, must have no entity, see @ref bent_clear
 */
BENT_API void
bent_begin_load(bent_world_t* world);

/**
 * Finish loading a world.
 *
 * Every entity is matched against every system as if it had just been
 * created with all of its components.
 * A callback invoked from here follows the usual rule, see
 * @ref bent_sys_def_t::add.
 *
 * To abandon a failed load, call @ref bent_clear then this.
 *
 * @param world the world
 */
BENT_API void
bent_end_load(bent_world_t* world);

/**
 * Add a component to an entity without initializing it.
 *
 * Only valid between @ref bent_begin_load and @ref bent_end_load.
 * The entity must be alive, through @ref bent_load_handles or
 * @ref bent_reserve, and must not have the component yet.
 * The storage is zeroed and no callback runs: the caller fills it.
 *
 * @param world the world
 * @param entity an entity handle
 * @param comp a component's registration handle
 * @return the component's data, or `NULL` for a tag component or when the
 *     entity is not alive or already has the component
 */
BENT_API void*
bent_restore(bent_world_t* world, bent_t entity, bent_comp_reg_t comp);

/**
 * Number of live entities that have a component.
 *
 * This walks every entity.
 *
 * @param world the world
 * @param comp a component's registration handle
 */
BENT_API bent_index_t
bent_count_with(bent_world_t* world, bent_comp_reg_t comp);

BENT_API bool
bent_has_saved_comp(bent_world_t* world, bent_t entity);

BENT_API bent_index_t
bent_count_saved(bent_world_t* world);

/**
 * Find a component type by its registered name.
 *
 * @return the registration handle, with a `NULL` def if there is none
 */
BENT_API bent_comp_reg_t
bent_find_comp(const char* name);

/**
 * Find a system by its registered name.
 *
 * @return the registration handle, with a `NULL` def if there is none
 */
BENT_API bent_sys_reg_t
bent_find_sys(const char* name);

/**
 * Name of the first component type whose bent_comp_save_mode() is
 * @ref BENT_COMP_SAVE_INVALID, or `NULL` if there is none.
 *
 * A serializer should check this before saving.
 */
BENT_API const char*
bent_unserializable_comp(void);

/*! How a component type takes part in a save, see @ref bent_comp_save_t */
static inline bent_comp_save_t
bent_comp_save_mode(const bent_comp_def_t* def) {
	int transient = (def->flags & BENT_COMP_TRANSIENT) != 0;
	int callback = def->serialize != NULL;
	if (transient && callback) { return BENT_COMP_SAVE_INVALID; }
	if (transient) { return BENT_COMP_SAVE_NONE; }
	if (callback) { return BENT_COMP_SAVE_CALLBACK; }
	if (def->size == 0) { return BENT_COMP_SAVE_PRESENCE; }
	return BENT_COMP_SAVE_INVALID;
}

// }}}

// Messaging {{{

/**
 * Construct a message.
 *
 * Expands to a compound literal of the message's struct type, so it is
 * followed by a brace initializer:
 *
 * @code{.c}
 * collision_msg_t msg = bent_msg(collision_msg){ .a = a, .b = b };
 * @endcode
 *
 * @param NAME name of the message type
 *
 * @see BENT_MSG
 */
#define bent_msg(NAME) (struct NAME)

/**
 * Send a message to an entity.
 *
 * The message is delivered immediately to every system that lists it in its
 * @ref bent_sys_def_t::handlers "handlers" and @ref bent_match "matches" the
 * entity, in system registration order.
 * A stale handle drops the message.
 *
 * The delivery only happens if the system is aware of the entity:
 * after its @ref bent_sys_def_t::add starts and before its @ref bent_sys_def_t::remove
 * returns for the same entity.
 *
 * The last argument is either a brace initializer or a value of the
 * message's type:
 *
 * @snippet samples/bent.c bent_send
 *
 * @param WORLD the world
 * @param ENTITY the entity
 * @param NAME name of the message type
 * @param ... the message
 *
 * @remarks A message type is identified by the address of its registration,
 *     which changes on a hot reload.
 *     Do not keep a `bent_msg_reg_t*` in a system's data across one.
 *
 * @see BENT_MSG
 * @see bent_msg_handler_t
 *
 * @hideinitializer
 */
#define bent_send(WORLD, ENTITY, NAME, ...) \
	bent__send((WORLD), (ENTITY), &NAME, (struct NAME[]){ [0] = __VA_ARGS__ })

/**
 * Broadcast a message to every system.
 *
 * The message addresses no entity in particular: it is delivered immediately to
 * every system that lists it in its @ref bent_sys_def_t::handlers "handlers", in
 * system registration order.
 * The handler receives an invalid entity handle.
 *
 * The last argument is either a brace initializer or a value of the
 * message's type:
 *
 * @snippet samples/bent.c bent_broadcast
 *
 * @param WORLD the world
 * @param NAME name of the message type
 * @param ... the message
 *
 * @see bent_send
 *
 * @hideinitializer
 */
#define bent_broadcast(WORLD, NAME, ...) \
	bent__broadcast((WORLD), &NAME, (struct NAME[]){ [0] = __VA_ARGS__ })

#ifndef BENT_DEFINE_COMPONENTS
/**
 * Dual use helper for a message type.
 *
 * This must be followed by a struct body and a semicolon:
 *
 * @code{.c}
 * BENT_MSG(collision_msg) { bent_t a, b; float depth; };
 * @endcode
 *
 * It defines `struct NAME`, the typedef `NAME_t` and declares the
 * registration `NAME`, a @ref bent_msg_reg_t whose address identifies the
 * message type.
 *
 * In a header file, it will forward-declare the registration.
 *
 * In a single source file, define `BENT_DEFINE_COMPONENTS` and include this
 * header to implement the registration, the same way as @ref BENT_POD_COMP.
 *
 * @param NAME name of the message type
 *
 * @see bent_msg
 * @see bent_send
 */
#define BENT_MSG(NAME) \
	typedef struct NAME NAME##_t; \
	extern bent_msg_reg_t NAME; \
	struct NAME

#else

#define BENT_MSG(NAME) \
	typedef struct NAME NAME##_t; \
	bent_msg_reg_t NAME = { .name = #NAME }; \
	struct NAME

#endif

// }}}

// Prefab {{{

/**
 * A component to add and the argument for its @ref bent_comp_def_t::init.
 *
 * Construct with @ref BENT_COMP, list with @ref BENT_PREFAB.
 *
 * @see bent_create_from
 * @see bent_add_from
 */
typedef struct {
	/*! The component's registration, `NULL` terminates a list */
	bent_comp_reg_t* comp;
	/*! Argument to pass to @ref bent_comp_def_t::init, may be `NULL` */
	void* arg;
} bent_prefab_entry_t;

/**
 * A prefab: a null-terminated list of @ref bent_prefab_entry_t.
 *
 * Construct with @ref BENT_PREFAB.
 * Like a string, it is a pointer to the first element.
 *
 * @see bent_create_from
 * @see bent_add_from
 */
typedef const bent_prefab_entry_t* bent_prefab_t;

/**
 * One entry of a @ref BENT_PREFAB list.
 *
 * The optional last argument is either a brace initializer or a value of the
 * component's argument type, see @ref BENT_DEFINE_COMP_ADDER_EX.
 * Without it, the component is added with a `NULL` argument, which is the
 * only form a tag component or a component without an adder accepts.
 *
 * @code{.c}
 * BENT_COMP(transform, { .x = 10, .y = 11 })
 * BENT_COMP(health, initial_health)
 * BENT_COMP(player)
 * @endcode
 *
 * @param NAME name of the component type
 *
 * @see bent_prefab_entry_t
 * @see BENT_PREFAB
 * @see bent_create_from
 *
 * @hideinitializer
 */
#define BENT_COMP(NAME, ...) \
	{ .comp = &NAME __VA_OPT__(, .arg = (NAME##_arg_t[]){ [0] = __VA_ARGS__ }) }

/**
 * A prefab: a null-terminated list of @ref BENT_COMP entries.
 *
 * At file scope, the list has static storage and can be kept around.
 * Inside a function, it lives until the end of the enclosing block.
 *
 * @code{.c}
 * bent_t ent = bent_create_from(world, BENT_PREFAB(
 *     BENT_COMP(transform, { .x = 10, .y = 11 }),
 *     BENT_COMP(health, { .hp = 999 }),
 *     BENT_COMP(player)
 * ));
 * @endcode
 *
 * @see bent_create_from
 * @see bent_add_from
 *
 * @hideinitializer
 */
#define BENT_PREFAB(...) (bent_prefab_entry_t[]){ __VA_ARGS__, { 0 } }

/**
 * Include another prefab at this point of a @ref BENT_PREFAB list.
 *
 * Entries apply in list order, the base's where it stands, and a component
 * the entity already has is left alone (see @ref bent_add_from).
 * Thus, the first entry for a component wins: what comes before the base
 * overrides it, what comes after it is a default the base may already
 * provide.
 *
 * @code{.c}
 * static bent_prefab_t monster = BENT_PREFAB(
 *     BENT_COMP(transform),
 *     BENT_COMP(health, { .hp = 10 })
 * );
 * static bent_prefab_t archer = BENT_PREFAB(
 *     BENT_COMP(health, { .hp = 7 }),  // Overrides the base
 *     BENT_PREFAB_BASE(monster),
 *     BENT_COMP(bow)                   // A default, unless the base has one
 * );
 * @endcode
 *
 * The base is stored by address and read when the list is applied, not when
 * it is built, so a prefab kept at file scope can include another one, and a
 * function can include a prefab it was given.
 * A base entry has a `NULL` component like the terminator: read a prefab
 * that may contain one through @ref bent_prefab_foreach, never by walking
 * it to the first `NULL` component.
 *
 * @param PREFAB an lvalue of type @ref bent_prefab_t, which must outlive
 *   the list
 *
 * @see bent_prefab_foreach
 *
 * @hideinitializer
 */
#define BENT_PREFAB_BASE(PREFAB) { .comp = NULL, .arg = (void*)&(PREFAB) }

/**
 * Called by @ref bent_prefab_foreach for every component entry of a prefab.
 *
 * @param entry the entry: never a @ref BENT_PREFAB_BASE, never the terminator
 * @param ctx the context given to @ref bent_prefab_foreach
 * @return whether to go on; `false` stops the walk
 */
typedef bool (*bent_prefab_visitor_t)(const bent_prefab_entry_t* entry, void* ctx);

/**
 * Walk the component entries of a prefab in the order they apply.
 *
 * Every @ref BENT_PREFAB_BASE is entered where it stands, so the visitor sees
 * one flat list: what @ref bent_create_from would add, in that order.
 * The first entry it sees for a component is the one that wins.
 *
 * @param prefab the prefab, see @ref BENT_PREFAB
 * @param visitor called for every entry, may stop the walk
 * @param ctx passed to the visitor
 * @return `false` if the visitor stopped the walk, `true` otherwise
 *
 * @see BENT_PREFAB_BASE
 */
BENT_API bool
bent_prefab_foreach(bent_prefab_t prefab, bent_prefab_visitor_t visitor, void* ctx);

/**
 * Find the first prefab entry with the given component
 */
BENT_API const bent_prefab_entry_t*
bent_prefab_find(bent_prefab_t prefab, bent_comp_reg_t comp);

/**
 * Create an entity from a prefab.
 *
 * Systems are notified about the entity once, after every component in the
 * list is added.
 * Their @ref bent_sys_def_t::add "add" callbacks see the complete entity,
 * the same as after @ref bent_end_load, instead of one intermediate state per
 * component as a sequence of @ref bent_add would give.
 *
 * Example:
 *
 * @snippet samples/bent.c bent_create_from
 *
 * @param world the world
 * @param prefab the prefab, see @ref BENT_PREFAB
 * @return a new entity handle, or an invalid one inside a hot reload led to,
 *     see @ref bent_sys_def_t::add
 *
 * @see bent_create
 * @see bent_add_from
 */
BENT_API bent_t
bent_create_from(bent_world_t* world, bent_prefab_t prefab);

/**
 * Add the components of a prefab to an existing entity
 *
 * Every component is added before systems are notified, so their callbacks
 * see the entity with the whole list, not one intermediate state per
 * component.
 * Components the entity already has are left alone, the same as @ref bent_add.
 * While the entity is in the middle of another change, nothing is added,
 * see @ref bent_sys_def_t::add.
 *
 * @param world the world
 * @param entity an entity handle
 * @param prefab the prefab, see @ref BENT_PREFAB
 *
 * @see bent_create_from
 */
BENT_API void
bent_add_from(bent_world_t* world, bent_t entity, bent_prefab_t prefab);

// }}}

// Query {{{

/**
 * Storage for the snapshots taken by query iterators.
 *
 * A context is a stack: nested iterations push and pop in order.
 * It keeps its allocation and only grows past its high-water mark, so once
 * warm an iteration allocates nothing.
 * It is not safe to share between threads.
 * Every world creates one for the calls that do not take a context.
 *
 * @see bent_create_query_ctx
 * @see bent_query_begin_ex
 */
typedef struct bent_query_ctx_s bent_query_ctx_t;

/**
 * Query iterator, see @ref bent_query_begin.
 */
typedef struct {
	/*! The current entity */
	bent_t entity;
	/// @cond INTERNAL
	bent_query_t query;
	bent_query_ctx_t* ctx;
	bent_index_t base;
	bent_index_t pos;
	bent_index_t end;
	bool done;
	char once;
	/// @endcond
} bent_query_itr_t;

/**
 * Iterate the entities matching a query.
 *
 * See @ref bent_query_begin for what the body may do.
 * `break` and `continue` work as usual.
 * Do not `return` or `goto` out of the loop: the snapshot would not be
 * released.
 * Use @ref bent_query_begin directly when that is needed.
 *
 * @param VAR name of the variable of type @ref bent_t
 * @param WORLD the world
 * @param QUERY a @ref bent_query_t
 *
 * @see BENT_FOREACH_MATCH
 *
 * @hideinitializer
 */
#define BENT_FOREACH_QUERY(VAR, WORLD, QUERY) \
	BENT_FOREACH_QUERY_EX(VAR, WORLD, NULL, QUERY)

/**
 * Same as @ref BENT_FOREACH_QUERY with an explicit @ref bent_query_ctx_t.
 *
 * @param VAR name of the variable of type @ref bent_t
 * @param WORLD the world
 * @param CTX a @ref bent_query_ctx_t, `NULL` for the world's shared one
 * @param QUERY a @ref bent_query_t
 *
 * @see bent_query_begin_ex
 *
 * @hideinitializer
 */
#define BENT_FOREACH_QUERY_EX(VAR, WORLD, CTX, QUERY) \
	for ( \
		bent_query_itr_t bent__itr_##VAR = bent_query_begin_ex((WORLD), (QUERY), (CTX)); \
		bent_query_next((WORLD), &bent__itr_##VAR); \
	) \
		for ( \
			bent_t VAR = (bent__itr_##VAR.once = 1, bent__itr_##VAR.entity); \
			bent__itr_##VAR.once; \
			bent__itr_##VAR.once = 0 \
		)

/**
 * Iterate the entities that have all of some components and none of others.
 *
 * Shorthand for @ref BENT_FOREACH_QUERY over @ref bent_query.
 *
 * @param VAR name of the variable of type @ref bent_t
 * @param WORLD the world
 * @param REQUIRE null-terminated list of required components, may be `NULL`
 * @param EXCLUDE null-terminated list of excluded components, may be `NULL`
 *
 * Example:
 * @snippet samples/bent.c BENT_FOREACH_MATCH
 *
 * @see BENT_COMP_LIST
 *
 * @hideinitializer
 */
#define BENT_FOREACH_MATCH(VAR, WORLD, REQUIRE, EXCLUDE) \
	BENT_FOREACH_QUERY(VAR, WORLD, bent_query((WORLD), (REQUIRE), (EXCLUDE)))

/**
 * Get or create a query.
 *
 * A query is the list of every live entity that has all of the required
 * components and none of the excluded ones.
 * The world keeps it up to date as components are added and removed and as
 * entities are created and destroyed.
 *
 * Queries are interned: the same pair of masks always returns the same handle
 * and the list behind it is shared, including with systems.
 *
 * A query holds no callback and no code pointer, only the masks, so a handle
 * stays valid across a hot reload.
 *
 * @param world the world
 * @param require null-terminated list of required components, `NULL` is an empty list
 * @param exclude null-terminated list of excluded components, `NULL` is an empty list
 * @return the query handle
 *
 * @remarks `bent_query(world, NULL, NULL)` matches every live entity.
 *     This differs from a system, where a `NULL` pair matches nothing.
 *
 * @see BENT_COMP_LIST
 * @see BENT_FOREACH_QUERY
 * @see BENT_FOREACH_MATCH
 */
BENT_API bent_query_t
bent_query(bent_world_t* world, bent_comp_reg_t** require, bent_comp_reg_t** exclude);

/**
 * Check whether an entity matches a query
 *
 * @param world the world
 * @param query the query
 * @param entity an entity handle
 * @return whether the entity is live and matches the query
 */
BENT_API bool
bent_query_match(bent_world_t* world, bent_query_t query, bent_t entity);

/**
 * Number of entities matching a query
 *
 * Unlike @ref bent_count_with, this does not walk anything: it is the length
 * of the list the world already keeps.
 *
 * @param world the world
 * @param query the query
 * @return the number of entities, 0 for the empty query
 *
 * @remarks From inside an @ref bent_sys_def_t::add "add" or a
 *     @ref bent_sys_def_t::remove "remove" callback, a change that is yet to
 *     be notified is not reflected in the list.
 *     An entity that has just stopped matching is still counted although an
 *     iteration skips it, so this is an upper bound on what
 *     @ref bent_query_begin would visit.
 *     From ordinary code, it is exact.
 */
BENT_API bent_index_t
bent_query_count(bent_world_t* world, bent_query_t query);

/**
 * Call a function on every entity matching a query.
 *
 * The same rules as @ref bent_query_begin apply to the callback.
 *
 * @param world the world
 * @param query the query
 * @param fn the function to call
 * @param userdata passed to `fn`
 */
BENT_API void
bent_query_each(
	bent_world_t* world,
	bent_query_t query,
	void (*fn)(void* userdata, bent_world_t* world, bent_t entity),
	void* userdata
);

/**
 * Same as @ref bent_query_each with an explicit @ref bent_query_ctx_t.
 *
 * @param world the world
 * @param query the query
 * @param ctx the context, `NULL` for the world's shared one
 * @param fn the function to call
 * @param userdata passed to `fn`
 */
BENT_API void
bent_query_each_ex(
	bent_world_t* world,
	bent_query_t query,
	bent_query_ctx_t* ctx,
	void (*fn)(void* userdata, bent_world_t* world, bent_t entity),
	void* userdata
);

/**
 * Create a query context.
 *
 * Only needed to iterate from several threads at once: give each thread its
 * own and pass it to @ref bent_query_begin_ex.
 *
 * @param memctx memory allocator context
 * @return the context
 *
 * @see bent_query_ctx_t
 */
BENT_API bent_query_ctx_t*
bent_create_query_ctx(void* memctx);

/**
 * Destroy a query context.
 *
 * No iteration may be in flight on it.
 * Calling this on `NULL` is safe.
 *
 * @param ctx the context
 */
BENT_API void
bent_destroy_query_ctx(bent_query_ctx_t* ctx);

/**
 * Begin iterating a query.
 *
 * The iterator walks a snapshot of the list taken here and checks each entity
 * against the query again before yielding it, so the body may add or remove
 * components on any entity and destroy any entity.
 * An entity that stops matching is skipped, an entity that starts matching is
 * not visited until the next iteration.
 * Iterations can be nested.
 *
 * The snapshot lives in the world's shared @ref bent_query_ctx_t, see
 * @ref bent_query_begin_ex to use another one.
 *
 * @ref bent_query_next releases the snapshot when it returns `false`.
 * To leave the loop early, call @ref bent_query_end.
 *
 * Example:
 * @snippet samples/bent.c bent_query_begin
 *
 * @param world the world
 * @param query the query
 * @return the iterator
 *
 * @see BENT_FOREACH_QUERY
 */
BENT_API bent_query_itr_t
bent_query_begin(bent_world_t* world, bent_query_t query);

/**
 * Same as @ref bent_query_begin with an explicit @ref bent_query_ctx_t.
 *
 * @param world the world
 * @param query the query
 * @param ctx the context, `NULL` for the world's shared one
 * @return the iterator
 *
 * @see BENT_FOREACH_QUERY_EX
 */
BENT_API bent_query_itr_t
bent_query_begin_ex(bent_world_t* world, bent_query_t query, bent_query_ctx_t* ctx);

/**
 * Advance an iterator.
 *
 * @param world the world
 * @param itr the iterator
 * @return whether @ref bent_query_itr_t::entity holds the next entity.
 *     `false` once the iteration is over.
 */
BENT_API bool
bent_query_next(bent_world_t* world, bent_query_itr_t* itr);

/**
 * End an iteration early.
 *
 * Calling this on a finished iterator is a noop.
 *
 * @param world the world
 * @param itr the iterator
 */
BENT_API void
bent_query_end(bent_world_t* world, bent_query_itr_t* itr);

/**
 * The query that provides a system's entity list.
 *
 * @param world the world
 * @param sys a system's registration handle
 * @return the query, or the empty query for a system that matches nothing or
 *     has @ref BENT_SYS_NO_ENTITY_LIST
 *
 * @see bent_sys_def_t::require
 * @see bent_sys_def_t::exclude
 */
BENT_API bent_query_t
bent_sys_query(bent_world_t* world, bent_sys_reg_t sys);

// }}}

// Internal {{{

#ifndef DOXYGEN

#define BENT__COMP_DEF_NAME(NAME) bent_comp_def_##NAME
#define BENT__SYS_DEF_NAME(NAME) bent_sys_def_##NAME

AUTOLIST_DECLARE(bent__components)
AUTOLIST_DECLARE(bent__systems)

BENT_API bent_t
bent__next_live(bent_world_t* world, bent_index_t from);

BENT_API bent_t
bent__next_with(bent_world_t* world, bent_comp_reg_t comp, bent_index_t from);

BENT_API bent_t
bent__next_saved(bent_world_t* world, bent_index_t from);

BENT_API void
bent__send(bent_world_t* world, bent_t entity, bent_msg_reg_t* msg, const void* data);

BENT_API void
bent__broadcast(bent_world_t* world, bent_msg_reg_t* msg, const void* data);

// Access axis of BENT_POD_COMP_EX: which typed helpers the header defines
#define BENT__COMP_ACCESS_RW(NAME, TYPE, ARG_TYPE) \
	BENT_DEFINE_COMP_ADDER_EX(NAME, TYPE, ARG_TYPE) \
	BENT_DEFINE_COMP_GETTER(NAME, TYPE)
#define BENT__COMP_ACCESS_RO(NAME, TYPE, ARG_TYPE) \
	BENT_DEFINE_COMP_CONST_ADDER_EX(NAME, TYPE, ARG_TYPE) \
	BENT_DEFINE_COMP_CONST_GETTER(NAME, TYPE)

// Save axis of BENT_POD_COMP_EX.
// DECL is emitted in both modes, DEF only in the defining unit and INIT is
// spliced into the bent_comp_def_t initializer.
#define BENT__COMP_SAVE_DECL_UNSERIALIZABLE(NAME, TYPE)
#define BENT__COMP_SAVE_DEF_UNSERIALIZABLE(NAME, TYPE)
#define BENT__COMP_SAVE_INIT_UNSERIALIZABLE(NAME, TYPE)

#define BENT__COMP_SAVE_DECL_TRANSIENT(NAME, TYPE)
#define BENT__COMP_SAVE_DEF_TRANSIENT(NAME, TYPE)
#define BENT__COMP_SAVE_INIT_TRANSIENT(NAME, TYPE) .flags = BENT_COMP_TRANSIENT,

#define BENT__COMP_SAVE_DECL_SERIALIZED(NAME, TYPE) BENT_SERIALIZER(NAME);
#define BENT__COMP_SAVE_DEF_SERIALIZED(NAME, TYPE) \
	static bool bent__serialize_thunk_##NAME(bent_serialize_ctx_t* ctx, void* data) { \
		return bent_serialize_##NAME(ctx, data); \
	}
#define BENT__COMP_SAVE_INIT_SERIALIZED(NAME, TYPE) \
	.serialize = bent__serialize_thunk_##NAME,

#endif
// }}}

#endif

#if defined(BLIB_IMPLEMENTATION) && !defined(BENT_IMPLEMENTATION)
#define BENT_IMPLEMENTATION
#endif

#if defined(BENT_IMPLEMENTATION) && !defined(BENT_IMPLEMENTED)
#define BENT_IMPLEMENTED

#ifndef BENT_REALLOC
#	ifdef BLIB_REALLOC
#		define BENT_REALLOC BLIB_REALLOC
#	else
#		define BENT_REALLOC(ptr, size, ctx) bent__libc_realloc(ptr, size, ctx)
#		define BENT_USE_LIBC_REALLOC
#	endif
#endif

#ifdef BENT_USE_LIBC_REALLOC
#include <stdlib.h>

static inline void*
bent__libc_realloc(void* ptr, size_t size, void* ctx) {
	(void)ctx;
	if (size > 0) {
		return realloc(ptr, size);
	} else {
		free(ptr);
		return NULL;
	}
}

#endif

#define BARRAY_REALLOC BENT_REALLOC

// We depend on barray and bseg but try to hide their symbols to avoid conflict.
// If they are compiled in the same unit, honor the existing symbol decision.

#ifndef BARRAY_IMPLEMENTATION
#define BARRAY_API static inline
#define BARRAY_IMPLEMENTATION
#include "barray.h"
#endif

#define BSEG_REALLOC BENT_REALLOC

#ifndef BSEG_IMPLEMENTATION
#define BSEG_API static inline
#define BSEG_IMPLEMENTATION
#include "bseg.h"
#endif

#define BHANDLE_REALLOC BENT_REALLOC

#ifndef BHANDLE_IMPLEMENTATION
#ifndef BHANDLE_INDEX_TYPE
#define BHANDLE_INDEX_TYPE BENT_INDEX_TYPE
#endif
#define BHANDLE_API static inline
#define BHANDLE_IMPLEMENTATION
#include "bhandle.h"
#endif

// bent_t is a bhandle_t with the fields copied, so the two must agree
_Static_assert(
	sizeof(bhandle_index_t) == sizeof(bent_index_t)
	&& sizeof(bhandle_gen_t) == sizeof(bent_index_t),
	"BHANDLE_INDEX_TYPE and BHANDLE_GEN_TYPE must match BENT_INDEX_TYPE"
);

static inline bhandle_t
bent__to_bhandle(bent_t entity) {
	return (bhandle_t){ .index = entity.index, .gen = entity.gen };
}

static inline bent_t
bent__from_bhandle(bhandle_t handle) {
	return (bent_t){ .index = handle.index, .gen = handle.gen };
}

AUTOLIST_IMPL(bent__components)
AUTOLIST_IMPL(bent__systems)

// bitset {{{

#define BENT_BITS_PER_MASK ((bent_index_t)(sizeof(bent_mask_t) * CHAR_BIT))
#define BENT_BITSET_LEN ((BENT_MAX_NUM_COMPONENT_TYPES + BENT_BITS_PER_MASK - 1) / BENT_BITS_PER_MASK)

// One bit per component type, bit N is the component whose id is N + 1
typedef struct {
	bent_mask_t bits[BENT_BITSET_LEN];
} bent_bitset_t;

// Clear all bits in a bitset
static void
bent_bitset_clear(bent_bitset_t* bitset) {
	memset(bitset, 0, sizeof(*bitset));
}

// Set a bit in a bitset
static void
bent_bitset_set(bent_bitset_t* bitset, bent_index_t bit_index) {
	bent_index_t mask_index = bit_index / BENT_BITS_PER_MASK;
	bent_mask_t mask = (bent_mask_t)1 << (bit_index % BENT_BITS_PER_MASK);
	bitset->bits[mask_index] |= mask;
}

// Unset a bit in a bitset
static void
bent_bitset_unset(bent_bitset_t* bitset, bent_index_t bit_index) {
	bent_index_t mask_index = bit_index / BENT_BITS_PER_MASK;
	bent_mask_t mask = ~((bent_mask_t)1 << (bit_index % BENT_BITS_PER_MASK));
	bitset->bits[mask_index] &= mask;
}

// Flip all bits in a bitset
static void
bent_bitset_flip(bent_bitset_t* bitset) {
	for (bent_index_t i = 0; i < BENT_BITSET_LEN; ++i) {
		bitset->bits[i] = ~bitset->bits[i];
	}
}

// Check whether a bit is set in a bitset
static bool
bent_bitset_check(const bent_bitset_t* bitset, bent_index_t bit_index) {
	bent_index_t mask_index = bit_index / BENT_BITS_PER_MASK;
	bent_mask_t mask = (bent_mask_t)1 << (bit_index % BENT_BITS_PER_MASK);
	return (bitset->bits[mask_index] & mask) > 0;
}

// Check whether two bitsets are the same
static bool
bent_bitset_equal(const bent_bitset_t* lhs, const bent_bitset_t* rhs) {
	return memcmp(lhs->bits, rhs->bits, sizeof(lhs->bits)) == 0;
}

// Check whether a bitset has at least one bit of another set
static bool
bent_bitset_any_match(const bent_bitset_t* subject, const bent_bitset_t* requirement) {
	bool result = false;
	for (bent_index_t i = 0; i < BENT_BITSET_LEN; ++i) {
		bent_mask_t subject_mask = subject->bits[i];
		bent_mask_t required_mask = requirement->bits[i];
		result = result || ((subject_mask & required_mask) > 0);
	}
	return result;
}

// Check whether a bitset has all the bits of another set
static bool
bent_bitset_all_match(const bent_bitset_t* subject, const bent_bitset_t* requirement) {
	bool result = true;
	for (bent_index_t i = 0; i < BENT_BITSET_LEN; ++i) {
		bent_mask_t subject_mask = subject->bits[i];
		bent_mask_t required_mask = requirement->bits[i];
		result = result && ((subject_mask & required_mask) == required_mask);
	}
	return result;
}

// Build a bitset from a NULL-terminated list of components
static bent_bitset_t
bent_bitset_from_comp_list(bent_comp_reg_t** comp_list) {
	bent_bitset_t result = { 0 };
	for (
		bent_comp_reg_t** comp = comp_list;
		comp != NULL && *comp != NULL;
		++comp
	) {
		bent_bitset_set(&result, (*comp)->id - 1);
	}
	return result;
}

// }}}

typedef struct {
	bent_bitset_t require;
	bent_bitset_t exclude;
	// Sparse set of the matching entities, keyed by entity index
	barray(bent_index_t) sparse;
	barray(bent_t) dense;
} bent_query_data_t;

struct bent_query_ctx_s {
	// Stack of snapshots for the iterations in flight
	barray(bent_t) entities;
	void* memctx;
};

typedef struct {
	bent_bitset_t require;
	bent_bitset_t exclude;
	// The query that provides the entity list.
	// Empty when there is no filter or with BENT_SYS_NO_ENTITY_LIST.
	bent_query_t query;
	const bent_sys_def_t* def;
	char* name;
	void* userdata;
	bool initialized;
} bent_system_data_t;

typedef struct {
	// Segmented so that component pointers are stable
	bseg_t instances;
	const bent_comp_def_t* def;
	char* name;
} bent_component_data_t;

// A change of an entity that the systems are being notified of.
typedef struct {
	// The system whose callback is running.
	// Past the last one when no callback is running.
	bent_index_t sys_index;
	// NULL on the side where the entity does not exist (created or destroyed)
	const bent_bitset_t* old_components;
	const bent_bitset_t* new_components;
} bent_entity_notification_t;

typedef struct {
	// What the entity has.
	// A removed component stays, with its data, until the removal has been
	// notified to every system.
	// Outside a change, this is also what the systems are aware of.
	bent_bitset_t components;
	// Whether the systems are aware of the entity: they have been notified of
	// its creation and not of its destruction
	bool systems_aware;
	bool destroy_later;
	// The change of this entity that is in progress, NULL when there is none.
	// The entity cannot change again until it is over, see bent_refuse_change.
	const bent_entity_notification_t* ongoing_notification;
} bent_entity_data_t;

// A system with a new filter being matched against the existing entities.
typedef struct {
	const bent_system_data_t* sys;
	// The filter it had
	bent_system_data_t old_sys;
	// The entities below this index have been rematched
	bent_index_t next_index;
	// The system is being notified: nothing can change until it is over, see
	// bent_refuse_change
	bool notifying;
} bent_sys_rematch_t;

struct bent_world_s {
	void* memctx;
	bool defer_destruction;
	// Between bent_begin_load and bent_end_load: systems are not notified
	bool loading;
	// Systems are being notified of a change: a destruction waits until they
	// all have been, see bent_destroy
	bool notifying;
	bool draining_destroy_queue;
	// The rematch in progress, on the stack of bent_sys_init
	const bent_sys_rematch_t* ongoing_rematch;

	barray(bent_system_data_t) systems;
	// Interned by (require, exclude), never removed
	barray(bent_query_data_t) queries;
	// For the iterations that do not bring their own
	bent_query_ctx_t* query_ctx;
	// Which slots are alive, and their generations
	bhandle_map_t handles;
	// One per slot, segmented so that entity data pointers stay valid across
	// user callbacks
	bseg(bent_entity_data_t) entities;
	barray(bent_t) destroy_queue;
	bent_component_data_t components[BENT_MAX_NUM_COMPONENT_TYPES];
	bent_index_t num_components;
	bent_bitset_t saved_components;
};

static char*
bent_strcpy(const char* str, void* memctx) {
	size_t len = strlen(str);
	char* copy = BENT_REALLOC(NULL, len + 1, memctx);
	memcpy(copy, str, len + 1);
	return copy;
}

// component {{{

// Instance of a component at an index that has already been allocated
static void*
bent_comp_instance(bent_component_data_t* comp, bent_index_t index) {
	size_t size = comp->def->size;
	return size != 0 ? bseg__at(&comp->instances, index, size) : NULL;
}

// Instance of a component at an index, allocating storage if needed
static void*
bent_comp_ensure_instance(
	bent_component_data_t* comp,
	bent_index_t index,
	void* memctx
) {
	size_t size = comp->def->size;
	if (size == 0) { return NULL; }

	if (index >= bseg__capacity(&comp->instances)) {
		bseg__do_reserve(&comp->instances, (size_t)index + 1, size, memctx);
	}
	return bseg__at(&comp->instances, index, size);
}

static void
bent_comp_init(
	bent_world_t* world,
	bent_component_data_t* comp,
	const char* name, const bent_comp_def_t* def
) {
	comp->def = def;
	if (comp->name == NULL) {
		comp->name = bent_strcpy(name, world->memctx);
	}
}

static void
bent_comp_cleanup(
	bent_world_t* world,
	bent_component_data_t* comp
) {
	bseg__do_free(&comp->instances, world->memctx);
	BENT_REALLOC(comp->name, 0, world->memctx);
}

// }}}

// query {{{

static bool
bent_query_match_impl(const bent_query_data_t* query, const bent_bitset_t* components) {
	return bent_bitset_all_match(components, &query->require)  // Match all of the requirements
		&& !bent_bitset_any_match(components, &query->exclude);  // Match none of the exclusions
}

static bool
bent_query_contains(const bent_query_data_t* query, bent_t entity) {
	if (entity.index >= (bent_index_t)barray_len(query->sparse)) { return false; }

	bent_index_t dense_index = query->sparse[entity.index];
	return dense_index < (bent_index_t)barray_len(query->dense)
		&& bent_equal(query->dense[dense_index], entity);
}

// Idempotent: a query created in the middle of a load or a callback may
// already hold an entity that is notified later.
static void
bent_query_insert(bent_world_t* world, bent_query_data_t* query, bent_t entity) {
	if (bent_query_contains(query, entity)) { return; }

	bent_index_t sparse_size = (bent_index_t)barray_len(query->sparse);
	if (entity.index >= sparse_size) {
		bent_index_t new_sparse_size = sparse_size * 2 > entity.index + 1 ? sparse_size * 2 : entity.index + 1;
		barray_resize(query->sparse, new_sparse_size, world->memctx);
	}
	query->sparse[entity.index] = (bent_index_t)barray_len(query->dense);
	barray_push(query->dense, entity, world->memctx);
}

static void
bent_query_erase(bent_query_data_t* query, bent_t entity) {
	if (!bent_query_contains(query, entity)) { return; }

	bent_index_t dense_index = query->sparse[entity.index];
	bent_t last_entity = barray_pop(query->dense);
	if (dense_index < (bent_index_t)barray_len(query->dense)) {
		query->dense[dense_index] = last_entity;
		query->sparse[last_entity.index] = dense_index;
	}
}

static void
bent_query_cleanup(bent_world_t* world, bent_query_data_t* query) {
	barray_free(query->dense, world->memctx);
	barray_free(query->sparse, world->memctx);
}

// Keep every list in sync with an entity's components.
// A NULL side means the entity does not exist on that side.
// This also runs while loading so the lists are always current.
static void
bent_update_queries(
	bent_world_t* world,
	bent_t entity,
	const bent_bitset_t* old_components,
	const bent_bitset_t* new_components
) {
	bent_index_t num_queries = (bent_index_t)barray_len(world->queries);
	for (bent_index_t i = 0; i < num_queries; ++i) {
		bent_query_data_t* query = &world->queries[i];
		bool was_matching = old_components != NULL && bent_query_match_impl(query, old_components);
		bool is_matching = new_components != NULL && bent_query_match_impl(query, new_components);
		if (was_matching && !is_matching) {
			bent_query_erase(query, entity);
		} else if (!was_matching && is_matching) {
			bent_query_insert(world, query, entity);
		}
	}
}

// }}}

// system {{{

typedef bool (*bhash_eq_fn_t)(const void* lhs, const void* rhs, size_t size);

static bool
bent_begin_notify(bent_world_t* world);

static void
bent_end_notify(bent_world_t* world);

static bent_query_t
bent_query_masks(bent_world_t* world, bent_bitset_t require, bent_bitset_t exclude);

static bool
bent_sys_match_impl(const bent_system_data_t* sys, const bent_bitset_t* components) {
	return bent_bitset_all_match(components, &sys->require)  // Match all of the requirements
		&& !bent_bitset_any_match(components, &sys->exclude);  // Match none of the exclusions
}

static void
bent_sys_add_entity(bent_world_t* world, bent_system_data_t* sys, bent_t entity) {
	if (sys->def->add) {
		sys->def->add(sys->userdata, world, entity);
	}
}

static void
bent_sys_remove_entity(bent_world_t* world, bent_system_data_t* sys, bent_t entity) {
	if (sys->def->remove) {
		sys->def->remove(sys->userdata, world, entity);
	}
}

static void
bent_sys_init(
	bent_world_t* world,
	bent_system_data_t* sys,
	const char* name, const bent_sys_def_t* def
) {
	sys->def = def;

	BENT_LOG("Initializing %s", name);

#ifndef BENT_NO_RELOAD
	// Backup old filter to detect change.
	// Until the loop below reaches an entity, this is also what the system
	// knows it by, see bent_sys_is_aware.
	bent_sys_rematch_t rematch = {
		.sys = sys,
		.old_sys = { .require = sys->require, .exclude = sys->exclude },
	};
	const bent_system_data_t* old_sys = &rematch.old_sys;
	world->ongoing_rematch = &rematch;
#endif

	if (sys->name == NULL) {
		sys->name = bent_strcpy(name, world->memctx);
	}

	bent_bitset_clear(&sys->require);
	bent_bitset_clear(&sys->exclude);

	if (def->require == NULL && def->exclude == NULL) {
		// A system that specifies nothing will not match anything
		bent_bitset_flip(&sys->require);
		bent_bitset_flip(&sys->exclude);
	} else {
		// Otherwise, each property is defaulted to an empty list
		sys->require = bent_bitset_from_comp_list(def->require);
		sys->exclude = bent_bitset_from_comp_list(def->exclude);
	}

	// The entity list lives in a query, shared with everyone using the same filter
	sys->query = (bent_query_t){ 0 };
	if (
		!(def->flags & BENT_SYS_NO_ENTITY_LIST)
		&& (def->require != NULL || def->exclude != NULL)
	) {
		sys->query = bent_query_masks(world, sys->require, sys->exclude);
	}

	bool initialized = sys->initialized;
	if (def->size) {
		sys->userdata = BENT_REALLOC(sys->userdata, def->size, world->memctx);
		if (!initialized) {
			memset(sys->userdata, 0, def->size);
		}
	}

	if (def->init && (!initialized || (def->flags & BENT_SYS_ALLOW_REINIT))) {
		def->init(sys->userdata, world);
	}

#ifndef BENT_NO_RELOAD
	// Update component inclusion based on new filter
	// Also, allow newly created systems to immediately register existing entities
	bool outermost = bent_begin_notify(world);
	rematch.notifying = true;
	BHANDLE_FOREACH(handle, &world->handles) {
		const bent_entity_data_t* entity = bseg_ref(world->entities, handle.index);
		const bent_bitset_t* components = &entity->components;
		bent_t entity_id = bent__from_bhandle(handle);
		// Rematched from the moment its callback starts
		rematch.next_index = handle.index + 1;

		if (sys->initialized) {  // Existing system, do diff
			if (bent_sys_match_impl(old_sys, components)) {
				if (!bent_sys_match_impl(sys, components)) {
					bent_sys_remove_entity(world, sys, entity_id);
				}
			} else {
				if (bent_sys_match_impl(sys, components)) {
					bent_sys_add_entity(world, sys, entity_id);
				}
			}
		} else {  // Newly registered system, try to match existing entities
			if (bent_sys_match_impl(sys, components)) {
				bent_sys_add_entity(world, sys, entity_id);
			}
		}
	}
	world->ongoing_rematch = NULL;
	if (outermost) { bent_end_notify(world); }
#endif

	sys->initialized = true;
}

static void
bent_sys_cleanup(bent_world_t* world, bent_system_data_t* sys) {
	BENT_LOG("Cleaning up %s", sys->name);

	if (sys->def->cleanup) {
		sys->def->cleanup(sys->userdata, world);
	}
	BENT_REALLOC(sys->userdata, 0, world->memctx);

	BENT_REALLOC(sys->name, 0, world->memctx);
}

static bent_entity_data_t*
bent_entity_data(bent_world_t* world, bent_t entity_id);

// A NULL side means the entity does not exist on that side, so a system that
// matches an empty entity gets every new entity.
// This is for completeness sake and also for consistent reload behavior.
static void
bent_notify_systems(
	bent_world_t* world,
	bent_t entity,
	const bent_bitset_t* old_components,
	const bent_bitset_t* new_components,
	bent_entity_notification_t* notification
) {
	bent_update_queries(world, entity, old_components, new_components);

	// While loading, systems are only notified about entities in bent_end_load
	if (world->loading) { return; }

	// The systems are not yet aware of the entity
	bent_entity_data_t* entity_data = bent_entity_data(world, entity);
	if (old_components != NULL && !entity_data->systems_aware) { return; }

	notification->old_components = old_components;
	notification->new_components = new_components;
	bent_index_t num_systems = (bent_index_t)barray_len(world->systems);
	for (bent_index_t i = 0; i < num_systems; ++i) {
		notification->sys_index = i;

		bent_system_data_t* sys = &world->systems[i];
		bool was_matching = old_components != NULL && bent_sys_match_impl(sys, old_components);
		bool is_matching = new_components != NULL && bent_sys_match_impl(sys, new_components);
		if (was_matching && !is_matching) {
			bent_sys_remove_entity(world, sys, entity);
		} else if (!was_matching && is_matching) {
			bent_sys_add_entity(world, sys, entity);
		}
	}

	// Every system has been notified
	notification->sys_index = num_systems;
	entity_data->systems_aware = new_components != NULL;
}

static void*
bent_add_impl(
	bent_world_t* world,
	bent_t entity_id,
	bent_entity_data_t* entity_data,
	bent_comp_reg_t reg,
	void* arg
);

// Whether a system is aware of an entity, going by what it knows the entity
// to have
static bool
bent_sys_is_aware_by(
	bent_world_t* world,
	const bent_system_data_t* sys,
	bent_t entity,
	const bent_bitset_t* components
) {
	if (components == NULL) { return false; }

	bool is_matching = bent_sys_match_impl(sys, components);

	// A system whose filter changed with a reload
	const bent_sys_rematch_t* rematch = world->ongoing_rematch;
	if (rematch != NULL && rematch->sys == sys) {
		// A new system was aware of none
		bool was_matching = sys->initialized && bent_sys_match_impl(&rematch->old_sys, components);
		// Yet to be rematched: by its old filter
		if (entity.index >= rematch->next_index) { return was_matching; }
		// Its callback for the entity is running: add has started or remove
		// has not returned
		if (entity.index + 1 == rematch->next_index) { return was_matching || is_matching; }
	}

	return is_matching;
}

// Whether a system is aware of a matching entity: add has started and remove
// has not returned.
static bool
bent_sys_is_aware(
	bent_world_t* world,
	bent_index_t sys_index,
	bent_t entity,
	const bent_entity_data_t* entity_data
) {
	const bent_system_data_t* sys = &world->systems[sys_index];

	// What the system knows about the entity, NULL when it is not aware of
	// the entity
	const bent_bitset_t* components = entity_data->systems_aware
		? &entity_data->components
		: NULL;
	// While its callback for the entity is running, the other side of the
	// change counts too: add has started or remove has not returned
	const bent_bitset_t* also_components = NULL;
	const bent_entity_notification_t* notification = entity_data->ongoing_notification;
	if (notification != NULL) {
		components = sys_index <= notification->sys_index
			? notification->new_components
			: notification->old_components;
		if (sys_index == notification->sys_index) {
			also_components = notification->old_components;
		}
	}

	return bent_sys_is_aware_by(world, sys, entity, components)
		|| bent_sys_is_aware_by(world, sys, entity, also_components);
}

// Call every handler for `msg` whose system is aware of the entity.
// This is checked right before each call since a handler can change it.
static void
bent_deliver_msg(
	bent_world_t* world,
	bent_t entity,
	bent_msg_reg_t* msg,
	const void* data,
	bool broadcast
) {
	bent_index_t num_systems = (bent_index_t)barray_len(world->systems);
	for (bent_index_t i = 0; i < num_systems; ++i) {
		bent_system_data_t* sys = &world->systems[i];
		// A system may not be initialized yet if this is sent from an init callback
		if (sys->def == NULL || sys->def->handlers == NULL) { continue; }
		const bent_msg_handler_t* handlers = sys->def->handlers;

		for (const bent_msg_handler_t* handler = handlers; handler->msg != NULL; ++handler) {
			if (handler->msg != msg) { continue; }

			if (!broadcast) {
				const bent_entity_data_t* entity_data = bent_entity_data(world, entity);
				if (entity_data == NULL) { return; }
				if (!bent_sys_is_aware(world, i, entity, entity_data)) { continue; }
			}

			handler->fn(sys->userdata, world, entity, data);
		}
	}
}

// Every system has been notified: the component is gone for good
static void
bent_finish_removal(bent_world_t* world, bent_t entity_id, bent_index_t comp_index) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	bent_component_data_t* comp_data = &world->components[comp_index];
	if (comp_data->def->cleanup) {
		comp_data->def->cleanup(world, bent_comp_instance(comp_data, entity_id.index));
	}
	bent_bitset_unset(&entity_data->components, comp_index);
}

static void
bent_drain_destroy_queue(bent_world_t* world);

// From here until bent_end_notify, systems are being notified of a change.
// Returns whether this is the outermost one, which is the one to end it.
static bool
bent_begin_notify(bent_world_t* world) {
	if (world->notifying) { return false; }
	world->notifying = true;
	return true;
}

// Every system has been notified, now the entities the callbacks destroyed
static void
bent_end_notify(bent_world_t* world) {
	world->notifying = false;

	if (!world->defer_destruction) {
		bent_drain_destroy_queue(world);
	}
}

// Check whether a change must be refused
static bool
bent_refuse_change(bent_world_t* world, const bent_entity_data_t* entity_data, const char* what) {
	const char* during = NULL;
	const char* sys_name = "";
	const bent_sys_rematch_t* rematch = world->ongoing_rematch;
	if (rematch != NULL && rematch->notifying) {
		during = "an add or remove callback of ";
		sys_name = rematch->sys->name;
	} else if (entity_data != NULL && entity_data->ongoing_notification != NULL) {
		bent_index_t sys_index = entity_data->ongoing_notification->sys_index;
		if (sys_index < (bent_index_t)barray_len(world->systems)) {
			during = "an add or remove callback of ";
			sys_name = world->systems[sys_index].name;
		} else {
			during = "the init or the cleanup of a component of the same entity";
		}
	}
	if (during == NULL) { return false; }

	(void)what;
	(void)sys_name;
	BENT_WARN("%s is ignored inside %s%s", what, during, sys_name);
	return true;
}

// From here on the entity cannot change again.
// No system has been notified of the change yet.
static void
bent_begin_change(
	bent_world_t* world,
	bent_entity_data_t* entity_data,
	bent_entity_notification_t* notification,
	const bent_bitset_t* old_components
) {
	const bent_bitset_t* known_components = entity_data->systems_aware ? old_components : NULL;
	*notification = (bent_entity_notification_t){
		.sys_index = (bent_index_t)barray_len(world->systems),
		.old_components = known_components,
		.new_components = known_components,
	};
	entity_data->ongoing_notification = notification;
}

// The entity can change again.
// `end_notify` is what bent_begin_notify returned, when it was called.
static void
bent_end_change(bent_world_t* world, bent_entity_data_t* entity_data, bool end_notify) {
	entity_data->ongoing_notification = NULL;
	if (end_notify) { bent_end_notify(world); }
}

// A new entity and its components are one step: it is either unknown to a
// system or complete.
static void
bent_notify_created(bent_world_t* world, bent_t entity, const bent_bitset_t* components) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity);
	bent_entity_notification_t notification;
	bent_begin_change(world, entity_data, &notification, NULL);
	bool outermost = bent_begin_notify(world);
	bent_notify_systems(world, entity, NULL, components, &notification);
	bent_end_change(world, entity_data, outermost);
}

void
bent__send(bent_world_t* world, bent_t entity, bent_msg_reg_t* msg, const void* data) {
	// No system has seen the entities yet
	if (world->loading) { return; }

	bent_deliver_msg(world, entity, msg, data, false);
}

void
bent__broadcast(bent_world_t* world, bent_msg_reg_t* msg, const void* data) {
	// No system has seen the entities yet
	if (world->loading) { return; }

	bent_deliver_msg(world, BENT_INVALID, msg, data, true);
}

// }}}

static bent_entity_data_t*
bent_entity_data(bent_world_t* world, bent_t entity_id) {
	ptrdiff_t index = bhandle_index(&world->handles, bent__to_bhandle(entity_id));
	if (index < 0) { return NULL; }

	return bseg_ref(world->entities, (size_t)index);
}

// Fresh entity data for a slot that was just made alive
static void
bent_reset_entity_data(bent_world_t* world, bent_index_t index) {
	bent_index_t capacity = bhandle_capacity(&world->handles);
	if (bseg_len(world->entities) < capacity) {
		bseg_resize(world->entities, capacity, world->memctx);
	}

	bent_entity_data_t* entity_data = bseg_ref(world->entities, index);
	*entity_data = (bent_entity_data_t){ 0 };
}

static void
bent_destroy_immediately(bent_world_t* world, bent_t entity_id) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return; }

	const bent_bitset_t* components = &entity_data->components;

	// Never from a callback, see bent_destroy
	BENT_ASSERT(!world->notifying);
	bent_entity_notification_t notification;
	bent_begin_change(world, entity_data, &notification, components);
	bent_begin_notify(world);
	bent_notify_systems(world, entity_id, components, NULL, &notification);
	bent_end_notify(world);

	bent_index_t num_components = world->num_components;
	for (bent_index_t i = 0; i < num_components; ++i) {
		bent_component_data_t* comp = &world->components[i];
		if (
			bent_bitset_check(components, i)
			&&
			comp->def->cleanup
		) {
			comp->def->cleanup(world, bent_comp_instance(comp, entity_id.index));
		}
	}
	bent_end_change(world, entity_data, false);

	bhandle_destroy(&world->handles, bent__to_bhandle(entity_id));
}

bool
bent_init(bent_world_t** world_ptr, void* memctx) {
	bent_world_t* world = *world_ptr;
	bool first_init = world == NULL;
	if (world == NULL) {
		world = BENT_REALLOC(NULL, sizeof(bent_world_t), memctx);
		*world = (bent_world_t){
			.memctx = memctx,
			.query_ctx = bent_create_query_ctx(memctx),
		};
	}

	bent_bitset_clear(&world->saved_components);
	AUTOLIST_FOREACH(itr, bent__components) {
		bent_comp_reg_t* reg = itr->value_addr;
#ifndef BENT_NO_RELOAD
		if (reg->id == 0) {  // Unregistered or we just reloaded
			// Search existing components for a match by name
			bent_index_t num_components = world->num_components;
			for (bent_index_t i = 0; i < num_components; ++i) {
				const bent_component_data_t* comp = &world->components[i];
				if (strcmp(comp->name, itr->name) == 0) {
					reg->id = i + 1;
					break;
				}
			}
		}
#endif

		// Still not found, register for the first time
		if (reg->id == 0) {
			reg->id = ++world->num_components;  // 1-based
			BENT_ASSERT(world->num_components <= BENT_MAX_NUM_COMPONENT_TYPES);
		}

		world->num_components = reg->id > world->num_components ? reg->id : world->num_components;
		((bent_comp_def_t*)reg->def)->name = itr->name;
		bent_comp_init(
			world,
			&world->components[reg->id - 1],
			itr->name, reg->def
		);
		if (bent_comp_save_mode(reg->def) >= BENT_COMP_SAVE_PRESENCE) {
			bent_bitset_set(&world->saved_components, reg->id - 1);
		}
	}

	// Count the number of systems first
	bent_index_t num_systems = (bent_index_t)barray_len(world->systems);
	AUTOLIST_FOREACH(itr, bent__systems) {
		bent_sys_reg_t* reg = itr->value_addr;
#ifndef BENT_NO_RELOAD
		if (reg->id == 0) {  // Unregistered or we just reloaded
			// Search existing systems for a match by name
			for (bent_index_t i = 0; i < (bent_index_t)barray_len(world->systems); ++i) {
				const bent_system_data_t* sys = &world->systems[i];
				if (strcmp(sys->name, itr->name) == 0) {
					reg->id = i + 1;
					break;
				}
			}
		}
#endif

		// Still not found, register for the first time
		if (reg->id == 0) {
			reg->id = ++num_systems;
		}

		num_systems = num_systems > reg->id ? num_systems : reg->id;
	}

	// Do a single alloc
	if (num_systems > (bent_index_t)barray_len(world->systems)) {
		barray_resize(world->systems, num_systems, world->memctx);
	}

	// (Re)initialize systems
	AUTOLIST_FOREACH(itr, bent__systems) {
		bent_sys_reg_t* reg = itr->value_addr;

		bent_sys_init(
			world,
			&world->systems[reg->id - 1],
			itr->name, reg->def
		);
	}

	// Post initialization
	AUTOLIST_FOREACH(itr, bent__systems) {
		bent_sys_reg_t* reg = itr->value_addr;

		bent_system_data_t* sys = &world->systems[reg->id - 1];
		if (sys->def->post_init) {
			sys->def->post_init(sys->userdata, world);
		}
	}

	*world_ptr = world;
	return first_init;
}

void
bent_cleanup(bent_world_t** world_ptr) {
	bent_world_t* world = *world_ptr;
	if (world == NULL) { return; }

#ifndef BENT_NO_RELOAD
	// Edge case: cleaning up right after a reload
	bent_init(world_ptr, world->memctx);
	world = *world_ptr;
#endif

	bent_clear(world);

	bent_index_t num_components = world->num_components;
	for (bent_index_t i = 0; i < num_components; ++i) {
		bent_comp_cleanup(world, &world->components[i]);
	}

	bent_index_t num_systems = (bent_index_t)barray_len(world->systems);
	for (bent_index_t i = 0; i < num_systems; ++i) {
		bent_sys_cleanup(world, &world->systems[i]);
	}

	bent_index_t num_queries = (bent_index_t)barray_len(world->queries);
	for (bent_index_t i = 0; i < num_queries; ++i) {
		bent_query_cleanup(world, &world->queries[i]);
	}

	barray_free(world->systems, world->memctx);
	barray_free(world->queries, world->memctx);
	bent_destroy_query_ctx(world->query_ctx);
	bseg_free(world->entities, world->memctx);
	bhandle_free(&world->handles, world->memctx);
	barray_free(world->destroy_queue, world->memctx);
	BENT_REALLOC(world, 0, world->memctx);

	*world_ptr = NULL;
}

void*
bent_memctx(bent_world_t* world) {
	return world->memctx;
}

bent_t
bent_create(bent_world_t* world) {
	if (bent_refuse_change(world, NULL, "bent_create")) { return BENT_INVALID; }

	bhandle_t handle = bhandle_new(&world->handles, world->memctx);
	BENT_ASSERT(!bhandle_is_null(handle));
	bent_reset_entity_data(world, handle.index);

	bent_t entity_id = bent__from_bhandle(handle);
	bent_bitset_t empty = { 0 };
	bent_notify_created(world, entity_id, &empty);
	return entity_id;
}

static bool
bent_prefab_foreach_impl(
	bent_prefab_t prefab,
	bent_prefab_visitor_t visitor,
	void* ctx,
	int depth
) {
	// A prefab that includes itself would never end
	BENT_ASSERT(depth < BENT_PREFAB_MAX_DEPTH);

	for (bent_prefab_t itr = prefab; ; ++itr) {
		if (itr->comp != NULL) {
			if (!visitor(itr, ctx)) { return false; }
		} else if (itr->arg != NULL) {
			bent_prefab_t base = *(const bent_prefab_t*)itr->arg;
			if (!bent_prefab_foreach_impl(base, visitor, ctx, depth + 1)) { return false; }
		} else {
			return true;
		}
	}
}

bool
bent_prefab_foreach(bent_prefab_t prefab, bent_prefab_visitor_t visitor, void* ctx) {
	return bent_prefab_foreach_impl(prefab, visitor, ctx, 0);
}

typedef struct {
	const bent_comp_def_t* def;
	const bent_prefab_entry_t* found;
} bent_prefab_find_ctx_t;

static bool
bent_prefab_find_visitor(const bent_prefab_entry_t* entry, void* ctx) {
	bent_prefab_find_ctx_t* find = ctx;
	if (entry->comp->def != find->def) { return true; }

	find->found = entry;
	return false;
}

const bent_prefab_entry_t*
bent_prefab_find(bent_prefab_t prefab, bent_comp_reg_t comp) {
	if (prefab == NULL) { return NULL; }

	bent_prefab_find_ctx_t find = { .def = comp.def };
	bent_prefab_foreach(prefab, bent_prefab_find_visitor, &find);
	return find.found;
}

typedef struct {
	bent_world_t* world;
	bent_t entity_id;
	bent_entity_data_t* entity_data;
} bent_prefab_add_ctx_t;

// Add every entry without telling systems: the callers notify once at the end
static bool
bent_prefab_add_visitor(const bent_prefab_entry_t* entry, void* ctx) {
	bent_prefab_add_ctx_t* add = ctx;
	bent_add_impl(add->world, add->entity_id, add->entity_data, *entry->comp, entry->arg);
	return true;
}

bent_t
bent_create_from(bent_world_t* world, bent_prefab_t prefab) {
	if (bent_refuse_change(world, NULL, "bent_create_from")) { return BENT_INVALID; }

	bhandle_t handle = bhandle_new(&world->handles, world->memctx);
	BENT_ASSERT(!bhandle_is_null(handle));
	bent_reset_entity_data(world, handle.index);

	bent_t entity_id = bent__from_bhandle(handle);
	bent_entity_data_t* entity_data = bseg_ref(world->entities, handle.index);

	bent_entity_notification_t notification;
	bent_begin_change(world, entity_data, &notification, NULL);
	bent_prefab_foreach(prefab, bent_prefab_add_visitor, &(bent_prefab_add_ctx_t){
		.world = world,
		.entity_id = entity_id,
		.entity_data = entity_data,
	});
	bool outermost = bent_begin_notify(world);
	bent_notify_systems(world, entity_id, NULL, &entity_data->components, &notification);
	bent_end_change(world, entity_data, outermost);

	return entity_id;
}

static void
bent_drain_destroy_queue(bent_world_t* world) {
	if (world->draining_destroy_queue) { return; }
	world->draining_destroy_queue = true;

	// Check queue length every iteration since destruction could lead to more
	// destruction
	for (bent_index_t i = 0; i < (bent_index_t)barray_len(world->destroy_queue); ++i) {
		bent_t entity = world->destroy_queue[i];
		bent_destroy_immediately(world, entity);
	}
	barray_clear(world->destroy_queue);

	world->draining_destroy_queue = false;
}

void
bent_destroy(bent_world_t* world, bent_t entity_id) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return; }

	if (world->defer_destruction || world->notifying) {
		if (!entity_data->destroy_later) {
			barray_push(world->destroy_queue, entity_id, world->memctx);
			entity_data->destroy_later = true;
		}
	} else {
		bent_destroy_immediately(world, entity_id);
	}
}

bool
bent_is_active(bent_world_t* world, bent_t entity_id) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	return bent_entity_data(world, entity_id) != NULL && !entity_data->destroy_later;
}

// Initialize the component and mark it present, without telling systems
static void*
bent_add_impl(
	bent_world_t* world,
	bent_t entity_id,
	bent_entity_data_t* entity_data,
	bent_comp_reg_t reg,
	void* arg
) {
	bent_index_t comp_index = reg.id - 1;
	bent_component_data_t* comp_data = &world->components[comp_index];

	if (bent_bitset_check(&entity_data->components, comp_index)) {
		// Already added, return existing data
		return bent_comp_instance(comp_data, entity_id.index);
	}

	void* instance = bent_comp_ensure_instance(
		comp_data, entity_id.index, world->memctx
	);
	if (comp_data->def->init) {
		comp_data->def->init(world, instance, arg);
	} else if (instance != NULL) {
		if (arg == NULL) {
			memset(instance, 0, comp_data->def->size);
		} else {
			memcpy(instance, arg, comp_data->def->size);
		}
	}

	bent_bitset_set(&entity_data->components, comp_index);
	return instance;
}

void*
bent_add(bent_world_t* world, bent_t entity_id, bent_comp_reg_t reg, void* arg) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return NULL; }

	// Asking for a component that is there changes nothing
	bent_index_t comp_index = reg.id - 1;
	if (bent_bitset_check(&entity_data->components, comp_index)) {
		return bent_comp_instance(&world->components[comp_index], entity_id.index);
	}

	if (bent_refuse_change(world, entity_data, "bent_add")) { return NULL; }

	bent_bitset_t old_components = entity_data->components;
	bent_entity_notification_t notification;
	bent_begin_change(world, entity_data, &notification, &old_components);
	void* instance = bent_add_impl(world, entity_id, entity_data, reg, arg);
	bool outermost = bent_begin_notify(world);
	bent_notify_systems(world, entity_id, &old_components, &entity_data->components, &notification);
	bent_end_change(world, entity_data, outermost);

	return instance;
}

void
bent_add_from(bent_world_t* world, bent_t entity_id, bent_prefab_t prefab) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return; }

	if (bent_refuse_change(world, entity_data, "bent_add_from")) { return; }

	bent_bitset_t old_components = entity_data->components;
	bent_entity_notification_t notification;
	bent_begin_change(world, entity_data, &notification, &old_components);
	bent_prefab_foreach(prefab, bent_prefab_add_visitor, &(bent_prefab_add_ctx_t){
		.world = world,
		.entity_id = entity_id,
		.entity_data = entity_data,
	});
	bool outermost = bent_begin_notify(world);
	bent_notify_systems(world, entity_id, &old_components, &entity_data->components, &notification);
	bent_end_change(world, entity_data, outermost);
}

void
bent_remove(bent_world_t* world, bent_t entity_id, bent_comp_reg_t reg) {
	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return; }

	bent_index_t comp_index = reg.id - 1;
	if (!bent_bitset_check(&entity_data->components, comp_index)) { return; }
	if (bent_refuse_change(world, entity_data, "bent_remove")) { return; }

	// The component is still there for the callbacks and for its cleanup
	bent_bitset_t new_components = entity_data->components;
	bent_bitset_unset(&new_components, comp_index);

	bent_entity_notification_t notification;
	bent_begin_change(world, entity_data, &notification, &entity_data->components);
	bool outermost = bent_begin_notify(world);
	bent_notify_systems(world, entity_id, &entity_data->components, &new_components, &notification);
	bent_finish_removal(world, entity_id, comp_index);
	bent_end_change(world, entity_data, outermost);
}

void*
bent_get(bent_world_t* world, bent_t entity_id, bent_comp_reg_t reg) {
	const bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return NULL; }

	bent_index_t comp_index = reg.id - 1;
	if (!bent_bitset_check(&entity_data->components, comp_index)) { return NULL; }

	bent_component_data_t* comp_data = &world->components[comp_index];
	return bent_comp_instance(comp_data, entity_id.index);
}

bool
bent_has(bent_world_t* world, bent_t entity_id, bent_comp_reg_t reg) {
	const bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return false; }

	bent_index_t comp_index = reg.id - 1;
	return bent_bitset_check(&entity_data->components, comp_index);
}

void*
bent_get_sys_data(bent_world_t* world, bent_sys_reg_t sys) {
	return world->systems[sys.id - 1].userdata;
}

const char*
bent_get_sys_name(bent_world_t* world, bent_sys_reg_t sys) {
	return world->systems[sys.id - 1].name;
}

void
bent_run(bent_world_t* world, bent_mask_t update_mask) {
	bent_index_t num_systems = (bent_index_t)barray_len(world->systems);
	for (bent_index_t sys_index = 0; sys_index < num_systems; ++sys_index) {
		bent_system_data_t* sys = &world->systems[sys_index];
		if (sys->def->update && (sys->def->update_mask & update_mask) > 0) {
			world->defer_destruction = true;
			sys->def->update(
				sys->userdata,
				world,
				update_mask,
				sys->query
			);
			world->defer_destruction = false;

			bent_drain_destroy_queue(world);
		}
	}
}

bool
bent_match(bent_world_t* world, bent_sys_reg_t reg, bent_t entity_id) {
	const bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return false; }

	const bent_system_data_t* sys = &world->systems[reg.id - 1];
	return bent_sys_match_impl(sys, &entity_data->components);
}

// query {{{

static bent_query_t
bent_query_masks(bent_world_t* world, bent_bitset_t require, bent_bitset_t exclude) {
	bent_index_t num_queries = (bent_index_t)barray_len(world->queries);
	for (bent_index_t i = 0; i < num_queries; ++i) {
		const bent_query_data_t* query = &world->queries[i];
		if (
			memcmp(&query->require, &require, sizeof(require)) == 0
			&& memcmp(&query->exclude, &exclude, sizeof(exclude)) == 0
		) {
			return (bent_query_t){ .id = i + 1 };
		}
	}

	barray_push(world->queries, ((bent_query_data_t){
		.require = require,
		.exclude = exclude,
	}), world->memctx);
	bent_query_data_t* query = &world->queries[num_queries];

	// Populate from the current state.
	// A query is only a list so nothing is called back.
	bent_index_t num_entities = (bent_index_t)bseg_len(world->entities);
	BHANDLE_FOREACH(handle, &world->handles) {
		// In the middle of bent_load_handles_begin, the entity table can lag
		if (handle.index >= num_entities) { continue; }

		const bent_entity_data_t* entity_data = bseg_ref(world->entities, handle.index);
		if (bent_query_match_impl(query, &entity_data->components)) {
			bent_query_insert(world, query, bent__from_bhandle(handle));
		}
	}

	return (bent_query_t){ .id = num_queries + 1 };
}

bent_query_t
bent_query(bent_world_t* world, bent_comp_reg_t** require, bent_comp_reg_t** exclude) {
	return bent_query_masks(
		world,
		bent_bitset_from_comp_list(require),
		bent_bitset_from_comp_list(exclude)
	);
}

bool
bent_query_match(bent_world_t* world, bent_query_t query, bent_t entity_id) {
	if (query.id == 0) { return false; }

	const bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return false; }

	return bent_query_match_impl(&world->queries[query.id - 1], &entity_data->components);
}

bent_index_t
bent_query_count(bent_world_t* world, bent_query_t query) {
	if (query.id == 0) { return 0; }

	return (bent_index_t)barray_len(world->queries[query.id - 1].dense);
}

bent_query_ctx_t*
bent_create_query_ctx(void* memctx) {
	bent_query_ctx_t* ctx = BENT_REALLOC(NULL, sizeof(bent_query_ctx_t), memctx);
	*ctx = (bent_query_ctx_t){ .memctx = memctx };
	return ctx;
}

void
bent_destroy_query_ctx(bent_query_ctx_t* ctx) {
	if (ctx == NULL) { return; }

	barray_free(ctx->entities, ctx->memctx);
	BENT_REALLOC(ctx, 0, ctx->memctx);
}

bent_query_itr_t
bent_query_begin_ex(bent_world_t* world, bent_query_t query, bent_query_ctx_t* ctx) {
	if (ctx == NULL) { ctx = world->query_ctx; }

	bent_index_t num_entities = 0;
	bent_t* entities = NULL;
	if (query.id != 0) {
		bent_query_data_t* query_data = &world->queries[query.id - 1];
		num_entities = (bent_index_t)barray_len(query_data->dense);
		entities = query_data->dense;
	}

	// Push a snapshot on the context's stack: the live list may be reordered
	// or reallocated by the body of the loop
	bent_index_t base = (bent_index_t)barray_len(ctx->entities);
	if (num_entities > 0) {
		barray_resize(ctx->entities, base + num_entities, ctx->memctx);
		memcpy(ctx->entities + base, entities, (size_t)num_entities * sizeof(bent_t));
	}

	return (bent_query_itr_t){
		.query = query,
		.ctx = ctx,
		.base = base,
		.pos = base,
		.end = base + num_entities,
	};
}

bent_query_itr_t
bent_query_begin(bent_world_t* world, bent_query_t query) {
	return bent_query_begin_ex(world, query, NULL);
}

void
bent_query_end(bent_world_t* world, bent_query_itr_t* itr) {
	(void)world;
	if (itr->done) { return; }
	itr->done = true;
	itr->once = 0;

	// Nested iterations are LIFO so this is the top of the stack
	bent_query_ctx_t* ctx = itr->ctx;
	barray_resize(ctx->entities, itr->base, ctx->memctx);
}

bool
bent_query_next(bent_world_t* world, bent_query_itr_t* itr) {
	if (itr->done) { return false; }

	// BENT_FOREACH_QUERY sets `once` before the body and clears it after.
	// The body left through `break` if it is still set.
	if (itr->once) {
		bent_query_end(world, itr);
		return false;
	}

	// Skip what no longer matches (or was destroyed) since the snapshot
	while (itr->pos < itr->end) {
		bent_t entity = itr->ctx->entities[itr->pos++];
		if (bent_query_match(world, itr->query, entity)) {
			itr->entity = entity;
			return true;
		}
	}

	bent_query_end(world, itr);
	return false;
}

void
bent_query_each_ex(
	bent_world_t* world,
	bent_query_t query,
	bent_query_ctx_t* ctx,
	void (*fn)(void* userdata, bent_world_t* world, bent_t entity),
	void* userdata
) {
	bent_query_itr_t itr = bent_query_begin_ex(world, query, ctx);
	while (bent_query_next(world, &itr)) {
		fn(userdata, world, itr.entity);
	}
}

void
bent_query_each(
	bent_world_t* world,
	bent_query_t query,
	void (*fn)(void* userdata, bent_world_t* world, bent_t entity),
	void* userdata
) {
	bent_query_each_ex(world, query, NULL, fn, userdata);
}

bent_query_t
bent_sys_query(bent_world_t* world, bent_sys_reg_t sys) {
	return world->systems[sys.id - 1].query;
}

// }}}

// serialization support {{{

void
bent_clear(bent_world_t* world) {
	BENT_ASSERT(!world->defer_destruction);

	BHANDLE_FOREACH(handle, &world->handles) {
		bent_destroy_immediately(world, bent__from_bhandle(handle));
	}
	barray_clear(world->destroy_queue);
}

bent_handles_t
bent_handles(bent_world_t* world) {
	bhandle_state_t state = bhandle_save(&world->handles);
	return (bent_handles_t){ .len = state.len, .gens = state.gens };
}

bent_index_t*
bent_load_handles_begin(bent_world_t* world, bent_index_t len) {
	BENT_ASSERT(bhandle_count(&world->handles) == 0);
	return bhandle_load_begin(&world->handles, len, world->memctx);
}

void
bent_load_handles_end(bent_world_t* world) {
	bhandle_load_end(&world->handles);

	// Every slot starts over, alive ones as empty entities
	bseg_clear(world->entities);
	bseg_resize(world->entities, bhandle_capacity(&world->handles), world->memctx);

	bent_bitset_t empty = { 0 };
	BHANDLE_FOREACH(handle, &world->handles) {
		bent_notify_created(world, bent__from_bhandle(handle), &empty);
	}
}

bool
bent_load_handles(bent_world_t* world, bent_handles_t handles) {
	bent_index_t* gens = bent_load_handles_begin(world, handles.len);
	if (gens == NULL && handles.len > 0) { return false; }

	if (handles.len > 0) {
		memcpy(gens, handles.gens, (size_t)handles.len * sizeof(bent_index_t));
	}
	bent_load_handles_end(world);
	return true;
}

bool
bent_reserve(bent_world_t* world, bent_t entity_id) {
	bhandle_t handle = bent__to_bhandle(entity_id);
	if (bhandle_is_valid(&world->handles, handle)) { return true; }
	if (bent_refuse_change(world, NULL, "bent_reserve")) { return false; }
	if (bhandle_reserve(&world->handles, handle, world->memctx) < 0) { return false; }

	bent_reset_entity_data(world, handle.index);
	bent_bitset_t empty = { 0 };
	bent_notify_created(world, entity_id, &empty);
	return true;
}

void
bent_begin_load(bent_world_t* world) {
	BENT_ASSERT(!world->loading);
	BENT_ASSERT(!world->defer_destruction);
	BENT_ASSERT(bhandle_count(&world->handles) == 0);
	world->loading = true;
}

void
bent_end_load(bent_world_t* world) {
	BENT_ASSERT(world->loading);

	world->loading = false;

	BHANDLE_FOREACH(handle, &world->handles) {
		const bent_entity_data_t* entity_data = bseg_ref(world->entities, handle.index);
		bent_t entity_id = bent__from_bhandle(handle);

		// A callback created this entity while an earlier iteration of this
		// loop was notifying the systems of another: they are already aware
		// of it
		if (entity_data->systems_aware) { continue; }

		// Replay creation with every loaded component as one step
		BENT_ASSERT(!world->notifying);
		bent_notify_created(world, entity_id, &entity_data->components);
	}
}

void*
bent_restore(bent_world_t* world, bent_t entity_id, bent_comp_reg_t reg) {
	BENT_ASSERT(world->loading);

	bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return NULL; }

	bent_index_t comp_index = reg.id - 1;
	if (bent_bitset_check(&entity_data->components, comp_index)) { return NULL; }

	bent_component_data_t* comp_data = &world->components[comp_index];
	void* instance = bent_comp_ensure_instance(comp_data, entity_id.index, world->memctx);
	if (instance != NULL) {
		memset(instance, 0, comp_data->def->size);
	}
	bent_bitset_t old_components = entity_data->components;
	bent_bitset_set(&entity_data->components, comp_index);
	bent_update_queries(world, entity_id, &old_components, &entity_data->components);

	return instance;
}

bent_index_t
bent_count_with(bent_world_t* world, bent_comp_reg_t reg) {
	bent_index_t comp_index = reg.id - 1;
	bent_index_t count = 0;
	BHANDLE_FOREACH(handle, &world->handles) {
		const bent_entity_data_t* entity_data = bseg_ref(world->entities, handle.index);
		if (bent_bitset_check(&entity_data->components, comp_index)) { ++count; }
	}
	return count;
}

bool
bent_has_saved_comp(bent_world_t* world, bent_t entity_id) {
	const bent_entity_data_t* entity_data = bent_entity_data(world, entity_id);
	if (entity_data == NULL) { return false; }

	return bent_bitset_any_match(&entity_data->components, &world->saved_components);
}

bent_index_t
bent_count_saved(bent_world_t* world) {
	bent_index_t count = 0;
	BHANDLE_FOREACH(handle, &world->handles) {
		const bent_entity_data_t* entity_data = bseg_ref(world->entities, handle.index);
		if (bent_bitset_any_match(&entity_data->components, &world->saved_components)) { ++count; }
	}
	return count;
}

bent_comp_reg_t
bent_find_comp(const char* name) {
	AUTOLIST_FOREACH(itr, bent__components) {
		if (strcmp(itr->name, name) == 0) {
			return *(const bent_comp_reg_t*)itr->value_addr;
		}
	}
	return (bent_comp_reg_t){ 0 };
}

bent_sys_reg_t
bent_find_sys(const char* name) {
	AUTOLIST_FOREACH(itr, bent__systems) {
		if (strcmp(itr->name, name) == 0) {
			return *(const bent_sys_reg_t*)itr->value_addr;
		}
	}
	return (bent_sys_reg_t){ 0 };
}

const char*
bent_unserializable_comp(void) {
	BENT_FOREACH_COMP(itr) {
		if (bent_comp_save_mode(itr.comp.def) == BENT_COMP_SAVE_INVALID) {
			return itr.name;
		}
	}
	return NULL;
}

bent_t
bent__next_live(bent_world_t* world, bent_index_t from) {
	return bent__from_bhandle(bhandle__next_live(&world->handles, from));
}

bent_t
bent__next_with(bent_world_t* world, bent_comp_reg_t reg, bent_index_t from) {
	bent_index_t comp_index = reg.id - 1;
	for (
		bhandle_t handle = bhandle__next_live(&world->handles, from);
		!bhandle_is_null(handle);
		handle = bhandle__next_live(&world->handles, handle.index + 1)
	) {
		const bent_entity_data_t* entity_data = bseg_ref(world->entities, handle.index);
		if (bent_bitset_check(&entity_data->components, comp_index)) {
			return bent__from_bhandle(handle);
		}
	}
	return (bent_t){ 0 };
}

bent_t
bent__next_saved(bent_world_t* world, bent_index_t from) {
	for (
		bhandle_t handle = bhandle__next_live(&world->handles, from);
		!bhandle_is_null(handle);
		handle = bhandle__next_live(&world->handles, handle.index + 1)
	) {
		const bent_entity_data_t* entity_data = bseg_ref(world->entities, handle.index);
		if (bent_bitset_any_match(&entity_data->components, &world->saved_components)) {
			return bent__from_bhandle(handle);
		}
	}
	return (bent_t){ 0 };
}

// }}}

#endif
