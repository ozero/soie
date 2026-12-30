/*
 * The fronts' common part (front.h): the toolbar and find bar are
 * little HTML pages rendered by Soie, the status line too; the page
 * view is the shell's. A redraw paints only what changed: the toolbar
 * alone, a page scrolled moved and its new band painted, the bars over
 * the page with the page again under where they were.
 *
 * Copyright (C) 2026 Christophe Lincoln <pankso@slitaz.org>
 * Written with the assistance of Claude (Anthropic) and Opencode.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <soie/soie.h>
#include "shell.h"
#include "front.h"

#define BAR 34			/* toolbar height */
#define FINDH 28		/* find bar height */
#define SB 10			/* scroll bar width */
#define STATUSH 22		/* status line height */

/* The buttons' icons are drawn, 16 px in the middle of the button: a
 * glyph sits where its font puts it in the line, and a font may lack it */
#define ICON "<svg width=16 height=16>"

static const char chrome_html[] =
	"<!DOCTYPE html><style>"
	"body{margin:0;font:14px sans-serif;background:#dfe1e5;"
	"border-bottom:1px solid #aaa;height:33px}"
	"table{width:100%;border-spacing:4px;border-collapse:separate}"
	"td{padding:0;vertical-align:middle}"
	"button{width:28px;height:26px;padding:0;"
	"border:1px solid #999;border-radius:4px;background:#f6f6f6}"
	"svg{display:block;margin:4px auto;fill:currentColor}"
	".s{fill:none;stroke:currentColor}"
	"input{width:100%;box-sizing:border-box;height:26px;padding:3px 6px;"
	"border:1px solid #999;border-radius:13px;background:white;"
	"font:14px sans-serif}"
	"@media(prefers-color-scheme:dark){body{background:#2b2b2b;"
	"border-color:#111}button{background:#3a3a3a;border-color:#555;"
	"color:#ddd}input{background:#1e1e1e;border-color:#555;color:#eee}}"
	"</style><table><tr>"
	"<td style=width:28px><button id=back>" ICON
	"<path d='M12 2L3 8l9 6z'/></svg></button>"
	"<td style=width:28px><button id=fwd>" ICON
	"<path d='M4 2l9 6-9 6z'/></svg></button>"
	"<td style=width:28px><button id=reload>" ICON
	"<path class=s stroke-width=1.7 d='M12.3 10.5A5 5 0 1 1 11.5 4.5'/>"
	"<path d='M13.7 2.3v4.3H9.4z'/></svg></button>"
	"<td><input id=url>"
	"<td style=width:28px><button id=history>" ICON
	"<circle class=s cx=8 cy=8 r=6 stroke-width=1.6 />"
	"<path class=s stroke-width=1.6 d='M8 4.2V8l2.8 1.8'/></svg></button>"
	"<td style=width:28px><button id=settings>" ICON
	"<circle class=s cx=8 cy=8 r=3.4 stroke-width=1.8 />"
	"<path class=s stroke-width=2.2 d='M8 2v2.2M8 11.8V14M2 8h2.2M11.8 8H14"
	"M3.76 3.76l1.5 1.5M10.74 10.74l1.5 1.5M12.24 3.76l-1.5 1.5"
	"M5.26 10.74l-1.5 1.5'/></svg></button>"
	"</table>";

static const char find_html[] =
	"<!DOCTYPE html><style>"
	"body{margin:0;font:13px sans-serif;background:#dfe1e5;"
	"border-top:1px solid #aaa;border-right:1px solid #aaa;height:27px}"
	"table{width:100%;border-spacing:4px;border-collapse:separate}"
	"td{padding:0;vertical-align:middle;white-space:nowrap}"
	"input{width:100%;box-sizing:border-box;height:20px;padding:1px 5px;"
	"border:1px solid #999;border-radius:3px;background:white;"
	"font:13px sans-serif}#n{padding:0 4px;color:#444}"
	"@media(prefers-color-scheme:dark){body{background:#2b2b2b;"
	"color:#ddd;border-color:#111}input{background:#1e1e1e;"
	"border-color:#555;color:#eee}#n{color:#aaa}}"
	"</style><table><tr><td style=width:3em>Find"
	"<td><input id=find value=\"\"><td id=n style=width:7em></table>";

static int no_js;		/* -s, for the windows opened from here too */
static const char *prog = "soie", *start = SHELL_HOME;
static int fd = -1;
static shell *sh;		/* the window's page view */

/* The window's pixels */
static unsigned char *px;
/* front_layers(): the page's ring, NULL without */
static unsigned char *ring;
static front_page_fn *page_fn;
static front_over_fn *over_fn;
static front_page_buf_fn *page_buf_fn;
static front_fixed_fn *fixed_fn;
static unsigned char *fixed_buf[2];
static size_t fixed_cap[2];
static int fixed_rect[2][4], fixed_n;
static const void *fixed_doc;
static unsigned long fixed_gen, fixed_scr;
static int win_w = 1024, win_h = 768, stride, bgra;

static soie_node *chrome, *findbar;
/* The bars' colours follow the desktop's, as the page's do */
static soie_style_options bars;
/* Text fields of the front: none, the address, the find bar */
enum { F_NONE, F_URL, F_FIND };
static int field;
/* Their carets, and the other ends of their selections */
static int url_caret, url_anchor;
static int find_on, find_caret, find_anchor, find_n, find_cur;
static char status[4096];
static int drag = -1;		/* scroll bar thumb grabbed, at that offset */
static int selecting;		/* button 1 down on the page */
static int paste_go;		/* the address pasted next is opened */
static int url_drag, url_from, url_x;	/* ...on the address: 1, 2 once it
				 * moved; the offset and x it began at */

/*
 * What to paint again: the toolbar, the whole page view, the find
 * bar's content. The rest is found at the redraw: the page scrolled,
 * the thumb and the status line changed.
 */
enum { D_CHROME = 1, D_PAGE = 2, D_FIND = 4, D_ALL = 7,
	D_CHANGED = 8 };	/* the page changed: its damage, if known */
static int dirty = D_ALL;
/* Rects shown at the end of the redraw, rects of page painted during
 * it (the bars over them are painted again) */
#define NRECT 8
static int shown[NRECT][4], nshown, fresh[NRECT][4], nfresh;
/* The bars over the page as they were painted: the scroll bar's thumb
 * and its shade; at the bottom left the find bar, or the status line
 * and its text */
static struct over {
	int on, at[4], shade;
	char text[sizeof(status)];
} thumb_o, low_o;
/*
 * The menu of the right button (the IS01's Menu key): what can be done
 * with what is under the pointer. A little page as the bars, over them
 * and the view; while it is open the keys and the buttons are its own.
 */
enum { M_HERE, M_WINDOW, M_LINK, M_IMAGE, M_IMAGE_URL, M_CUT, M_COPY,
	M_PASTE, M_PASTE_GO, M_ALL, M_SEARCH, M_BACK, M_FWD, M_RELOAD,
	M_FIND, M_ADDRESS, M_JS_ON, M_JS_OFF };
#define MENUW 300
#define ITEM 32			/* an item's height: a finger's */
#define MENU_MAX 14
static struct {
	soie_node *doc;		/* NULL: closed */
	int what[MENU_MAX], n, cur;	/* its items; the one lit, or -1 */
	int at[4], scroll;	/* its place; the page's scroll then */
	int stale;		/* to paint again */
	int gone[4];		/* where one was, to paint over */
	char link[4096], image[4096];
} menu;
/* The status line: its page, its text and width */
static soie_node *sdoc;
static char stext[sizeof(status)];
static int sw;

static soie_node *find_id(soie_node *n, const char *id)
{
	soie_node *c, *r;
	const char *a;

	if (soie_node_get_type(n) == SOIE_ELEMENT &&
	    (a = soie_element_get_attr(n, "id")) && !strcmp(a, id))
		return n;
	for (c = soie_node_first_child(n); c; c = soie_node_next_sibling(c))
		if ((r = find_id(c, id)))
			return r;
	return NULL;
}

static soie_node *ancestor(soie_node *n, const char *tag)
{
	for (; n && soie_node_get_type(n) == SOIE_ELEMENT;
	     n = soie_node_parent(n))
		if (!strcmp(soie_element_name(n), tag))
			return n;
	return NULL;
}

