/* wld: font.c
 *
 * Copyright (c) 2013, 2014 Michael Forney
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "wld-private.h"

#include <fontconfig/fcfreetype.h>
#include <math.h>

static uint64_t next_glyph_serial;

static uint32_t
clamp_f26dot6_to_u32(FT_Pos value)
{
	if (value <= 0)
		return 0;
	FT_Pos px = value >> 6;
	if (px > (FT_Pos)UINT32_MAX)
		return UINT32_MAX;
	return (uint32_t)px;
}

static uint16_t
clamp_f26dot6_to_u16(FT_Pos value)
{
	if (value <= 0)
		return 0;
	FT_Pos px = value >> 6;
	if (px > UINT16_MAX)
		return UINT16_MAX;
	return (uint16_t)px;
}

static int16_t
clamp_int_to_i16(FT_Int value)
{
	if (value < INT16_MIN)
		return INT16_MIN;
	if (value > INT16_MAX)
		return INT16_MAX;
	return (int16_t)value;
}

static void
font_context_unref(struct wld_font_context *context)
{
	if (!context)
		return;
	if (context->ref == 0) {
		fprintf(stderr, "wld: font context unref called with zero refcount\n");
		return;
	}
	if (--context->ref > 0)
		return;
	FT_Done_FreeType(context->library);
	free(context);
}

EXPORT
struct wld_font_context *
wld_font_create_context()
{
	struct wld_font_context *context;

	context = malloc(sizeof *context);

	if (!context)
		goto error0;

	if (FT_Init_FreeType(&context->library) != 0) {
		DEBUG("Failed to initialize FreeType library\n");

		goto error1;
	}

	context->ref = 1;
	return context;

error1:
	free(context);
error0:
	return NULL;
}

EXPORT
void
wld_font_destroy_context(struct wld_font_context *context)
{
	font_context_unref(context);
}

EXPORT
struct wld_font *
wld_font_open_name(struct wld_font_context *context, const char *name)
{
	FcPattern *pattern, *match;
	FcResult result;

	if (!context || !name)
		return NULL;

	DEBUG("Opening font with name: %s\n", name);

	pattern = FcNameParse((const FcChar8 *)name);
	if (!pattern) return NULL;
	FcConfigSubstitute(NULL, pattern, FcMatchPattern);
	FcDefaultSubstitute(pattern);

	match = FcFontMatch(NULL, pattern, &result);
	FcPatternDestroy(pattern);

	if (!match)
		return NULL;

	struct wld_font *font = wld_font_open_pattern(context, match);
	FcPatternDestroy(match);
	return font;
}

EXPORT
struct wld_font *
wld_font_open_pattern(struct wld_font_context *context, FcPattern *match)
{
	char *filename;
	struct font *font;
	FcResult result;
	double pixel_size = 12, aspect = 1;

	if (!context || !match)
		return NULL;

	font = malloc(sizeof *font);

	if (!font)
		goto error0;

	font->context = context;

	result = FcPatternGetString(match, FC_FILE, 0, (FcChar8 **)&filename);

	if (result == FcResultMatch) {
		FT_Error error;

		DEBUG("Loading font file: %s\n", filename);

		int face_index = 0;
		FcPatternGetInteger(match, FC_INDEX, 0, &face_index);
		error = FT_New_Face(context->library, filename, face_index, &font->face);

		if (error == 0)
			goto load_face;
	}

	result = FcPatternGetFTFace(match, FC_FT_FACE, 0, &font->face);

	if (result != FcResultMatch) {
		DEBUG("Couldn't determine font filename or FreeType face\n");
		goto error1;
	}
	if (FT_Reference_Face(font->face) != 0) goto error1;

load_face:
	result = FcPatternGetDouble(match, FC_PIXEL_SIZE, 0, &pixel_size);
	if (result != FcResultMatch) {
		double point_size = 0.0;
		if (FcPatternGetDouble(match, FC_SIZE, 0, &point_size) == FcResultMatch) {
			double dpi = 96.0;
			if (FcPatternGetDouble(match, FC_DPI, 0, &dpi) != FcResultMatch ||
			    !isfinite(dpi) || dpi <= 0.0)
				dpi = 96.0;
#ifdef FC_RESOLUTION
			else {
				double res = dpi;
				if (FcPatternGetDouble(match, FC_RESOLUTION, 0, &res) == FcResultMatch &&
				    isfinite(res) && res > 0.0)
					dpi = res;
			}
#endif
			pixel_size = point_size * dpi / 72.0;
		} else {
			pixel_size = 12.0;
		}
	}

	result = FcPatternGetDouble(match, FC_ASPECT, 0, &aspect);
	if (result != FcResultMatch)
		aspect = 1.0;
	if (!isfinite(pixel_size) || !isfinite(aspect) || pixel_size <= 0 ||
	    aspect <= 0 || pixel_size > 4096 || pixel_size * aspect > 4096)
		goto error_face;

	if (font->face->face_flags & FT_FACE_FLAG_SCALABLE) {
		FT_F26Dot6 width, height;

		width = (FT_F26Dot6)(pixel_size * 64);
		height = (FT_F26Dot6)(pixel_size * aspect * 64);

		if (FT_Set_Char_Size(font->face, width, height, 0, 0) != 0) goto error_face;
	} else {
		if (FT_Set_Pixel_Sizes(font->face, (unsigned int)pixel_size,
		                      (unsigned int)(pixel_size * aspect)) != 0) goto error_face;
	}

	FT_Pos descender = font->face->size->metrics.descender;
	FT_Pos neg_descender = (descender < 0)
	    ? (descender == LONG_MIN ? LONG_MAX : -descender)
	    : 0;
	font->base.ascent = clamp_f26dot6_to_u32(font->face->size->metrics.ascender);
	font->base.descent = clamp_f26dot6_to_u32(neg_descender);
	if (font->base.ascent > UINT32_MAX - font->base.descent)
		font->base.height = UINT32_MAX;
	else
		font->base.height = font->base.ascent + font->base.descent;
	font->base.max_advance = clamp_f26dot6_to_u32(font->face->size->metrics.max_advance);

	if (font->face->num_glyphs < 0 ||
	    (uint64_t)font->face->num_glyphs > SIZE_MAX / sizeof(struct glyph *))
		goto error_face;
	if (font->face->num_glyphs == 0) {
		font->glyphs = NULL;
	} else {
		font->glyphs = calloc((size_t)font->face->num_glyphs, sizeof(struct glyph *));
		if (!font->glyphs) goto error_face;
	}

	++context->ref;
	return &font->base;

error_face:
	FT_Done_Face(font->face);
error1:
	free(font);
error0:
	return NULL;
}

EXPORT
void
wld_font_close(struct wld_font *font_base)
{
	struct font *font = (void *)font_base;

	if (!font)
		return;

	struct wld_font_context *context = font->context;
	if (font->glyphs) {
		for (FT_Long i = 0; i < font->face->num_glyphs; ++i) {
			struct glyph *glyph = font->glyphs[i];
			if (!glyph) continue;
			FT_Bitmap_Done(context->library, &glyph->bitmap);
			free(glyph);
		}
		free(font->glyphs);
	}
	FT_Done_Face(font->face);
	free(font);
	font_context_unref(context);
}

bool
font_ensure_glyph(struct font *font, FT_UInt glyph_index)
{
	if (!font || !font->face || !font->glyphs ||
	    glyph_index == 0 || font->face->num_glyphs <= 0 ||
	    (FT_ULong)glyph_index >= (FT_ULong)font->face->num_glyphs)
		return false;

	if (!font->glyphs[glyph_index]) {
		struct glyph *glyph;

		glyph = malloc(sizeof *glyph);

		if (!glyph)
			return false;

		if (FT_Load_Glyph(font->face, glyph_index,
		                  FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) {
			free(glyph); return false;
		}

		FT_Bitmap_New(&glyph->bitmap);

		if (FT_Bitmap_Copy(font->context->library,
		                   &font->face->glyph->bitmap, &glyph->bitmap) != 0) {
			FT_Bitmap_Done(font->context->library, &glyph->bitmap);
			free(glyph); return false;
		}
		glyph->serial = ++next_glyph_serial;

		FT_Int bitmap_top = font->face->glyph->bitmap_top;
		FT_Int neg_bitmap_top = bitmap_top == INT_MIN ? INT_MAX : -bitmap_top;
		glyph->advance = clamp_f26dot6_to_u16(font->face->glyph->metrics.horiAdvance);
		glyph->x = clamp_int_to_i16(font->face->glyph->bitmap_left);
		glyph->y = clamp_int_to_i16(neg_bitmap_top);

		font->glyphs[glyph_index] = glyph;
	}

	return true;
}

EXPORT
bool
wld_font_ensure_char(struct wld_font *font_base, uint32_t character)
{
	struct font *font = (void *)font_base;
	FT_UInt glyph_index;

	if (!font || !font->face)
		return false;

	glyph_index = FT_Get_Char_Index(font->face, character);

	return font_ensure_glyph(font, glyph_index);
}

EXPORT
void
wld_font_text_extents_n(struct wld_font *font_base,
                        const char *text, int32_t length,
                        struct wld_extents *extents)
{
	struct font *font = (void *)font_base;
	int ret;
	uint32_t c;
	FT_UInt glyph_index;

	if (!extents)
		return;
	extents->advance = 0;
	if (!font || !font->face || !text || length <= 0)
		return;

	while (length > 0 &&
	       (ret = FcUtf8ToUcs4((const FcChar8 *)text, &c, length)) > 0 &&
	       c != '\0') {
		length -= ret;
		text += ret;
		glyph_index = FT_Get_Char_Index(font->face, c);

		if (!font_ensure_glyph(font, glyph_index))
			continue;

		uint16_t adv = font->glyphs[glyph_index]->advance;
		if (extents->advance > UINT32_MAX - adv)
			extents->advance = UINT32_MAX;
		else
			extents->advance += adv;
	}
}
