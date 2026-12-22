/* Hardware-free regression test for intel/batch.h space checking (F-01). */
#include "../intel/batch.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>

static unsigned flush_calls;

void
intel_batch_flush(struct intel_batch *batch)
{
	++flush_calls;
	batch->command_count = 0;
}

int
main(void)
{
	const uint32_t max_usable = INTEL_BATCH_MAX_COMMANDS - INTEL_BATCH_RESERVED_COMMANDS;
	struct intel_batch batch = { 0 };

	batch.command_count = 0;
	assert(intel_batch_check_space(&batch, 0));
	assert(intel_batch_check_space(&batch, 1));
	assert(intel_batch_check_space(&batch, max_usable));
	assert(!intel_batch_check_space(&batch, max_usable + 1));
	assert(!intel_batch_check_space(&batch, UINT32_MAX));

	batch.command_count = max_usable - 1;
	assert(intel_batch_check_space(&batch, 1));
	assert(!intel_batch_check_space(&batch, 2));

	batch.command_count = max_usable;
	assert(intel_batch_check_space(&batch, 0));
	assert(!intel_batch_check_space(&batch, 1));

	/* F-01: unsigned subtraction previously wrapped here and returned true. */
	batch.command_count = max_usable + 1;
	assert(!intel_batch_check_space(&batch, 0));
	assert(!intel_batch_check_space(&batch, 1));
	assert(!intel_batch_check_space(&batch, 2));

	batch.command_count = INTEL_BATCH_MAX_COMMANDS;
	assert(!intel_batch_check_space(&batch, 0));
	assert(!intel_batch_check_space(&batch, 1));

	batch.command_count = UINT32_MAX;
	assert(!intel_batch_check_space(&batch, 0));
	assert(!intel_batch_check_space(&batch, 1));

	/* Ensure flushing triggers cleanly when out of space. */
	batch.command_count = max_usable;
	flush_calls = 0;
	intel_batch_ensure_space(&batch, 1);
	assert(flush_calls == 1);
	assert(batch.command_count == 0);

	intel_batch_add_dword(&batch, 0xdeadbeefu);
	assert(batch.command_count == 1);
	assert(batch.commands[0] == 0xdeadbeefu);
	assert(intel_batch_offset(&batch, 2) == (3u << 2));

	puts("intel_batch_test: bounds checks and overflow guard passed");
	return 0;
}