static char *escape_html(const char *s)
{
	size_t n = strlen(s), i, k = 0;
	char *o = malloc(n * 6 + 1);

	if (!o)
		abort();
	for (i = 0; i < n; i++) {
		const char *r = s[i] == '<' ? "&lt;" : s[i] == '&' ? "&amp;" :
			s[i] == '>' ? "&gt;" : NULL;

		if (r) {
			strcpy(o + k, r);
			k += strlen(r);
		} else {
			o[k++] = s[i];
		}
	}
	o[k] = '\0';
	return o;
}

/* Bars */

static int find_w(void)
{
	return win_w < 460 ? win_w : 460;
}

static void chrome_update(void)
{
	soie_style_document(chrome, &bars);
	soie_layout_document(chrome, win_w, BAR);
	soie_set_focus_range(chrome, field == F_URL ? find_id(chrome, "url") :
		NULL, url_anchor, url_caret);
	dirty |= D_CHROME;
}

static void find_update(void)
{
	soie_node *n = find_id(findbar, "n"), *t;
	const char *v = soie_element_get_attr(find_id(findbar, "find"),
		"value");
	char buf[64] = "";

	while ((t = soie_node_first_child(n)))
	{
		soie_node_remove(t);
		soie_node_free(t);
	}
	if (v && *v) {
		if (find_n)
			snprintf(buf, sizeof(buf), "%d of %d", find_cur,
				find_n);
		else
			snprintf(buf, sizeof(buf), "not found");
	}
	soie_node_append(n, soie_text_new(findbar, buf, strlen(buf)));
	soie_style_document(findbar, &bars);
	soie_layout_document(findbar, find_w(), FINDH);
	soie_set_focus_range(findbar, field == F_FIND ? find_id(findbar,
		"find") : NULL, find_anchor, find_caret);
	dirty |= D_FIND;
}

static void find_close(void)
{
	find_on = 0;
	if (field == F_FIND)
		field = F_NONE;
	shell_find(sh, NULL, 0, &find_cur);
	dirty |= D_PAGE;
}

/* Search again for what the find bar holds: dir as shell_find(sh). */
static void find_go(int dir)
{
	find_n = shell_find(sh, soie_element_get_attr(find_id(findbar, "find"),
		"value"), dir, &find_cur);
	find_update();
	dirty |= D_PAGE;
}

/* Front calls of the shell */

static void ui_title(void *data, const char *title)
{
	(void)data;
	tk_title(title);
}

static void ui_address(void *data, const char *url)
{
	(void)data;
	soie_element_set_attr(find_id(chrome, "url"), "value", url);
	if (field == F_URL)
		field = F_NONE;
	if (px)
		chrome_update();
}

static void ui_alert(void *data, const char *text)
{
	(void)data;
	snprintf(status, sizeof(status), "%s", text);
}

static void spawn(const char *url);

/* A new window: another process, as Ctrl+N */
static void ui_open(void *data, const char *url)
{
	(void)data;
	spawn(url);
}

/* about:settings changed them: the zoom and the colours here */
static void ui_settings(void *data)
{
	(void)data;
	shell_zoom(sh, (float)shell_settings()->zoom / 100);
	front_focus();
	dirty |= D_ALL;
}

/* Downloads go to ~/Downloads, said on the status line (alert) */
static const struct shell_ui ui = { ui_title, ui_address, ui_alert,
	ui_open, NULL, ui_settings };

/* Drawing */

static void paint(soie_node *doc, unsigned char *p, int w, int h)
{
	if (bgra)
		soie_paint_bgra(doc, p, w, h, stride, 0, 0);
	else
		soie_paint(doc, p, w, h, stride, 0, 0);
}

static unsigned char *at(int x, int y)
{
	return px + (size_t)y * (size_t)stride + (size_t)x * 4;
}

static int meets(const int *a, const int *b)
{
	return a[0] < b[0] + b[2] && b[0] < a[0] + a[2] &&
		a[1] < b[1] + b[3] && b[1] < a[1] + a[3];
}

/* Add the rect to a list, clipped to the window; a full list becomes
 * one rect, the union of all. */
static void add(int (*list)[4], int *n, int x, int y, int w, int h)
{
	int i;

	if (x < 0) {
		w += x;
		x = 0;
	}
	if (y < 0) {
		h += y;
		y = 0;
	}
	if (x + w > win_w)
		w = win_w - x;
	if (y + h > win_h)
		h = win_h - y;
	if (w <= 0 || h <= 0)
		return;
	if (*n == NRECT) {
		for (i = 1; i < NRECT; i++) {
			int x1 = list[0][0] + list[0][2], y1 = list[0][1] +
				list[0][3];

			if (list[i][0] < list[0][0])
				list[0][0] = list[i][0];
			if (list[i][1] < list[0][1])
				list[0][1] = list[i][1];
			if (list[i][0] + list[i][2] > x1)
				x1 = list[i][0] + list[i][2];
			if (list[i][1] + list[i][3] > y1)
				y1 = list[i][1] + list[i][3];
			list[0][2] = x1 - list[0][0];
			list[0][3] = y1 - list[0][1];
		}
		*n = 1;
	}
	list[*n][0] = x;
	list[*n][1] = y;
	list[*n][2] = w;
	list[*n][3] = h;
	(*n)++;
}

/* The page again in a rect of the window, under the bars */
static void page_rect(int x, int y, int w, int h)
{
	if (y < BAR) {
		h -= BAR - y;
		y = BAR;
	}
	if (x < 0) {
		w += x;
		x = 0;
	}
	if (x + w > win_w)
		w = win_w - x;
	if (y + h > win_h)
		h = win_h - y;
	if (w <= 0 || h <= 0)
		return;
	shell_paint_rect(sh, at(0, BAR), stride, x, y - BAR, w, h);
	add(fresh, &nfresh, x, y, w, h);
	add(shown, &nshown, x, y, w, h);
}

/* Whether the page was painted again where r is */
static int repainted(const int *r)
{
	int i;

	for (i = 0; i < nfresh; i++)
		if (meets(fresh[i], r))
			return 1;
	return 0;
}

/* The scroll bar's thumb: 0 when the page fits the view. */
static int thumb(int *y, int *h)
{
	int scroll, height, view;

	shell_view(sh, &scroll, &height, &view);
	if (height <= view || view <= 0)
		return 0;
	*h = (int)((double)view * view / height);
	if (*h < 24)
		*h = 24;
	*y = BAR + (int)((double)scroll * (view - *h) / (height - view));
	return 1;
}

/* The bars over the page as they are to be now */
static void overlays_now(struct over *t, struct over *l)
{
	const char *loading;
	int ty, th;

	memset(t, 0, sizeof(*t));
	if (thumb(&ty, &th)) {
		t->on = 1;
		t->at[0] = win_w - SB + 2;
		t->at[1] = ty;
		t->at[2] = SB - 4;
		t->at[3] = th < win_h - ty ? th : win_h - ty;
		t->shade = drag >= 0 ? 90 : 140;
	}
	memset(l, 0, sizeof(*l));
	if (find_on) {
		l->on = 1;
		l->at[0] = 0;
		l->at[1] = win_h - FINDH;
		l->at[2] = find_w();
		l->at[3] = FINDH;
	} else if (*status || shell_loading(sh, &loading)) {
		/* the hovered link, or the loading, bottom left */
		l->on = 2;
		l->at[0] = 0;
		l->at[1] = win_h - STATUSH;
		l->at[2] = win_w / 2;
		l->at[3] = STATUSH;
		snprintf(l->text, sizeof(l->text), "%s", *status ? status :
			loading);
	}
}

static void paint_low(const struct over *l)
{
	if (l->on == 1) {
		paint(findbar, at(0, l->at[1]), l->at[2], l->at[3]);
		return;
	}
	if (!sdoc || strcmp(l->text, stext) || l->at[2] != sw) {
		char html[sizeof(l->text) + 200];

		if (sdoc)
			soie_node_free(sdoc);
		snprintf(html, sizeof(html), "<style>body{margin:0;"
			"font:12px sans-serif;background:#f0f0f0;border:1px "
			"solid #aaa;padding:3px;white-space:nowrap;"
			"overflow:hidden}@media(prefers-color-scheme:dark){"
			"body{background:#2b2b2b;border-color:#555;"
			"color:#ddd}}</style>%s", l->text);
		sdoc = soie_html_parse(html, strlen(html), NULL);
		soie_style_document(sdoc, &bars);
		soie_layout_document(sdoc, l->at[2], l->at[3]);
		strcpy(stext, l->text);
		sw = l->at[2];
	}
	paint(sdoc, at(0, l->at[1]), l->at[2], l->at[3]);
}

