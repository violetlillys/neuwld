/* Verify named_colors[] sorting and lookup consistency in color.c. */
#include "../color.c"

#include <assert.h>
#include <stdio.h>

int
main(void)
{
	size_t count = ARRAY_LENGTH(named_colors);
	assert(count > 0);

	/* Ensure binary-search invariant holds across the entire table. */
	for (size_t i = 1; i < count; ++i) {
		assert(strcasecmp(named_colors[i - 1].name, named_colors[i].name) <= 0);
	}

	/* Ensure every entry can be found via wld_lookup_named_color(). */
	for (size_t i = 0; i < count; ++i) {
		uint32_t color = 0;
		assert(wld_lookup_named_color(named_colors[i].name, &color));
		/* If there are duplicate case-insensitive entries, accept any match. */
		bool matched = false;
		for (size_t j = 0; j < count; ++j) {
			if (strcasecmp(named_colors[i].name, named_colors[j].name) == 0 &&
			    named_colors[j].color == color) {
				matched = true;
				break;
			}
		}
		assert(matched);
	}

	uint32_t lime = 0;
	assert(wld_lookup_named_color("lime", &lime));
	assert(lime == 0xff00ff00u);

	printf("color_table_test: %zu entries sorted and searchable (including lime)\n", count);
	return 0;
}
