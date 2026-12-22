/* Regression tests linked against the real libwld library. */
#include "../wld.h"
#include "../pixman.h"
#include "../wld-private.h"

#include <assert.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* --- F-10: buffer refcount and destructor order --- */

struct mock_destructor {
	struct wld_destructor base;
	struct wld_buffer *buffer;
	unsigned order;
	bool saw_valid_damage;
};

static unsigned mock_step;
static unsigned mock_unmap_calls;
static unsigned mock_destroy_calls;
static unsigned mock_unmap_order;
static unsigned mock_destroy_order;

static void
mock_dtor_fn(struct wld_destructor *base)
{
	struct mock_destructor *d = CONTAINER_OF(base, struct mock_destructor, base);
	d->order = ++mock_step;
	d->saw_valid_damage = pixman_region32_not_empty(&d->buffer->damage);
}

static bool
mock_map(struct buffer *buf)
{
	(void)buf;
	return true;
}

static bool
mock_unmap(struct buffer *buf)
{
	(void)buf;
	mock_unmap_order = ++mock_step;
	++mock_unmap_calls;
	return true;
}

static void
mock_destroy(struct buffer *buf)
{
	(void)buf;
	mock_destroy_order = ++mock_step;
	++mock_destroy_calls;
}

static const struct wld_buffer_impl mock_buffer_impl = {
	.map = mock_map,
	.unmap = mock_unmap,
	.destroy = mock_destroy,
};

static void
test_buffer_refcount(void)
{
	/* Real libwld pixman buffer refcount + destructor ordering */
	struct wld_context *ctx = wld_pixman_create_context();
	assert(ctx != NULL);

	struct wld_buffer *buf = wld_create_buffer(ctx, 16, 16, WLD_FORMAT_ARGB8888, WLD_FLAG_MAP);
	assert(buf != NULL);

	mock_step = 0;
	struct mock_destructor real_dtor = {
		.base = { .destroy = mock_dtor_fn },
		.buffer = buf,
	};
	wld_buffer_add_destructor(buf, &real_dtor.base);
	wld_buffer_reference(buf);
	wld_buffer_unreference(buf);
	assert(real_dtor.order == 0);

	wld_buffer_unreference(buf);
	assert(real_dtor.order == 1);
	assert(real_dtor.saw_valid_damage);

	/* Mock buffer: destructor -> unmap -> destroy order */
	struct buffer mock = { 0 };
	*((const struct wld_buffer_impl **)&mock.base.impl) = &mock_buffer_impl;
	mock.base.width = 4;
	mock.base.height = 4;
	mock.base.pitch = 16;
	mock.base.format = WLD_FORMAT_ARGB8888;
	mock.ref = 1;
	mock.map_ref = 1;
	pixman_region32_init_rect(&mock.base.damage, 0, 0, 4, 4);

	mock_step = 0;
	mock_unmap_calls = 0;
	mock_destroy_calls = 0;
	mock_unmap_order = 0;
	mock_destroy_order = 0;

	struct mock_destructor dtor = {
		.base = { .destroy = mock_dtor_fn },
		.buffer = &mock.base,
	};
	wld_buffer_add_destructor(&mock.base, &dtor.base);
	wld_buffer_unreference(&mock.base);

	assert(dtor.saw_valid_damage);
	assert(mock_unmap_calls == 1);
	assert(mock_destroy_calls == 1);
	assert(dtor.order < mock_unmap_order);
	assert(mock_unmap_order < mock_destroy_order);

	/* Double-unreference must not wrap ref to UINT_MAX. Accept either
	 * clean no-op return or assert-abort in debug builds. */
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		wld_buffer_unreference(&mock.base);
		if (mock.ref == UINT_MAX || mock_destroy_calls != 1)
			_exit(2);
		_exit(0);
	}
	int status = 0;
	assert(waitpid(pid, &status, 0) == pid);
	assert((WIFEXITED(status) && WEXITSTATUS(status) == 0) ||
	       (WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT));
}

/* --- WLDSECONDPASS-5, WLDSECONDPASS-11, F-20: color parsing --- */

