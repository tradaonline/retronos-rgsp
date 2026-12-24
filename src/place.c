/* SPDX-License-Identifier: GPL-3.0-only */
#include "place.h"

#include "atomic.h"
#include "config.h"
#include "homesys.h"
#include "platform.h"
#include "shelfbuild.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* ---------- where you were ------------------------------------------------ */

/* Coming back to the shelf you left is worth four lines of file handling: the
 * launcher restarts after every game, and starting at the beginning of the
 * list every time would undo the point of it being quick. */
void remember_place(app *a)
{
	char p[CFG_STR * 2];
	sysview *v = &a->view[a->sys_cursor];
	FILE *f;
	snprintf(p, sizeof p, "%s/.last", P_STATE);
	f = atomic_open(p, 0644);
	if (!f) {
		fprintf(stderr, "place: couldn't write %s: %s\n", p, strerror(errno));
		return;
	}
	/* And the folder of its games the shelf showed (src/shelfdir.h), a
	 * third line a launcher before 1.0.5 never read */
	fprintf(f, "%s\n%s\n%s\n", a->sys.systems[a->sys_cursor].tag,
	        v->list.count ? v->list.items[v->cursor].file : "", v->dir);
	if (!atomic_commit(f, p)) fprintf(stderr, "place: couldn't keep %s\n", p);
}

/* Whether a game was running when this process last stopped.
 *
 * `.last` says what you were LOOKING at, which is not the same question - it
 * is written when the shelf moves as well as when a game starts, and it says
 * nothing about whether that game was still up. This is written at launch and
 * cleared only on a clean return to the shelf, so a power-off mid-game and a
 * quit are distinguishable, which is the whole point.
 *
 * Beside `.last` and in the same shape, because it is the same two facts. */
static void playing_path(char *out, size_t n)
{
	snprintf(out, n, "%s/.playing", P_STATE);
}

void playing_set(app *a)
{
	char p[CFG_STR * 2];
	sysview *v = &a->view[a->sys_cursor];
	int o = shelf_owner(a, a->sys_cursor, v->cursor);
	FILE *f;

	if (v->list.count == 0) return;
	playing_path(p, sizeof p);
	f = atomic_open(p, 0644);
	if (!f) {
		fprintf(stderr, "place: couldn't write %s: %s\n", p, strerror(errno));
		return;
	}
	/* The GAME's system, not the shelf's - launching from Favorites otherwise
	 * records a system that does not own the ROM, exactly as the launch path
	 * itself had to learn. */
	fprintf(f, "%s\n%s\n", a->sys.systems[o].tag, v->list.items[v->cursor].file);
	if (!atomic_commit(f, p)) fprintf(stderr, "place: couldn't keep %s\n", p);
}

/* The third line, "off": the power-off was asked for (playing_mark_clean).
 * Only then does the next start go back into the game (2026-11-09: after a
 * crash that turns it off, the next start goes to the home, not back into
 * the last game). */
void playing_mark_clean(void)
{
	char p[CFG_STR * 2];
	FILE *f;

	playing_path(p, sizeof p);
	if (access(p, F_OK) != 0) return;
	if (!(f = fopen(p, "a"))) return;
	fputs("off\n", f);
	fflush(f);
	fsync(fileno(f));
	fclose(f);
}

void playing_clear(void)
{
	char p[CFG_STR * 2];

	playing_path(p, sizeof p);
	remove(p);
}

/* A game of a system off the home (app.parked) has no shelf of its own to
 * resume on: the group it is on, the one the shelf stood on first
 * (restore_place), then Recents, where the game played last is, then
 * Favorites. False with it on none. */
static bool group_take(app *a, int s, int owner, const char *file)
{
	sysview *v = &a->view[s];

	for (int k = 0; v->owner && k < v->list.count; k++)
		if (v->owner[k] == owner && !strcmp(v->list.items[k].file, file)) {
			a->sys_cursor = s;
			v->cursor = k;
			return true;
		}
	return false;
}

