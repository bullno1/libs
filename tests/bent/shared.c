#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

// Lets a test look at what happens past an assertion, as in a build without them
bool bent_test_tolerate_asserts = false;
int bent_test_num_failed_asserts = 0;

#define BENT_ASSERT(COND) \
	do { \
		if (!(COND)) { \
			if (bent_test_tolerate_asserts) { \
				++bent_test_num_failed_asserts; \
			} else { \
				assert(!#COND); \
			} \
		} \
	} while (0)

// The calls bent ignored, with the name of the last one
int bent_test_num_ignored = 0;
const char* bent_test_last_ignored = NULL;

#define BENT_WARN(FMT, WHAT, ...) \
	do { \
		++bent_test_num_ignored; \
		bent_test_last_ignored = (WHAT); \
	} while (0)

#include "shared.h"

BENT_DEFINE_COMP(basic_component) = {
	.size = sizeof(int),
	.flags = BENT_COMP_TRANSIENT,
};

BENT_DEFINE_COMP(basic_component2) = {
	.size = sizeof(float),
	.flags = BENT_COMP_TRANSIENT,
};

#define BLIB_IMPLEMENTATION
#include "../../bent.h"