static void
test_colors(void)
{
	uint32_t color = 0x12345678u;

	assert(wld_lookup_named_color("black", &color) && color == 0xff000000u);
	assert(wld_lookup_named_color("white", &color) && color == 0xffffffffu);
	assert(wld_lookup_named_color("red", &color) && color == 0xffff0000u);
	assert(wld_lookup_named_color("green", &color) && color == 0xff00ff00u);
	assert(wld_lookup_named_color("blue", &color) && color == 0xff0000ffu);
	assert(wld_lookup_named_color("yellow", &color) && color == 0xffffff00u);
	assert(wld_lookup_named_color("lime", &color) && color == 0xff00ff00u);
	assert(wld_lookup_named_color("LiMe", &color) && color == 0xff00ff00u);

	/* X11 hex forms */
	assert(wld_lookup_named_color("#f00", &color) && color == 0xffff0000u);
	assert(wld_lookup_named_color("#0f0", &color) && color == 0xff00ff00u);
	assert(wld_lookup_named_color("#00f", &color) && color == 0xff0000ffu);
	assert(wld_lookup_named_color("#abc", &color) && color == 0xffaabbccu);
	assert(wld_lookup_named_color("#112233", &color) && color == 0xff112233u);
	assert(wld_lookup_named_color("#FF00AA", &color) && color == 0xffff00aau);
	assert(wld_lookup_named_color("#123456789", &color) && color == 0xff124578u);
	assert(wld_lookup_named_color("#112233445566", &color) && color == 0xff113355u);

	/* Invalid lengths / strings must fail and preserve *color (F-20). */
	static const char *const invalid[] = {
		"", "#", "#1", "#12", "#1234", "#12345", "#1234567",
		"#12345678", "#1234567890", "#12345678901", "#1234567890123",
		"#12g", "#zzzzzz", "definitely_not_a_color",
	};
	for (size_t i = 0; i < ARRAY_LENGTH(invalid); ++i) {
		color = 0xdeadbeefu;
		assert(!wld_lookup_named_color(invalid[i], &color));
		assert(color == 0xdeadbeefu);
	}
}

/* --- WLDOPENQUESTIONS-4: filled circle --- */

static void
test_filled_circle(void)
{
	struct wld_context *ctx = wld_pixman_create_context();
	assert(ctx != NULL);
	struct wld_renderer *renderer = wld_create_renderer(ctx);
	assert(renderer != NULL);
	struct wld_buffer *buf = wld_create_buffer(ctx, 64, 64, WLD_FORMAT_ARGB8888, WLD_FLAG_MAP);
	assert(buf != NULL);

	static const uint32_t radii[] = { 0, 1, 5, 10 };
	const int32_t cx = 32, cy = 32;
	const uint32_t fill = 0xff112233u;

	for (size_t i = 0; i < ARRAY_LENGTH(radii); ++i) {
		int32_t r = (int32_t)radii[i];

		assert(wld_set_target_buffer(renderer, buf));
		wld_fill_rectangle(renderer, 0x00000000u, 0, 0, 64, 64);
		wld_draw_circle(renderer, fill, cx, cy, radii[i], true);
		wld_flush(renderer);

		assert(wld_map(buf));
		const uint8_t *base = buf->map;
		assert(*(const uint32_t *)(base + (size_t)cy * buf->pitch + (size_t)cx * 4) == fill);
		assert(*(const uint32_t *)(base + (size_t)cy * buf->pitch + (size_t)(cx - r) * 4) == fill);
		assert(*(const uint32_t *)(base + (size_t)cy * buf->pitch + (size_t)(cx + r) * 4) == fill);
		assert(*(const uint32_t *)(base + (size_t)(cy - r) * buf->pitch + (size_t)cx * 4) == fill);
		assert(*(const uint32_t *)(base + (size_t)(cy + r) * buf->pitch + (size_t)cx * 4) == fill);

		/* Strictly interior pixels must all be filled. */
		for (int32_t dy = -r; dy <= r; ++dy) {
			for (int32_t dx = -r; dx <= r; ++dx) {
				if (dx * dx + dy * dy < r * r) {
					uint32_t px = *(const uint32_t *)(base + (size_t)(cy + dy) * buf->pitch + (size_t)(cx + dx) * 4);
					assert(px == fill);
				}
			}
		}

		/* Far corners of the bounding square must stay empty for r >= 2. */
		if (r >= 2) {
			assert(*(const uint32_t *)(base + (size_t)(cy - r) * buf->pitch + (size_t)(cx - r) * 4) == 0);
			assert(*(const uint32_t *)(base + (size_t)(cy - r) * buf->pitch + (size_t)(cx + r) * 4) == 0);
			assert(*(const uint32_t *)(base + (size_t)(cy + r) * buf->pitch + (size_t)(cx - r) * 4) == 0);
			assert(*(const uint32_t *)(base + (size_t)(cy + r) * buf->pitch + (size_t)(cx + r) * 4) == 0);
		}
		assert(wld_unmap(buf));
	}

	wld_buffer_unreference(buf);
	wld_destroy_renderer(renderer);
}

/* --- WLDSECONDPASS-8: font context smoke check (headless-safe) --- */

static void
test_font_context(void)
{
	struct wld_font_context *fctx = wld_font_create_context();
	if (!fctx)
		return;

	struct wld_font *font = wld_font_open_name(fctx, "sans");
	if (font) {
		struct wld_extents extents = { 0 };
		wld_font_text_extents(font, "Hi", &extents);
		wld_font_close(font);
	}
	wld_font_destroy_context(fctx);
}

int
main(void)
{
	test_buffer_refcount();
	test_colors();
	test_filled_circle();
	test_font_context();
	puts("wld_test: refcount, colors, filled circle and font context passed");
	return 0;
}
