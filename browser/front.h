/*
 * What the browser's fronts share (xsoie on Xlib): the toolbar, the
 * find bar and the status line, little pages painted by Soie over the
 * shell's page view; the keys, clicks and pastes they take; and the
 * window's pixels, painted again only where they changed. A front's
 * toolkit part owns the window and its pixels, turns its events into
 * front_*() calls and defines the tk_*() ones. Coordinates are the
 * window's, its top left corner at 0,0.
 *
 * Copyright (C) 2026 Christophe Lincoln <pankso@slitaz.org>
 * Written with the assistance of Claude (Anthropic) and Opencode.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef SOIE_FRONT_H
#define SOIE_FRONT_H

/* Read the command line, start the shell; name is the program's, for
 * its usage and new windows. Returns -1 to go on with a window of *w x
 * *h, else the exit status (a usage error, a -o render done). */
int front_start(const char *name, int argc, char **argv, int *w, int *h);
/* The descriptor to poll with the toolkit's: shell_tick() is due */
int front_fd(void);
/* The window's pixels: w x h, stride bytes a row, B G R A bytes when
 * bgra, else R G B A. All of it is painted again; px is the front's
 * until the next call. */
void front_buffer(unsigned char *px, int w, int h, int stride, int bgra);
/*
 * For a toolkit whose compositor can move a picture (wsoie,
 * wp_viewporter): after each front_buffer(), ring is memory for the page
 * apart from what lies over it, 2 * (h - front_page_top()) rows of the
 * window's stride. The page is then no more in px: page() gets the rects
 * of the ring's first half painted again (the second half holds the
 * same) and the row the view's top is at; over() what lies over the page,
 * i of 3 (the later the higher), at x, y in the window, w 0 when it is
 * not there, its pixels there in px when changed. Both before tk_show().
 */
typedef void front_page_fn(const int (*rects)[4], int n, int row);
typedef void front_over_fn(int i, int x, int y, int w, int h, int changed);
typedef unsigned char *front_page_buf_fn(void);
void front_layers(unsigned char *ring, front_page_fn *page,
	front_over_fn *over);
/* Optional callback returning the ring buffer to paint into directly
 * (e.g. an idle wl_shm slot). May return NULL to defer page painting. */
void front_page_buffer(front_page_buf_fn *fn);
/* Optional callback for up to two lifted position:fixed bars rendered
 * as premultiplied ARGB/BGRA buffers (x, y in window coordinates, w 0
 * hides the bar). */
typedef void front_fixed_fn(int i, int x, int y, int w, int h,
	const unsigned char *buf, int stride);
void front_fixed(front_fixed_fn *fn);
/* The page view's top row in the window */
int front_page_top(void);
/* The window is up: load the page asked for. */
void front_load(void);
/* The window is closed: the page goes, its scripts save what they
 * keep (localStorage). */
void front_close(void);
/* The window got the focus: follow the desktop if it went dark or
 * light since (shell_system_dark()). */
void front_focus(void);
/* It lost the focus: a select's open list closes. */
void front_unfocus(void);
/* Run what the shell has due and show what changed; returns the ms the
 * toolkit may wait for events, -1 without a limit. */
int front_tick(void);
/* Paint what the input changed and show it: after every event. */
void front_redraw(void);
/* The window lost its pixels on screen: show them all again. */
void front_expose(void);

/* Input. Keys are DOM key values, a letter as typed ("l", "L") also
 * with Ctrl; text is what the key typed, in UTF-8; mods SOIE_MOD_*. */
void front_key(const char *key, const char *text, int mods);
/* A key let go: keyup for the page, unless the bars have the keys */
void front_key_up(const char *key, int mods);
/* Buttons numbered as X does: 1 left, 2 middle, 3 right, 4 and 5 the
 * wheel, 8 back, 9 forward. */
void front_button(int button, int x, int y, int mods);
/* A button let go at x,y (the window's) */
void front_release(int x, int y, int mods);
void front_motion(int x, int y);
/* The wheel, dy pixels down */
void front_wheel(int dy);
/* The text a tk_paste(clipboard, to) asked for */
void front_pasted(int to, const char *text);
/* An input method's text: it takes the place of the del bytes before
 * the caret, which the call before put there */
void front_compose(int del, const char *text);
/* The text field that has the keys, NULL without one; its place in the
 * window, and if it is a password's */
const void *front_field(int *x, int *y, int *w, int *h, int *password);
/* The window's icon, the logo: size x size, R G B A, not premultiplied */
void front_icon(unsigned char *rgba, int size);

/* Toolkit calls */
/* The page's title, for the window's */
void tk_title(const char *title);
/* Put the rects (x, y, w, h) of the pixels on screen, n of them. */
void tk_show(const int (*rects)[4], int n);
/* The pointer: SHELL_ARROW, SHELL_HAND or SHELL_TEXT */
void tk_cursor(int shape);
/* text becomes the clipboard (1) or the primary selection (0). */
void tk_copy(int clipboard, const char *text);
/* Ask for the clipboard's (1) or the primary selection's (0) text, for
 * front_pasted(to, text) when it comes. */
void tk_paste(int clipboard, int to);

#endif
