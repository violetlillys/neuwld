/* Regression tests for Wayland public API safety (WLDOPENQUESTIONS-7, F-14). */
#include "../wld.h"
#include "../pixman.h"
#include "../wayland.h"
#include "../wld-private.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static struct buffer *
bad_create_buffer(struct wld_context *context,
                  uint32_t width, uint32_t height,
                  uint32_t format, uint32_t flags)
{
	(void)context; (void)width; (void)height; (void)format; (void)flags;
	abort();
}

static const struct wld_context_impl fake_context_impl = {
	.create_buffer = bad_create_buffer,
};

int
main(void)
{
	struct wld_context *pixman_ctx = wld_pixman_create_context();
	struct wld_context fake_ctx = { .impl = &fake_context_impl };

	assert(pixman_ctx != NULL);

	/* WLDOPENQUESTIONS-7: must reject NULL and non-Wayland contexts without
	 * indexing slot 1 (create_buffer) of an unrelated vtable. */
	assert(!wld_wayland_has_format(NULL, WLD_FORMAT_XRGB8888));
	assert(!wld_wayland_has_format(pixman_ctx, WLD_FORMAT_XRGB8888));
	assert(!wld_wayland_has_format(pixman_ctx, WLD_FORMAT_ARGB8888));
	assert(!wld_wayland_has_format(&fake_ctx, WLD_FORMAT_XRGB8888));

	assert(wld_wayland_create_surface(NULL, 16, 16, WLD_FORMAT_XRGB8888, 0, NULL) == NULL);
	assert(wld_wayland_create_surface(pixman_ctx, 16, 16, WLD_FORMAT_XRGB8888, 0, NULL) == NULL);
	assert(wld_wayland_create_surface(&fake_ctx, 16, 16, WLD_FORMAT_XRGB8888, 0, NULL) == NULL);

	/* F-14: wld_wayland_process rejects NULL and non-Wayland contexts. */
	assert(wld_wayland_process(NULL) == -1);
	assert(wld_wayland_process(pixman_ctx) == -1);
	assert(wld_wayland_process(&fake_ctx) == -1);

	puts("wayland_test: context validation and API safety passed");
	return 0;
}