/*
 * The thumb and the bottom bar: what changed is painted, the page again
 * under where it was; what the page covered is painted again, and the
 * bottom bar after the thumb, over it.
 */
static void overlays(void)
{
	struct over t, l;
	int ct, cl, y, x;

	overlays_now(&t, &l);
	ct = t.on != thumb_o.on || (t.on && (memcmp(t.at, thumb_o.at,
		sizeof(t.at)) || t.shade != thumb_o.shade));
	cl = l.on != low_o.on || (l.on && (memcmp(l.at, low_o.at,
		sizeof(l.at)) || strcmp(l.text, low_o.text) || (l.on == 1 &&
		(dirty & D_FIND))));
	if (ct && thumb_o.on)
		page_rect(thumb_o.at[0], thumb_o.at[1], thumb_o.at[2],
			thumb_o.at[3]);
	if (cl && low_o.on)
		page_rect(low_o.at[0], low_o.at[1], low_o.at[2], low_o.at[3]);
	ct = ct || (t.on && repainted(t.at));
	cl = cl || (l.on && repainted(l.at)) || (ct && l.on && t.on &&
		meets(t.at, l.at));
	if (ct && t.on) {
		for (y = t.at[1]; y < t.at[1] + t.at[3]; y++)
			for (x = t.at[0]; x < t.at[0] + t.at[2]; x++) {
				unsigned char *p = at(x, y);

				p[0] = p[1] = p[2] = (unsigned char)t.shade;
			}
		add(shown, &nshown, t.at[0], t.at[1], t.at[2], t.at[3]);
	}
	if (cl && l.on) {
		paint_low(&l);
		add(shown, &nshown, l.at[0], l.at[1], l.at[2], l.at[3]);
	}
	thumb_o = t;
	low_o = l;
}

static void page_report(void)
{
	int r[NRECT][4], n = shell_ring_rects(sh, r);

	page_fn((const int (*)[4])r, n, shell_ring_row(sh));
}

/*
 * paint_frame() with the page apart: nothing is under the bars but what
 * the compositor puts there, so they are painted when they change, never
 * the page for them.
 */
static int rect_hit_xywh(const int *a, const int *b)
{
	return a[0] < b[0] + b[2] && b[0] < a[0] + a[2] &&
		a[1] < b[1] + b[3] && b[1] < a[1] + a[3];
}

static void fixed_update(int did_scroll, const int (*chg)[4], int chg_n)
{
	int cur[2][4], n, i, k;
	const void *doc;
	unsigned long gen, scr;

	if (!fixed_fn)
		return;
	n = shell_fixed_info(sh, cur, 2, &doc, &gen, &scr);
	if (did_scroll && doc == fixed_doc && gen == fixed_gen &&
	    scr == fixed_scr && n == fixed_n &&
	    (!n || !memcmp(cur, fixed_rect, (size_t)n * sizeof(cur[0]))))
		return;
	for (i = 0; i < n; i++) {
		int w = cur[i][2], h = cur[i][3], need = 1;
		size_t sz = (size_t)w * (size_t)h * 4;

		if (chg_n >= 0 && doc == fixed_doc && i < fixed_n &&
		    !memcmp(cur[i], fixed_rect[i], sizeof(cur[i]))) {
			need = 0;
			for (k = 0; k < chg_n; k++)
				if (rect_hit_xywh(chg[k], cur[i])) {
					need = 1;
					break;
				}
		}
		if (!need)
			continue;
		if (sz > fixed_cap[i]) {
			fixed_buf[i] = realloc(fixed_buf[i], sz);
			if (!fixed_buf[i])
				abort();
			fixed_cap[i] = sz;
		}
		if (!shell_paint_fixed(sh, i, fixed_buf[i], w, h, w * 4,
		    cur[i][0], cur[i][1]))
			fixed_fn(i, cur[i][0], cur[i][1] + BAR, w, h,
				fixed_buf[i], w * 4);
		else
			fixed_fn(i, 0, 0, 0, 0, NULL, 0);
	}
	for (i = n; i < fixed_n; i++)
		fixed_fn(i, 0, 0, 0, 0, NULL, 0);
	fixed_n = n;
	fixed_doc = doc;
	fixed_gen = gen;
	fixed_scr = scr;
	if (n > 0)
		memcpy(fixed_rect, cur, (size_t)n * sizeof(cur[0]));
}

static void paint_layers(void)
{
	static const int none[4];
	static int menu_up;
	struct over t, l;
	int r[NRECT][4], dy, x, y, page_deferred = 0, did_scroll = 0, chg_n = -1;

	memset(menu.gone, 0, sizeof(menu.gone));
	if (dirty & D_CHROME) {
		paint(chrome, px, win_w, BAR);
		add(shown, &nshown, 0, 0, win_w, BAR);
	}
	/* shell_paint*() write in the ring whatever they are given */
	if (page_buf_fn) {
		unsigned char *dst = page_buf_fn();

		if (dst) {
			ring = dst;
			shell_ring_buf(sh, dst);
		} else {
			page_deferred = 1;
			goto bars;
		}
	}
	if (!(dirty & D_PAGE) && (dirty & D_CHANGED) &&
	    (chg_n = shell_paint_changed(sh, ring, stride, r, NRECT)) >= 0)
		;
	else if ((dirty & (D_PAGE | D_CHANGED)) ||
	    !shell_paint_scroll(sh, ring, stride, &dy)) {
		chg_n = -1;
		shell_paint(sh, ring, stride);
	} else {
		did_scroll = 1;
	}
	page_report();
	fixed_update(did_scroll, (const int (*)[4])r, chg_n);
bars:
	overlays_now(&t, &l);
	if (memcmp(&t, &thumb_o, sizeof(t))) {
		int changed = t.on && (!thumb_o.on || t.at[3] != thumb_o.at[3]
			|| t.shade != thumb_o.shade);
		const int *a = t.on ? t.at : none;

		if (changed)
			for (y = a[1]; y < a[1] + a[3]; y++)
				for (x = a[0]; x < a[0] + a[2]; x++) {
					unsigned char *p = at(x, y);

					p[0] = p[1] = p[2] =
						(unsigned char)t.shade;
				}
		over_fn(0, a[0], a[1], a[2], a[3], changed);
		thumb_o = t;
	}
	if (memcmp(&l, &low_o, sizeof(l)) || (l.on == 1 && (dirty & D_FIND))) {
		const int *a = l.on ? l.at : none;

		if (l.on)
			paint_low(&l);
		over_fn(1, a[0], a[1], a[2], a[3], l.on != 0);
		low_o = l;
	}
	if (menu.doc && menu.stale) {
		paint(menu.doc, at(menu.at[0], menu.at[1]), menu.at[2],
			menu.at[3]);
		over_fn(2, menu.at[0], menu.at[1], menu.at[2], menu.at[3], 1);
		menu.stale = 0;
		menu_up = 1;
	} else if (!menu.doc && menu_up) {
		over_fn(2, 0, 0, 0, 0, 0);
		menu_up = 0;
	}
	if (page_deferred)
		dirty &= D_PAGE | D_CHANGED;
	else
		dirty = 0;
}

