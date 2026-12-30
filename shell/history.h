/*
 * The pages read, kept in a file, and about:history that shows them.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef SOIE_HISTORY_H
#define SOIE_HISTORY_H

#define HISTORY_URL "about:history"

/* A page of the web is shown (others are left out) */
void history_add(const char *url, const char *title);
/* Is url about:history, its query and fragment aside? */
int history_url(const char *url);
/* The page, malloc()ed; post: its form was sent, all is forgotten */
char *history_page(const char *post);

#endif
