#ifndef BSFN_TEST_MODULE_H
#define BSFN_TEST_MODULE_H

// Shared by the test and the module it loads.
// Only the module defines the hooks: the host is handed refs that are
// already stable.
#include "../../../bco.h"

bco_ref_type(int, probe_ref, int base);

typedef struct {
	const char* name;
	bco_weak_ref_type(probe_ref) probe;
} module_command_t;

#endif