/* Paint what changed into px, its rects in shown. */
static void paint_frame(void)
{
	int dy, all = 1, n, i, r[NRECT][4], was[4];

	nfresh = 0;
	if (ring) {
		paint_layers();
		return;
	}
	memcpy(was, menu.gone, sizeof(was));
	memset(menu.gone, 0, sizeof(menu.gone));
	if (was[2] && was[1] < BAR)
		dirty |= D_CHROME;
	if (menu.doc) {
		/* the page moved under it: not to be moved with it */
		shell_view(sh, &i, &n, &dy);
		if (i != menu.scroll)
			dirty |= D_PAGE;
		menu.scroll = i;
	}
	if (dirty & D_CHROME) {
		paint(chrome, px, win_w, BAR);
		add(shown, &nshown, 0, 0, win_w, BAR);
	}
	if (!(dirty & D_PAGE) && (dirty & D_CHANGED) &&
	    (n = shell_paint_changed(sh, at(0, BAR), stride, r, NRECT)) >= 0) {
		/* what changed only, the bars over it after */
		for (i = 0; i < n; i++) {
			add(fresh, &nfresh, r[i][0], r[i][1] + BAR, r[i][2],
				r[i][3]);
			add(shown, &nshown, r[i][0], r[i][1] + BAR, r[i][2],
				r[i][3]);
		}
		all = 0;
	} else if ((dirty & (D_PAGE | D_CHANGED)) ||
	    !shell_paint_scroll(sh, at(0, BAR), stride, &dy)) {
		shell_paint(sh, at(0, BAR), stride);
	} else if (dy) {
		/* the bars moved with the page: the page under them */
		if (thumb_o.on)
			page_rect(thumb_o.at[0], thumb_o.at[1] - dy,
				thumb_o.at[2], thumb_o.at[3]);
		if (low_o.on)
			page_rect(low_o.at[0], low_o.at[1] - dy, low_o.at[2],
				low_o.at[3]);
	} else {
		all = 0;
	}
	if (all) {
		/* no bar left: the page is everywhere */
		add(fresh, &nfresh, 0, BAR, win_w, win_h - BAR);
		add(shown, &nshown, 0, BAR, win_w, win_h - BAR);
		memset(&thumb_o, 0, sizeof(thumb_o));
		memset(&low_o, 0, sizeof(low_o));
	}
	if (was[2])
		page_rect(was[0], was[1], was[2], was[3]);
	overlays();
	if (menu.doc) {
		for (i = 0; i < nshown && !menu.stale; i++)
			menu.stale = meets(shown[i], menu.at);
		if (menu.stale) {
			paint(menu.doc, at(menu.at[0], menu.at[1]), menu.at[2],
				menu.at[3]);
			add(shown, &nshown, menu.at[0], menu.at[1], menu.at[2],
				menu.at[3]);
		}
		menu.stale = 0;
	}
	dirty = 0;
}

/*
 * $SOIE_DEBUG_PAINT: after each redraw, the window painted whole into
 * another buffer must be the same (2 levels of rounding per channel),
 * but in the players' rect: their frames come from decoding threads.
 */
static void paint_check(void)
{
	static unsigned char *whole;
	static size_t size;
	struct over t = thumb_o, l = low_o;
	unsigned char *keep = px;
	int x, y, k, bad = 0, bx = 0, by = 0, v[4] = { 0, 0, 0, 0 };

	if (size != (size_t)stride * (size_t)win_h) {
		free(whole);
		size = (size_t)stride * (size_t)win_h;
		if (!(whole = malloc(size)))
			abort();
	}
	px = whole;
	dirty = D_ALL;
	memset(&thumb_o, 0, sizeof(thumb_o));
	memset(&low_o, 0, sizeof(low_o));
	paint_frame();
	nshown = 0;
	thumb_o = t;
	low_o = l;
	px = keep;
	if (shell_dirty(sh, &v[0], &v[1], &v[2], &v[3]))
		v[1] += BAR;
	for (y = 0; y < win_h; y++) {
		const unsigned char *w = whole + (size_t)y * (size_t)stride;

		if (!memcmp(at(0, y), w, (size_t)win_w * 4))
			continue;
		for (x = 0; x < win_w; x++)
			for (k = 0; k < 3; k++) {
				int d = at(x, y)[k] - w[x * 4 + k];

				if (x >= v[0] && x < v[0] + v[2] && y >= v[1] &&
				    y < v[1] + v[3])
					break;

				if ((d > 2 || d < -2) && !bad++) {
					bx = x;
					by = y;
				}
			}
	}
	if (bad)
		fprintf(stderr, "soie: partial redraw differs: %d channels, "
			"first at %d,%d\n", bad, bx, by);
}

static void show(void)
{
	static int check = -1;

	/* with layers the page or a bar may have changed, not px */
	if (!nshown && !ring)
		return;
	if (check < 0)
		check = getenv("SOIE_DEBUG_PAINT") != NULL;
	tk_show((const int (*)[4])shown, nshown);
	nshown = 0;
	if (check && !ring)
		paint_check();
}

void front_redraw(void)
{
	if (!px)
		return;
	paint_frame();
	show();
}

void front_expose(void)
{
	if (!px)
		return;
	if (dirty & (D_PAGE | D_CHANGED)) {
		front_redraw();
		return;
	}
	add(shown, &nshown, 0, 0, win_w, win_h);
	show();
}

/* Only the players' rectangle changed (a video frame): the page again
 * there, and the bars over it */
static void redraw_rect(void)
{
	int x, y, w, h;

	if (!px || !shell_dirty(sh, &x, &y, &w, &h))
		return;
	nfresh = 0;
	if (ring) {
		shell_paint_rect(sh, ring, stride, x, y, w, h);
		page_report();
	} else {
		page_rect(x, y + BAR, w, h);
		overlays();
	}
	show();
}

/* Input */

/* The front field that has the keys, NULL without one; its caret and
 * its selection's other end */
static soie_node *front_el(int **anchor, int **caret)
{
	*anchor = field == F_URL ? &url_anchor : &find_anchor;
	*caret = field == F_URL ? &url_caret : &find_caret;
	return field == F_URL ? find_id(chrome, "url") : field == F_FIND ?
		find_id(findbar, "find") : NULL;
}

/* It changed: shown again, the find bar's text looked for */
static void front_edited(void)
{
	if (field == F_URL)
		chrome_update();
	else
		find_go(0);
}

/* The text selected in the front field, malloc()ed; NULL without */
static char *front_selected(void)
{
	int *a, *c, lo, hi, len;
	soie_node *el = front_el(&a, &c);
	const char *v = el ? soie_element_get_attr(el, "value") : NULL;

	if (!v)
		return NULL;
	len = (int)strlen(v);
	lo = *a < *c ? *a : *c;
	hi = *a < *c ? *c : *a;
	hi = hi > len ? len : hi;
	return lo < hi ? strndup(v + lo, (size_t)(hi - lo)) : NULL;
}

/* Type text into the front field, over its selection: line breaks
 * become spaces. */
static void field_insert(const char *text)
{
	int *anchor, *caret;
	soie_node *el = front_el(&anchor, &caret);
	char *t = strdup(text), *p;

	if (!t)
		abort();
	for (p = t; *p; p++)
		if ((unsigned char)*p < 0x20 || *p == 0x7f)
			*p = ' ';
	shell_edit_range(el, anchor, caret, "", t, 0);
	free(t);
}

void front_pasted(int to, const char *text)
{
	int go = paste_go;

	paste_go = 0;
	if (to != F_NONE && to == field) {
		if (go && to == F_URL) {
			url_anchor = 0;
			url_caret = (int)strlen(soie_element_get_attr(find_id(
				chrome, "url"), "value"));
		}
		field_insert(text);
		front_edited();
		if (go && to == F_URL)
			front_key("Enter", "", 0);
	} else if (to == F_NONE) {
		shell_paste(sh, text);
		dirty |= D_PAGE;
	}
}

void front_compose(int del, const char *text)
{
	int *anchor, *caret, len;
	soie_node *el = front_el(&anchor, &caret);
	const char *v;
	char *buf;

	if (!el) {
		shell_compose(sh, del, text);
		dirty |= D_PAGE;
		return;
	}
	if (*anchor != *caret) {
		/* its first text takes the place of the selection */
		if (!*text)
			return;
		shell_edit_range(el, anchor, caret, "Delete", "", 0);
		del = 0;
	}
	v = soie_element_get_attr(el, "value");
	len = v ? (int)strlen(v) : 0;
	if (*caret > len)
		*caret = len;
	if (del > *caret)
		del = *caret;
	if (del > 0) {
		if (!(buf = strdup(v)))
			abort();
		memmove(buf + *caret - del, buf + *caret,
			(size_t)(len - *caret) + 1);
		soie_element_set_attr(el, "value", buf);
		free(buf);
		*caret -= del;
		*anchor = *caret;
	}
	if (*text)
		field_insert(text);
	front_edited();
}

