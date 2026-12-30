/*
 * WebP images, decoded by libwebp. Animated WebP needs the demuxer
 * library and is left out: the decoder refuses it.
 *
 * Copyright (C) 2026 Christophe Lincoln <pankso@slitaz.org>
 * Written with the assistance of Claude (Anthropic) and Opencode.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdlib.h>
#include <string.h>
#include <decode.h>	/* pkg-config gives .../include/webp */

#include <soie/ext.h>

static unsigned char *decode(void *data, const unsigned char *bytes,
	size_t len, int *w, int *h)
{
	uint8_t *px, *out;
	size_t size;

	(void)data;
	if (len < 16 || memcmp(bytes, "RIFF", 4) ||
	    memcmp(bytes + 8, "WEBP", 4))
		return NULL;
	/* the engine's limit for any image, before decoding */
	if (!WebPGetInfo(bytes, len, w, h) || *w <= 0 || *h <= 0 ||
	    *w > 16384 || *h > 16384)
		return NULL;
	px = WebPDecodeRGBA(bytes, len, w, h);
	if (!px)
		return NULL;
	/* libwebp's buffer must go back through WebPFree() */
	size = (size_t)*w * (size_t)*h * 4;
	out = malloc(size);
	if (out)
		memcpy(out, px, size);
	WebPFree(px);
	return out;
}

static int size(void *data, const unsigned char *bytes, size_t len, int *w,
	int *h)
{
	WebPBitstreamFeatures f;

	(void)data;
	if (len < 16 || memcmp(bytes, "RIFF", 4) ||
	    memcmp(bytes + 8, "WEBP", 4) ||
	    WebPGetFeatures(bytes, len, &f) != VP8_STATUS_OK ||
	    f.has_animation)
		return 0;
	*w = f.width;
	*h = f.height;
	return 1;
}

static unsigned char *decode_small(void *data, const unsigned char *bytes,
	size_t len, int w, int h)
{
	WebPDecoderConfig c;
	unsigned char *out;
	int fw, fh;

	/* libwebp would mix the colour of clear pixels into the others: the
	 * engine shrinks those with an alpha itself */
	if (!size(data, bytes, len, &fw, &fh) || !WebPInitDecoderConfig(&c) ||
	    WebPGetFeatures(bytes, len, &c.input) != VP8_STATUS_OK ||
	    c.input.has_alpha)
		return NULL;
	if (!(out = malloc((size_t)w * (size_t)h * 4)))
		return NULL;
	c.options.use_scaling = 1;
	c.options.scaled_width = w;
	c.options.scaled_height = h;
	c.output.colorspace = MODE_RGBA;
	c.output.is_external_memory = 1;
	c.output.u.RGBA.rgba = out;
	c.output.u.RGBA.stride = w * 4;
	c.output.u.RGBA.size = (size_t)w * (size_t)h * 4;
	if (WebPDecode(bytes, len, &c) != VP8_STATUS_OK) {
		free(out);
		return NULL;
	}
	return out;
}

static struct soie_ext_image hooks = {
	{ SOIE_EXT_ABI, sizeof(hooks), SOIE_EXT_IMAGE, "webp", NULL },
	decode, size, decode_small
};

int soie_ext_init(void)
{
	return soie_ext_register(&hooks.base);
}
