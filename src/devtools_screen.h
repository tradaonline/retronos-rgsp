/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_DEVTOOLS_SCREEN_H
#define ZYPEROS_DEVTOOLS_SCREEN_H

/* MENU > About > Developer Tools (src/devtools.h, DESIGN.md 11.80): its
 * groups, as tabs over a list of their pages with a live line each, and
 * each page, a readout and then rows. The code is src/devtools_screen.c. */
#include "app.h"

/* The groups' list, and the pages it opens, until B leaves it */
void devtools_screen(app *a);

/* A shot of it, over what the caller drew (src/shots.c, --devtools):
 * `what` is "list", or a page's shot (devtools_page.h): its id, or a state
 * of its own ("buttons-test", the test under way; "gpio-line", a line's
 * facts, the levels a handheld left alone reads). False for a name no page
 * knows. */
bool devtools_shot(app *a, const char *what);

#endif