const void *front_field(int *x, int *y, int *w, int *h, int *password)
{
	soie_node *el = field == F_URL ? find_id(chrome, "url") :
		field == F_FIND ? find_id(findbar, "find") : NULL;
	float fx = 0, fy = 0, fw = 0, fh = 0;
	const void *n;

	if (el) {
		*password = 0;
		soie_element_rect(el, &fx, &fy, &fw, &fh);
		*x = (int)fx;
		*y = (int)fy + (field == F_FIND ? win_h - FINDH : 0);
		*w = (int)fw;
		*h = (int)fh;
		return el;
	}
	if ((n = shell_field_at(sh, x, y, w, h, password)))
		*y += BAR;
	return n;
}

/* The page's focused control loses the focus: its caret goes. */
static void blur(void)
{
	shell_blur(sh);
	dirty |= D_PAGE;
}

/* select: the address becomes the primary selection, as if selected */
static void focus_url(int select)
{
	soie_node *u = find_id(chrome, "url");

	field = F_URL;
	blur();
	/* all selected: typing replaces it */
	url_anchor = 0;
	url_caret = (int)strlen(soie_element_get_attr(u, "value"));
	if (select)
		tk_copy(0, soie_element_get_attr(u, "value"));
	chrome_update();
}

static void focus_find(void)
{
	field = F_FIND;
	find_on = 1;
	blur();
	find_caret = (int)strlen(soie_element_get_attr(find_id(findbar,
		"find"), "value"));
	find_anchor = 0;
	find_go(0);
}