static bool resume_on_group(app *a, int owner, const char *file)
{
	static const char *const groups[] = { HOMESYS_RECENT, HOMESYS_FAV };

	if (a->sys_cursor >= 0 && a->sys_cursor < a->sys.count &&
	    group_take(a, a->sys_cursor, owner, file))
		return true;
	for (int g = 0; g < 2; g++)
		for (int s = 0; s < a->sys.count; s++)
			if (a->view[s].owner && !strcmp(a->sys.systems[s].tag, groups[g]) &&
			    group_take(a, s, owner, file))
				return true;
	return false;
}

/* Point the cursor at whatever was being played, if anything was, and say so.
 * Only when there is a state to come back to: without one, "resume" would
 * mean starting the game from its title screen, which is not what anyone
 * powering off mid-game is asking for. */
bool playing_restore(app *a)
{
	char p[CFG_STR * 2], tag[64] = { 0 }, file[LIB_PATH] = { 0 }, st[LIB_PATH * 2];
	char off[8] = { 0 };
	FILE *f;
	int i, k;

	playing_path(p, sizeof p);
	f = fopen(p, "r");
	if (!f) return false;
	if (fgets(tag, sizeof tag, f)) tag[strcspn(tag, "\r\n")] = 0;
	if (fgets(file, sizeof file, f)) file[strcspn(file, "\r\n")] = 0;
	if (fgets(off, sizeof off, f)) off[strcspn(off, "\r\n")] = 0;
	fclose(f);
	if (!tag[0] || !file[0]) { playing_clear(); return false; }
	/* Not powered off on purpose: a crash or a power cut. The home, then */
	if (strcmp(off, "off") != 0) { playing_clear(); return false; }

	/* The systems off the home too, whose games resume on a group */
	for (i = 0; i < sys_kept(a); i++) {
		const game_list *gl = sys_games(&a->view[i]);

		if (strcmp(a->sys.systems[i].tag, tag) != 0) continue;
		/* Every game of the system: it may be in a folder of them */
		for (k = 0; k < gl->count; k++) {
			if (strcmp(gl->items[k].file, file) != 0) continue;

			state_path(a, i, &gl->items[k], st, sizeof st);
			if (access(st, R_OK) != 0) {
				/* The game is gone from under the state, or the autosave
				 * never landed. Clear the marker rather than trying every
				 * boot from here on. */
				playing_clear();
				return false;
			}
			if (i >= a->sys.count) {
				if (resume_on_group(a, i, file)) return true;
				playing_clear();      /* on no shelf of the home */
				return false;
			}
			a->sys_cursor = i;
			if (a->view[i].all) shelf_reveal(a, i, file);
			else a->view[i].cursor = k;
			return true;
		}
	}
	playing_clear();                  /* the ROM or its system is no longer here */
	return false;
}

void restore_place(app *a)
{
	char p[CFG_STR * 2], tag[64] = { 0 }, file[LIB_PATH] = { 0 }, dir[LIB_PATH] = { 0 };
	FILE *f;
	snprintf(p, sizeof p, "%s/.last", P_STATE);
	f = fopen(p, "r");
	if (!f) return;
	if (fgets(tag, sizeof tag, f)) tag[strcspn(tag, "\r\n")] = 0;
	if (fgets(file, sizeof file, f)) file[strcspn(file, "\r\n")] = 0;
	if (fgets(dir, sizeof dir, f)) dir[strcspn(dir, "\r\n")] = 0;
	fclose(f);
	for (int i = 0; i < a->sys.count; i++) {
		if (strcmp(a->sys.systems[i].tag, tag) != 0) continue;
		a->sys_cursor = i;
		/* Into the folder the shelf was on (or the nearest one up still
		 * there), on the entry it was on: a game or a folder */
		if (a->view[i].all) {
			if (dir[0]) shelf_open_dir(a, i, dir, file);
			else shelf_reveal(a, i, file);
			return;
		}
		/* Collections' folders are its collections (src/collect.h) */
		if (dir[0] && i == shelf_coll_at(a)) {
			shelf_open_dir(a, i, dir, file);
			return;
		}
		for (int k = 0; k < a->view[i].list.count; k++)
			if (strcmp(a->view[i].list.items[k].file, file) == 0) {
				a->view[i].cursor = k;
				break;
			}
		return;
	}
}
