#include <assert.h>
#include <stdbool.h>

bool bco_test_tolerate_asserts = false;
int bco_test_num_failed_asserts = 0;

#define BCO_ASSERT(COND, MSG) \
	do { \
		if (!(COND)) { \
			if (bco_test_tolerate_asserts) { \
				++bco_test_num_failed_asserts; \
			} else { \
				assert(!MSG); \
				assert(!MSG); \
			} \
		} \
	} while (0)

#include "shared.h"

#define BLIB_IMPLEMENTATION
#include "../../bco.h"