/* A new window, another process, on url. */
static void spawn(const char *url)
{
	static char self[4096];
	ssize_t n;
	pid_t pid;
	int fd;

	if (!*self) {
		n = readlink("/proc/self/exe", self, sizeof(self) - 1);
		if (n <= 0)
			return;
		self[n] = '\0';
		/* updated since: the new one, in its place */
		if (n > 10 && !strcmp(self + n - 10, " (deleted)"))
			self[n - 10] = '\0';
	}
	/* twice, so that init reaps it */
	if ((pid = fork()) == 0) {
		if (fork() == 0) {
			for (fd = 3; fd < 1024; fd++)
				close(fd);
			execl(self, prog, no_js ? "-s" : url, no_js ? url : NULL,
				(char *)NULL);
			_exit(127);
		}
		_exit(0);
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
}

/* The place in the address nearest to x,y */
static int url_at(int x, int y)
{
	soie_node *u = find_id(chrome, "url");
	int k = soie_field_offset(chrome, u, (float)x, (float)y);

	return k < 0 ? (int)strlen(soie_element_get_attr(u, "value")) : k;
}

/* select: as focus_url() */
static void click_chrome(int x, int y, int select, int mods)
{
	soie_node *n = soie_hit_test(chrome, (float)x, (float)y), *b;
	const char *id;

	if ((b = ancestor(n, "button")) && (id = soie_element_get_attr(b,
	    "id"))) {
		field = F_NONE;
		if (!strcmp(id, "back"))
			shell_history(sh, -1);
		else if (!strcmp(id, "fwd"))
			shell_history(sh, 1);
		else if (!strcmp(id, "reload"))
			shell_reload(sh);
		else if (!strcmp(id, "history"))
			shell_load(sh, "about:history");
		else if (!strcmp(id, "settings"))
			shell_load(sh, "about:settings");
		dirty |= D_PAGE;
	} else if (ancestor(n, "input")) {
		url_from = url_at(x, y);
		url_x = x;
		url_drag = select;
		if (field != F_URL || !select) {
			focus_url(select);
		} else {
			url_caret = url_from;
			if (!(mods & SOIE_MOD_SHIFT))
				url_anchor = url_caret;
			url_from = url_anchor;
		}
	} else {
		field = F_NONE;
	}
	chrome_update();
}

static void click_find(int x, int y)
{
	soie_node *n = soie_hit_test(findbar, (float)x, (float)y);

	if (ancestor(n, "input"))
		focus_find();
}

/* A key in the address bar */
static void key_url(const char *k, const char *txt, int mods)
{
	soie_node *u = find_id(chrome, "url");

	if (!strcmp(k, "Enter")) {
		char *v = strdup(soie_element_get_attr(u, "value"));

		field = F_NONE;
		shell_go(sh, v);
		free(v);
		dirty |= D_PAGE;
	} else if (!strcmp(k, "Escape")) {
		field = F_NONE;
		soie_element_set_attr(u, "value", shell_url(sh));
	} else {
		shell_edit_range(u, &url_anchor, &url_caret, k, txt, mods);
	}
	chrome_update();
}

/* A key in the find bar */
static void key_find(const char *k, const char *txt, int mods)
{
	int r;

	if (!strcmp(k, "Enter")) {
		find_go(mods & SOIE_MOD_SHIFT ? -1 : 1);
	} else if (!strcmp(k, "Escape")) {
		find_close();
	} else if ((r = shell_edit_range(find_id(findbar, "find"),
		   &find_anchor, &find_caret, k, txt, mods))) {
		if (r == 2)
			find_go(0);
		else
			find_update();
	}
}

/* A key alone, Shift or not: "l" and "L" are both letter l. */
static int is(const char *k, char c)
{
	return k[0] && !k[1] && (k[0] == c || k[0] == c - 'a' + 'A');
}

static int modifier(const char *k, const char *txt)
{
	static const char *const mods[] = { "Shift", "Control", "Alt",
		"AltGraph", "Meta", "Super", "Hyper", "CapsLock", "NumLock" };
	size_t i;

	for (i = 0; i < sizeof(mods) / sizeof(*mods); i++)
		if (!strcmp(k, mods[i]))
			return 1;
	return !strcmp(k, "Unidentified") && !*txt;
}

/* The selection of the field that has the keys, else the page's */
static void copy(void)
{
	const char *v = field == F_URL ? soie_element_get_attr(
		find_id(chrome, "url"), "value") : NULL;
	char *t = field == F_NONE ? shell_selection(sh) : front_selected();

	if (t)
		tk_copy(1, t);
	else if (v && *v)
		tk_copy(1, v);	/* nothing selected: the address */
	free(t);
}

static void cut(void)
{
	char *t = field == F_NONE ? shell_cut(sh) : front_selected();
	int *a, *c;
	soie_node *el;

	if (!t)
		return;
	tk_copy(1, t);
	free(t);
	if (field == F_NONE) {
		dirty |= D_PAGE;
	} else {
		el = front_el(&a, &c);
		shell_edit_range(el, a, c, "Delete", "", 0);
		front_edited();
	}
}

static void menu_close(void)
{
	if (!menu.doc)
		return;
	soie_node_free(menu.doc);
	menu.doc = NULL;
	memcpy(menu.gone, menu.at, sizeof(menu.gone));
}

/* Light item i, -1 for none */
static void menu_light(int i)
{
	soie_node *n;
	char id[16];

	if (i == menu.cur)
		return;
	snprintf(id, sizeof(id), "m%d", menu.cur);
	if ((n = find_id(menu.doc, id)))
		soie_element_set_attr(n, "class", "");
	snprintf(id, sizeof(id), "m%d", menu.cur = i);
	if ((n = find_id(menu.doc, id)))
		soie_element_set_attr(n, "class", "on");
	soie_style_document(menu.doc, &bars);
	soie_layout_document(menu.doc, menu.at[2], menu.at[3]);
	menu.stale = 1;
}

/* The item at x,y; -1 for none, -2 outside the menu */
static int menu_item(int x, int y)
{
	int i = (y - menu.at[1] - 1) / ITEM;

	if (x < menu.at[0] || x >= menu.at[0] + menu.at[2] ||
	    y < menu.at[1] || y >= menu.at[1] + menu.at[3])
		return -2;
	return y > menu.at[1] && i < menu.n ? i : -1;
}

static void menu_run(int i)
{
	int what = menu.what[i];
	char *t, *p;

	menu_close();
	switch (what) {
	case M_HERE: shell_follow(sh, menu.link); break;
	case M_WINDOW: spawn(menu.link); return;
	case M_LINK: tk_copy(1, menu.link); return;
	case M_IMAGE: spawn(menu.image); return;
	case M_IMAGE_URL: tk_copy(1, menu.image); return;
	case M_CUT: cut(); return;
	case M_COPY: copy(); return;
	case M_PASTE: paste_go = 0; tk_paste(1, field); return;
	case M_PASTE_GO: paste_go = 1; tk_paste(1, field); return;
	case M_ALL: front_key("a", "", SOIE_MOD_CTRL); return;
	case M_SEARCH:
		if (!(t = field == F_NONE ? shell_selection(sh) :
		    front_selected()))
			return;
		for (p = t; *p; p++)
			if ((unsigned char)*p < 0x20)
				*p = ' ';
		/* a question, not a page: 300 bytes, whole characters */
		if (p - t > 300) {
			for (p = t + 300; ((unsigned char)*p & 0xc0) == 0x80;)
				p--;
			*p = '\0';
		}
		shell_search(sh, t);
		free(t);
		break;
	case M_BACK: shell_history(sh, -1); break;
	case M_FWD: shell_history(sh, 1); break;
	case M_RELOAD: shell_reload(sh); break;
	case M_FIND: focus_find(); return;
	case M_ADDRESS: tk_copy(1, shell_url(sh)); return;
	case M_JS_ON: shell_use_scripts(sh, 1); break;
	case M_JS_OFF: shell_use_scripts(sh, 0); break;
	}
	dirty |= D_PAGE;
}

/* The keys while it is open: any other closes it */
static void menu_key(const char *k)
{
	if (!strcmp(k, "ArrowDown") || !strcmp(k, "Tab"))
		menu_light((menu.cur + 1) % menu.n);
	else if (!strcmp(k, "ArrowUp"))
		menu_light(menu.cur > 0 ? menu.cur - 1 : menu.n - 1);
	else if ((!strcmp(k, "Enter") || !strcmp(k, " ")) && menu.cur >= 0)
		menu_run(menu.cur);
	else if (strcmp(k, "Shift") && strcmp(k, "Control") &&
		 strcmp(k, "AltGraph"))
		menu_close();
}

static void menu_open(int x, int y)
{
	static const char *const label[] = {
		"この窓で開く", "新しい窓で開く", "リンクのアドレスをコピー",
		"画像を新しい窓で開く", "画像のアドレスをコピー",
		"切り取り", "コピー", "貼り付け", "貼り付けて開く",
		"すべて選択", "選んだ文字を検索", "戻る", "進む",
		"再読み込み", "ページ内を検索", "ページのアドレスをコピー",
		"JavaScriptありで読み直す", "JavaScriptなしで読み直す" };
	static const char head[] = "<!DOCTYPE html><style>body{margin:0;"
		"font:17px sans-serif;background:#fafafa;color:#222;"
		"border:1px solid #777}section{height:32px;overflow:hidden;"
		"box-sizing:border-box}div{height:32px;line-height:32px;"
		"padding:0 12px;white-space:nowrap}"
		".l{border-top:1px solid #ccc}"
		".on{background:#2c5d94;color:#fff}"
		"@media(prefers-color-scheme:dark){body{background:#2b2b2b;"
		"color:#eee;border-color:#666}.l{border-color:#555}}</style>";
	char html[sizeof(head) + MENU_MAX * 160], *t;
	int text = 0, i, group[MENU_MAX], n = 0, g = 0, fx, fy, fw, fh, pw;
	size_t len;

#define ITEM_ADD(w) (group[n] = g, menu.what[n++] = (w))
	*menu.link = *menu.image = *status = '\0';
	if (y < BAR) {
		if (!ancestor(soie_hit_test(chrome, (float)x, (float)y),
		    "input"))
			return;
		if (field != F_URL)
			focus_url(0);
	} else if (find_on && y >= win_h - FINDH && x < find_w()) {
		if (field != F_FIND)
			focus_find();
	} else {
		text = shell_hit(sh, x, y - BAR, menu.link, menu.image,
			sizeof(menu.link));
		if (field != F_NONE) {
			field = F_NONE;
			chrome_update();
			if (find_on)
				find_update();
		}
		/* a field there gets the keys, one that has them keeps its
		 * selection */
		if (text && !(shell_field_at(sh, &fx, &fy, &fw, &fh, &pw) &&
		    x >= fx && x < fx + fw && y - BAR >= fy &&
		    y - BAR < fy + fh)) {
			shell_click(sh, x, y - BAR, 0);
			shell_release(sh, x, y - BAR, 0);
			dirty |= D_PAGE;
		}
	}
	if (*menu.link) {
		/* not to files or the settings from a web page */
		if (shell_may_open(sh, menu.link)) {
			ITEM_ADD(M_HERE);
			ITEM_ADD(M_WINDOW);
		}
		ITEM_ADD(M_LINK);
		g++;
	}
	/* not one inside the page: it has no address of use */
	if (*menu.image && strncmp(menu.image, "data:", 5)) {
		if (shell_may_open(sh, menu.image))
			ITEM_ADD(M_IMAGE);
		ITEM_ADD(M_IMAGE_URL);
		g++;
	}
	t = field == F_NONE ? shell_selection(sh) : front_selected();
	if (text || field != F_NONE) {
		if (t) {
			ITEM_ADD(M_CUT);
			ITEM_ADD(M_COPY);
		}
		ITEM_ADD(M_PASTE);
		if (field == F_URL)
			ITEM_ADD(M_PASTE_GO);
		ITEM_ADD(M_ALL);
	} else if (t) {
		ITEM_ADD(M_COPY);
		ITEM_ADD(M_SEARCH);
	}
	free(t);
	g++;
	/* nothing in particular there: the page */
	if (!*menu.link && !*menu.image && !text && field == F_NONE) {
		if (shell_can_go(sh, -1))
			ITEM_ADD(M_BACK);
		if (shell_can_go(sh, 1))
			ITEM_ADD(M_FWD);
		ITEM_ADD(M_RELOAD);
		ITEM_ADD(M_FIND);
		ITEM_ADD(M_ALL);
		ITEM_ADD(M_ADDRESS);
		if ((i = shell_uses_scripts(sh)) >= 0)
			ITEM_ADD(i ? M_JS_OFF : M_JS_ON);
	}
#undef ITEM_ADD
	if (!n)
		return;
	strcpy(html, head);
	len = strlen(html);
	for (i = 0; i < n; i++)
		len += (size_t)snprintf(html + len, sizeof(html) - len,
			"<section%s><div id=m%d>%s</div></section>", i &&
			group[i] != group[i - 1] ? " class=l" : "", i,
			label[menu.what[i]]);
	menu.doc = soie_html_parse(html, len, NULL);
	menu.n = n;
	menu.cur = -1;
	menu.at[2] = win_w < MENUW ? win_w : MENUW;
	menu.at[3] = n * ITEM + 2 < win_h ? n * ITEM + 2 : win_h;
	/* beside the pointer, all of it in the window */
	menu.at[0] = x + 2 + menu.at[2] <= win_w ? x + 2 : x - 2 -
		menu.at[2] < 0 ? win_w - menu.at[2] : x - 2 - menu.at[2];
	menu.at[1] = y + menu.at[3] <= win_h ? y : win_h - menu.at[3];
	soie_style_document(menu.doc, &bars);
	soie_layout_document(menu.doc, menu.at[2], menu.at[3]);
	shell_view(sh, &menu.scroll, &i, &g);
	menu.stale = 1;
	tk_cursor(SHELL_ARROW);
}

void front_key(const char *k, const char *text, int mods)
{
	int ctrl = mods & SOIE_MOD_CTRL, alt = mods & SOIE_MOD_ALT;
	int shift = mods & SOIE_MOD_SHIFT;
	const char *txt = ctrl || alt ? "" : text;	/* shortcuts type nothing */

	if (menu.doc) {
		menu_key(k);
		return;
	}
	/* the Back key: what is open goes first, then the page, else close */
	if (!strcmp(k, "BrowserBack")) {
		if (find_on) {
			find_close();
		} else if (field == F_URL) {
			key_url("Escape", "", 0);
		} else if (shell_popup_close(sh)) {
			dirty |= D_PAGE;
		} else if (shell_can_go(sh, -1)) {
			shell_history(sh, -1);
			dirty |= D_PAGE;
		} else {
			front_close();
			exit(0);
		}
		return;
	}
	if (ctrl && (is(k, 'q') || is(k, 'w'))) {
		front_close();
		exit(0);
	}
	if ((ctrl && is(k, 'l')) || !strcmp(k, "F6")) {
		focus_url(1);
		return;
	}
	if (ctrl && is(k, 'h')) {
		shell_load(sh, "about:history");
		dirty |= D_PAGE;
		return;
	}
	if (ctrl && is(k, 'n')) {
		spawn(SHELL_HOME);
		return;
	}
	if (ctrl && is(k, 'f')) {
		focus_find();
		return;
	}
	if (!strcmp(k, "F3")) {
		if (!find_on)
			focus_find();
		find_go(shift ? -1 : 1);
		return;
	}
	if (ctrl && shift && is(k, 'j')) {
		if (shell_debug_js(sh))
			ui_alert(NULL, "no $SOIE_DEBUG_JS to run");
		dirty |= D_PAGE;
		return;
	}
	if (!strcmp(k, "F12")) {
		char path[700], *e;

		if (shell_dump(sh, path, sizeof(path)))
			snprintf(path, sizeof(path), "cannot save the page");
		e = escape_html(path);
		ui_alert(NULL, e);
		free(e);
		return;
	}
	/* zoom: Ctrl+plus (or =), Ctrl+minus, Ctrl+0 */
	if (ctrl && (!strcmp(k, "+") || !strcmp(k, "=") || !strcmp(k, "-") ||
	    !strcmp(k, "0"))) {
		float z = shell_get_zoom(sh);

		shell_zoom(sh, *k == '0' ? (float)shell_settings()->zoom / 100 :
			*k == '-' ? z / 1.1f : z * 1.1f);
		dirty |= D_PAGE;
		return;
	}
	if (!strcmp(k, "F5") || (ctrl && is(k, 'r'))) {
		shell_reload(sh);
		dirty |= D_PAGE;
		return;
	}
	if (alt && (!strcmp(k, "ArrowLeft") || !strcmp(k, "ArrowRight"))) {
		shell_history(sh, !strcmp(k, "ArrowLeft") ? -1 : 1);
		dirty |= D_PAGE;
		return;
	}
	if ((ctrl && is(k, 'v')) || (shift && !strcmp(k, "Insert"))) {
		paste_go = 0;
		tk_paste(ctrl ? 1 : 0, field);
		return;
	}
	if (ctrl && is(k, 'c')) {
		copy();
		return;
	}
	if (ctrl && is(k, 'x') && (field != F_NONE || shell_field(sh))) {
		cut();
		return;
	}
	if (ctrl && is(k, 'a') && field == F_NONE && !shell_field(sh)) {
		char *t;

		shell_select_all(sh);
		if ((t = shell_selection(sh))) {
			tk_copy(0, t);
			free(t);
		}
		dirty |= D_PAGE;
		return;
	}
	if (field != F_NONE && modifier(k, txt))
		return;
	if (field == F_URL) {
		key_url(k, txt, mods);
		return;
	}
	if (field == F_FIND) {
		key_find(k, txt, mods);
		return;
	}
	if (!strcmp(k, "Escape") && find_on && !shell_field(sh)) {
		find_close();
		return;
	}
	/* a key that only scrolled the page leaves its pixels to move */
	if (shell_key(sh, k, txt, mods) != 2)
		dirty |= D_PAGE;
}

void front_key_up(const char *k, int mods)
{
	if (field != F_NONE || menu.doc)
		return;
	shell_key_up(sh, k, mods);
	dirty |= D_PAGE;
}

void front_motion(int x, int y)
{
	soie_node *n;
	int c = SHELL_ARROW, ty, th;
	char link[4096];

	if (menu.doc) {
		int i = menu_item(x, y);

		/* one lit by the keys stays so until the pointer is on
		 * another */
		if (i >= 0)
			menu_light(i);
		return;
	}
	if (selecting) {
		/* past the top or the bottom, the page comes */
		if (y < BAR || y >= win_h)
			shell_scroll(sh, y < BAR ? y - BAR : y - win_h);
		if (shell_select_to(sh, x, y - BAR))
			dirty |= D_PAGE;
		return;
	}
	if (url_drag) {
		if (url_drag == 1 && abs(x - url_x) < 5)
			return;
		url_drag = 2;
		url_anchor = url_from;
		url_caret = url_at(x, BAR / 2);
		chrome_update();
		return;
	}
	if (drag >= 0) {
		int scroll, height, view;

		if (!thumb(&ty, &th))
			return;
		shell_view(sh, &scroll, &height, &view);
		shell_scroll_to(sh, (int)((double)(y - drag - BAR) *
			(height - view) / (view - th)));
		return;
	}
	*status = '\0';
	if (y < BAR) {
		n = soie_hit_test(chrome, (float)x, (float)y);
		if (ancestor(n, "input"))
			c = SHELL_TEXT;
		else if (ancestor(n, "button"))
			c = SHELL_HAND;
	} else if (find_on && y >= win_h - FINDH && x < find_w()) {
		n = soie_hit_test(findbar, (float)x, (float)(y - win_h +
			FINDH));
		if (ancestor(n, "input"))
			c = SHELL_TEXT;
	} else if (!(x >= win_w - SB && thumb(&ty, &th))) {
		c = shell_hover(sh, x, y - BAR, link, sizeof(link));
		if (*link) {
			char *e = escape_html(link);

			snprintf(status, sizeof(status), "%s", e);
			free(e);
		}
	}
	tk_cursor(c);
}

/* Button 1 or 2 on the page view; 1 when the scroll bar took it. */
static int click_scrollbar(int x, int y)
{
	int ty, th, scroll, height, view;

	if (x < win_w - SB || !thumb(&ty, &th))
		return 0;
	shell_view(sh, &scroll, &height, &view);
	if (y >= ty && y < ty + th)
		drag = y - ty;
	else
		shell_scroll(sh, y < ty ? -(view - 40) : view - 40);
	return 1;
}

void front_wheel(int dy)
{
	menu_close();
	shell_scroll(sh, dy);
}

/* Button 1 on the page: a click, then a selection from there; again
 * at once at the same place, a word, a third time its block. Shift
 * goes on with the selection. */
static void press_select(int x, int y, int mods)
{
	static double last;
	static int lx, ly, clicks;
	struct timespec ts;
	double t;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	t = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
	clicks = t - last < 0.4 && abs(x - lx) < 5 && abs(y - ly) < 5 ?
		clicks % 3 + 1 : 1;
	last = t;
	lx = x;
	ly = y;
	selecting = 1;
	if (clicks == 1 && (mods & SOIE_MOD_SHIFT) &&
	    shell_select_to(sh, x, y - BAR))
		return;
	if (clicks == 1)
		shell_click(sh, x, y - BAR, mods);
	shell_select_start(sh, x, y - BAR, clicks == 3 ? SOIE_SELECT_BLOCK :
		clicks == 2 ? SOIE_SELECT_WORD : SOIE_SELECT_CHAR);
}

void front_button(int button, int x, int y, int mods)
{
	char link[4096];

	if (menu.doc) {
		int i = menu_item(x, y);

		if (button == 1 && i >= 0) {
			menu_run(i);
			return;
		}
		if (i == -1)
			return;
		menu_close();
		if (button == 1)
			return;
	}
	switch (button) {
	case 3: menu_open(x, y); return;
	case 4: front_wheel(-60); return;
	case 5: front_wheel(60); return;
	case 8: shell_history(sh, -1); dirty |= D_PAGE; return;
	case 9: shell_history(sh, 1); dirty |= D_PAGE; return;
	case 1: case 2: break;
	default: return;
	}
	if (y < BAR) {
		click_chrome(x, y, button == 1, mods);
		if (button == 2 && field == F_URL)
			/* the selection replaces the address */
			tk_paste(0, F_URL);
		return;
	}
	if (find_on && y >= win_h - FINDH && x < find_w()) {
		click_find(x, y - win_h + FINDH);
		if (button == 2 && field == F_FIND)
			tk_paste(0, F_FIND);
		return;
	}
	if (field != F_NONE) {
		field = F_NONE;
		chrome_update();
		if (find_on)
			find_update();
	}
	if (button == 1 && click_scrollbar(x, y))
		return;
	dirty |= D_PAGE;
	if (button == 2) {
		/* a link opens in a new window, a field takes the
		 * selection */
		if (shell_hover(sh, x, y - BAR, link, sizeof(link)) ==
		    SHELL_HAND && *link) {
			spawn(link);
			return;
		}
		shell_click(sh, x, y - BAR, mods);
		if (shell_field(sh))
			tk_paste(0, F_NONE);
		return;
	}
	press_select(x, y, mods);
}

void front_release(int x, int y, int mods)
{
	char *t;

	/* the page's mouseup, when the press was on it */
	shell_release(sh, x, y - BAR, mods);
	dirty |= D_PAGE;
	drag = -1;
	url_drag = 0;
	if (selecting && (t = shell_selection(sh))) {
		tk_copy(0, t);	/* the PRIMARY selection */
		free(t);
	}
	selecting = 0;
}

/* Window */

void front_buffer(unsigned char *p, int w, int h, int s, int order)
{
	int resized = w != win_w || h != win_h || !px;

	px = p;
	win_w = w;
	win_h = h;
	stride = s;
	bgra = order;
	shell_bgra(sh, bgra);
	ring = NULL;
	page_buf_fn = NULL;
	shell_ring(sh, NULL, 0);
	memset(&thumb_o, 0, sizeof(thumb_o));
	memset(&low_o, 0, sizeof(low_o));
	dirty = D_ALL;
	if (resized) {
		menu_close();
		chrome_update();
		find_update();
		shell_resize(sh, win_w, win_h - BAR);
	}
}

void front_layers(unsigned char *p, front_page_fn *page, front_over_fn *over)
{
	ring = p;
	page_fn = page;
	over_fn = over;
	fixed_doc = NULL;
	fixed_n = 0;
	shell_ring(sh, ring, stride);
	dirty = D_ALL;
}

void front_page_buffer(front_page_buf_fn *fn)
{
	page_buf_fn = fn;
}

void front_fixed(front_fixed_fn *fn)
{
	fixed_fn = fn;
	fixed_doc = NULL;
	fixed_n = 0;
	shell_fixed_layers(sh, fn != NULL);
}

int front_page_top(void)
{
	return BAR;
}

/* The logo, browser/icons/soie.svg */
static const char icon_svg[] =
	"<rect width='256' height='256' rx='60' fill='#2c3e50'/>"
	"<g fill='none' stroke-width='13.5' stroke-linecap='round'>"
	"<path stroke='#ff7a6e' d='M167.7 75.3"
	" A45 27 0 1 0 128.0 115.0"
	" A71 53 0 1 1 65.3 192.9'/>"
	"<path stroke='#e74c3c' d='M181.8 73.0"
	" A58 40 0 1 0 128.0 128.0"
	" A58 40 0 1 1 79.9 190.4'/>"
	"<path stroke='#b03a2e' d='M196.2 73.4"
	" A71 53 0 1 0 128.0 141.0"
	" A45 27 0 1 1 93.5 185.4'/>"
	"</g>";

static void icon_on(unsigned char *rgba, int s, int white)
{
	char head[160], *html;
	soie_node *d;
	int n = snprintf(head, sizeof(head), "<html style=background:%s>"
		"<body style=margin:0><svg width=%d height=%d "
		"viewBox='0 0 256 256'>", white ? "#fff" : "#000", s, s);

	memset(rgba, 0, (size_t)s * (size_t)s * 4);
	html = malloc((size_t)n + sizeof(icon_svg));
	if (!html)
		return;
	memcpy(html, head, (size_t)n);
	memcpy(html + n, icon_svg, sizeof(icon_svg));
	d = soie_html_parse(html, strlen(html), NULL);
	free(html);
	soie_style_document(d, NULL);
	soie_layout_document(d, s, s);
	soie_paint(d, rgba, s, s, s * 4, 0, 0);
	soie_node_free(d);
}

/* Soie paints a page on an opaque canvas: the logo on black, then on
 * white, gives its transparency (c a on black, c a + 255 (1 - a) on
 * white). */
void front_icon(unsigned char *rgba, int s)
{
	unsigned char *w = malloc((size_t)s * (size_t)s * 4);
	int i, k;

	icon_on(rgba, s, 0);
	if (!w)
		return;
	icon_on(w, s, 1);
	for (i = 0; i < s * s * 4; i += 4) {
		int a = 255 - (w[i] - rgba[i] + w[i + 1] - rgba[i + 1] +
			w[i + 2] - rgba[i + 2]) / 3;

		a = a < 0 ? 0 : a > 255 ? 255 : a;
		for (k = 0; k < 3; k++) {
			int c = a ? rgba[i + k] * 255 / a : 0;

			rgba[i + k] = (unsigned char)(c > 255 ? 255 : c);
		}
		rgba[i + 3] = (unsigned char)a;
	}
	free(w);
}

int front_tick(void)
{
	const char *text;
	struct timespec t0, t1;
	int repaint, t;

	clock_gettime(CLOCK_MONOTONIC, &t0);
	t = shell_tick(sh, &repaint);
	if (repaint == 2 && !(dirty & D_PAGE)) {
		/* a scroll first, the frame painted at the new place */
		paint_frame();
		redraw_rect();
	} else if (repaint) {
		if (find_on)
			find_go(0);
		dirty |= D_CHANGED;
	}
	/* the loading line is kept current */
	if (shell_loading(sh, &text) && (t < 0 || t > 500))
		t = 500;
	front_redraw();
	/* the wait was counted before the painting: a video frame painted
	 * in 15 ms and the next one due in 16 would come 15 ms late */
	clock_gettime(CLOCK_MONOTONIC, &t1);
	if (t > 0) {
		t -= (int)((t1.tv_sec - t0.tv_sec) * 1000 +
			(t1.tv_nsec - t0.tv_nsec) / 1000000);
		t = t < 0 ? 0 : t;
	}
	return t;
}

int front_fd(void)
{
	return fd;
}

void front_focus(void)
{
	int d = shell_settings_dark();

	if (!d == !bars.dark)
		return;
	bars.dark = d;
	shell_dark(sh, d);
	if (sdoc) {
		soie_node_free(sdoc);
		sdoc = NULL;
	}
	chrome_update();
	find_update();
	dirty |= D_ALL;
}

void front_unfocus(void)
{
	menu_close();
	shell_focus_out(sh);
}

void front_close(void)
{
	int i;

	shell_free(sh);
	sh = NULL;
	for (i = 0; i < 2; i++) {
		free(fixed_buf[i]);
		fixed_buf[i] = NULL;
		fixed_cap[i] = 0;
	}
}

void front_load(void)
{
	front_focus();
	shell_load(sh, start);
	dirty |= D_PAGE;
}

int front_start(const char *name, int argc, char **argv, int *w, int *h)
{
	const char *out = NULL, *url = NULL;
	int i, js = 1;

	prog = name;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-w") && i + 1 < argc)
			*w = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-H") && i + 1 < argc)
			*h = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-o") && i + 1 < argc)
			out = argv[++i];
		else if (!strcmp(argv[i], "-s"))
			js = 0, no_js = 1;
		else if (argv[i][0] == '-') {
			fprintf(stderr, "usage: %s [-s] [-w W] [-H H] "
				"[-o out.png] [URL]\n", prog);
			return 2;
		} else
			url = argv[i];
	}
	if (*w < 100)
		*w = 100;
	if (*h < BAR + 50)
		*h = BAR + 50;
	fd = shell_init();
	if (fd < 0) {
		fprintf(stderr, "%s: cannot start the fetch threads\n", prog);
		return 1;
	}
	sh = shell_new(&ui, NULL, js);
	chrome = soie_html_parse(chrome_html, strlen(chrome_html), NULL);
	findbar = soie_html_parse(find_html, strlen(find_html), NULL);
	if (out) {
		/* a render for tests: the defaults, not the user's settings */
		shell_resize(sh, *w, *h - BAR);
		return shell_render_png(sh, url ? url : start, out);
	}
	{
		const struct shell_settings *st = shell_settings();

		start = url ? url : *st->home ? st->home : SHELL_HOME;
		shell_zoom(sh, (float)st->zoom / 100);
	}
	return -1;
}
