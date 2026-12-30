/*
 * The pages read: ~/.local/share/soie/history, a line a page (time, URL,
 * title, with tabs between), and about:history, the page that shows the
 * latest ones. It outlives the browser, however that ended.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "history.h"
#include "settings.h"

#define KEEP (256 << 10)	/* beyond, the older half goes */
#define SHOWN 200

/* 0 without $HOME; the folders are made */
static int history_path(char *out, size_t size)
{
	const char *d = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
	char *p;

	if (d && *d == '/')
		snprintf(out, size, "%s/soie/history", d);
	else if (h && *h)
		snprintf(out, size, "%s/.local/share/soie/history", h);
	else
		return 0;
	for (p = out + 1; (p = strchr(p, '/')); p++) {
		*p = '\0';
		mkdir(out, 0700);
		*p = '/';
	}
	return 1;
}

int history_url(const char *url)
{
	size_t n = strlen(HISTORY_URL);

	return !strncasecmp(url, HISTORY_URL, n) && (!url[n] ||
		url[n] == '?' || url[n] == '#');
}

/* All of the file, malloc()ed, "" without one */
static char *read_all(const char *path, size_t *len)
{
	FILE *f = fopen(path, "r");
	char *s = NULL;
	long n = 0;

	*len = 0;
	if (f && !fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0) {
		rewind(f);
		if ((s = malloc((size_t)n + 1)))
			*len = fread(s, 1, (size_t)n, f);
	}
	if (f)
		fclose(f);
	if (!s && !(s = malloc(1)))
		abort();
	s[*len] = '\0';
	return s;
}

static void trim(const char *path)
{
	struct stat st;
	char tmp[4200], *s, *p;
	size_t len;
	FILE *f;

	if (stat(path, &st) || st.st_size <= KEEP)
		return;
	s = read_all(path, &len);
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	if ((p = strchr(s + len / 2, '\n')) && (f = fopen(tmp, "w"))) {
		fputs(p + 1, f);
		if (fclose(f) || rename(tmp, path))
			remove(tmp);
	}
	free(s);
}

void history_add(const char *url, const char *title)
{
	char path[4096], line[5200], *p;
	int fd, n;

	if ((strncasecmp(url, "http://", 7) && strncasecmp(url, "https://",
	    8)) || !history_path(path, sizeof(path)))
		return;
	trim(path);
	n = snprintf(line, sizeof(line), "%lld\t%.4200s\t%.500s",
		(long long)time(NULL), url, title);
	if (n < 0 || n >= (int)sizeof(line) - 1)
		return;
	for (p = strchr(line, '\t') + 1; *p; p++)
		if ((unsigned char)*p < 0x20 && *p != '\t')
			*p = ' ';
	line[n] = '\n';
	/* at once, as other windows write too */
	if ((fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC,
	    0600)) < 0)
		return;
	if (write(fd, line, (size_t)n + 1) < 0)
		perror(path);	/* a full disk: the page is not kept */
	close(fd);
}

static void esc(FILE *o, const char *s)
{
	for (; *s; s++)
		switch (*s) {
		case '&': fputs("&amp;", o); break;
		case '<': fputs("&lt;", o); break;
		case '>': fputs("&gt;", o); break;
		case '"': fputs("&quot;", o); break;
		default: putc(*s, o);
		}
}

char *history_page(const char *post)
{
	char path[4096], *s, *end, *line, *url, *title, when[64], *html = NULL;
	size_t len, size;
	time_t t;
	int n = 0;
	FILE *o;

	if (!history_path(path, sizeof(path)))
		*path = '\0';
	if (post)
		remove(path);
	if (!(o = open_memstream(&html, &size)))
		abort();
	fprintf(o, "<!DOCTYPE html><html><head><meta charset=utf-8>"
		"<title>\345\261\245\346\255\264</title>%s<style>a{display:block;"
		"padding:.45em 0;border-bottom:1px solid var(--line);"
		"text-decoration:none;color:var(--text)}</style></head><body>"
		"<main><h1>\345\261\245\346\255\264</h1>", settings_style);
	s = read_all(path, &len);
	/* from the last line up */
	for (end = s + len; end > s && n < SHOWN;) {
		if (end[-1] == '\n')
			*--end = '\0';
		for (line = end; line > s && line[-1] != '\n'; line--)
			;
		end = line;
		if (!(url = strchr(line, '\t')))
			continue;
		*url++ = '\0';
		if (!(title = strchr(url, '\t')))
			continue;
		*title++ = '\0';
		t = (time_t)atoll(line);
		strftime(when, sizeof(when), "%m/%d %H:%M", localtime(&t));
		fprintf(o, "<a href=\"");
		esc(o, url);
		fprintf(o, "\">%s ", when);
		esc(o, *title ? title : url);
		fprintf(o, "</a>");
		n++;
	}
	free(s);
	if (n)
		fprintf(o, "<form method=post action=\"" HISTORY_URL "\"><p>"
			"<button name=clear value=1>\345\261\245\346\255\264"
			"\343\202\222\346\266\210\343\201\231</button></form>");
	else
		fprintf(o, "<p>\343\201\276\343\201\240\343\201\202\343\202\212"
			"\343\201\276\343\201\233\343\202\223</p>");
	fprintf(o, "</main></body></html>");
	fclose(o);
	return html;
}
