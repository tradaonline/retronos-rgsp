/* Core options.
 *
 * A core declares what it can be configured with, and asks the frontend for
 * each value on demand. Before this, Diatom accepted the declarations and threw
 * them away, and answered every query with "not set" - so every core ran on its
 * built-in defaults and nothing was adjustable. Measured across the test matrix:
 * 17 to 40 options per core, all of them unreachable.
 *
 * Ownership, in the same split as everything else: **Diatom holds the
 * definitions and the current values; the launcher decides what those values
 * are.** Diatom has no opinion about whether a Genesis should be PAL, and no
 * way to ask - it has no UI.
 *
 * String lifetime: `key` and the values are copied, because a core may build
 * them dynamically. `desc` and the value list are BORROWED, which is safe
 * because a core's static data outlives every game: Diatom unloads only the
 * core that runs one game per load (core.c), and forgets that core's table
 * before it does (diatom_options_forget), until the core declares it again.
 * The oldest format's are the exception: each option's one string is split
 * into a description and values the table keeps (`legacy`), freed when the
 * core declares again or is forgotten.
 *
 * Per-core tables, because a resident process runs many cores and a core asking
 * for "gambatte_gb_colorization" must not be answered from PicoDrive's table.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "diatom.h"

/* One table per core the process keeps open. Eight until 2026-11-06, while the
 * registry went to 16 and then 32: from the ninth core a run opened, bind
 * found no free table and the core got no options, its own defaults included.
 * pcsx_rearmed then disables its memory card ("non memcard1 config?"), so a
 * PlayStation game started after eight other systems loaded no save and kept
 * none, NeoCD ignored the BIOS ZyperOS asks for, and mupen64plus_next crashed
 * Diatom three frames into its game ("free(): invalid size"; the same core
 * as the first of a run, with a table, ran). Seen in QEMU after one game on
 * each of 25 shelves, and again after 16 systems in a row.
 * A table is about 34 KB, in zeroed memory that costs nothing until a core
 * binds it. */
#define MAX_TABLES  DIATOM_MAX_RESIDENT
#define MAX_OPTS    96      /* measured worst case is 40; headroom is cheap */
/* What a launcher asks for one game. 32 until 2026-11-22: ZyperOS sends
 * every system's options to every game (some 20), and the Game Boy's Link
 * Cable (its src/link.h) adds Gambatte's fourteen, the mode, the port and
 * the server's address a digit a key; the 33rd was refused. 208 bytes an
 * entry. */
#define MAX_PENDING 64

typedef struct {
	char        key[80];
	char        value[128];         /* current, always one of the core's */
	char        deflt[128];
	const char *desc;               /* borrowed; see the note above */
	const struct retro_core_option_value *values;   /* borrowed, NULL-terminated */
	int         nvalues;
} diatom_option;

typedef struct {
	const void   *owner;            /* the diatom_core this belongs to */
	diatom_option opt[MAX_OPTS];
	int           n;
	bool          dirty;            /* a value changed since the core last asked */
	/* The oldest format's descriptions and values, split from the core's
	 * strings (diatom_options_define_vars); NULL for the other formats */
	char         *legacy;
} diatom_option_table;

static diatom_option_table  g_tables[MAX_TABLES];
static diatom_option_table *g_active;

/* Values named before the core has declared anything - the command line is
 * parsed long before retro_set_environment runs. Applied when definitions
 * arrive, so ordering does not matter to the caller. */
static struct { char key[80], value[128]; } g_pending[MAX_PENDING];
static int g_npending;

static void log_(diatom_log_level lvl, const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
	diatom_port_log(lvl, buf);
}

void diatom_options_bind(const void *owner)
{
	int i;

	for (i = 0; i < MAX_TABLES; i++)
		if (g_tables[i].owner == owner) { g_active = &g_tables[i]; return; }
	for (i = 0; i < MAX_TABLES; i++)
		if (!g_tables[i].owner) {
			memset(&g_tables[i], 0, sizeof g_tables[i]);
			g_tables[i].owner = owner;
			g_active = &g_tables[i];
			return;
		}
	log_(DIATOM_LOG_WARN, "options: no free table; options disabled for this core");
	g_active = NULL;
}

/* `t` with no options, as a core declaring them again starts it */
static void empty_table(diatom_option_table *t)
{
	free(t->legacy);
	t->legacy = NULL;
	t->n = 0;
}

/* Before a core is unloaded: its table empties, keeping the slot, so nothing
 * points into the library once it is gone. The core declares its options
 * again when it is next opened. */
void diatom_options_forget(const void *owner)
{
	int i;

	for (i = 0; i < MAX_TABLES; i++)
		if (g_tables[i].owner == owner) {
			empty_table(&g_tables[i]);
			g_tables[i].dirty = false;
		}
}

static diatom_option *find(const char *key)
{
	int i;
	if (!g_active || !key) return NULL;
	for (i = 0; i < g_active->n; i++)
		if (!strcmp(g_active->opt[i].key, key)) return &g_active->opt[i];
	return NULL;
}

/* A value the caller asked for is only honored if the core offers it. A core
 * handed a value outside its own list is entitled to do anything at all. */
static bool offered(const diatom_option *o, const char *value)
{
	int i;
	if (!o->values) return true;    /* a legacy one with no ';' declared no list */
	for (i = 0; i < o->nvalues; i++)
		if (o->values[i].value && !strcmp(o->values[i].value, value)) return true;
	return false;
}

static void apply_pending(diatom_option *o)
{
	int i;
	for (i = 0; i < g_npending; i++) {
		if (strcmp(g_pending[i].key, o->key)) continue;
		if (!offered(o, g_pending[i].value)) {
			log_(DIATOM_LOG_WARN, "options: %s does not offer '%s'; keeping '%s'",
			     o->key, g_pending[i].value, o->deflt);
			continue;
		}
		snprintf(o->value, sizeof o->value, "%s", g_pending[i].value);
		log_(DIATOM_LOG_INFO, "options: %s = %s", o->key, o->value);
	}
}

static diatom_option *add(const char *key, const char *deflt)
{
	diatom_option *o;

	if (!g_active || !key || !*key) return NULL;
	if (g_active->n >= MAX_OPTS) {
		log_(DIATOM_LOG_WARN, "options: table full at %d, dropping %s", MAX_OPTS, key);
		return NULL;
	}
	o = &g_active->opt[g_active->n++];
	memset(o, 0, sizeof *o);
	snprintf(o->key, sizeof o->key, "%s", key);
	if (deflt) {
		snprintf(o->deflt, sizeof o->deflt, "%s", deflt);
		snprintf(o->value, sizeof o->value, "%s", deflt);
	}
	return o;
}

void diatom_options_define(const struct retro_core_option_definition *defs)
{
	const struct retro_core_option_definition *d;

	if (!defs || !g_active) return;
	empty_table(g_active);

	for (d = defs; d->key; d++) {
		diatom_option *o = add(d->key, d->default_value);
		int i;
		if (!o) break;
		o->desc   = d->desc;
		o->values = d->values;
		for (i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && d->values[i].value; i++)
			;
		o->nvalues = i;
		apply_pending(o);
	}
	log_(DIATOM_LOG_INFO, "options: core declared %d (v1)", g_active->n);
}

static const struct retro_core_option_definition *
find_v1_def(const struct retro_core_option_definition *defs, const char *key)
{
	const struct retro_core_option_definition *d;

	if (!defs || !key) return NULL;
	for (d = defs; d->key; d++)
		if (!strcmp(d->key, key)) return d;
	return NULL;
}

void diatom_options_define_intl(const struct retro_core_options_intl *in)
{
	const struct retro_core_option_definition *d, *us, *local;
	int translated = 0;

	if (!in || !g_active) return;
	us = in->us;
	local = in->local;
	if (!us) {
		diatom_options_define(local);
		return;
	}
	if (!local) {
		diatom_options_define(us);
		return;
	}
	empty_table(g_active);
	for (d = us; d->key; d++) {
		const struct retro_core_option_definition *l = find_v1_def(local, d->key);
		diatom_option *o = add(d->key, d->default_value);
		int i;

		if (!o) break;
		if (l && l->desc) {
			o->desc = l->desc;
			translated++;
		} else {
			o->desc = d->desc;
		}
		o->values = d->values;
		for (i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && d->values[i].value; i++)
			;
		o->nvalues = i;
		apply_pending(o);
	}
	log_(DIATOM_LOG_INFO, "options: core declared %d (v1, %d translated)",
	     g_active->n, translated);
}

void diatom_options_define_v2(const struct retro_core_options_v2 *v2)
{
	const struct retro_core_option_v2_definition *d;

	if (!v2 || !v2->definitions || !g_active) return;
	empty_table(g_active);

	for (d = v2->definitions; d->key; d++) {
		diatom_option *o = add(d->key, d->default_value);
		int i;
		if (!o) break;
		o->desc   = d->desc;
		o->values = d->values;
		for (i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && d->values[i].value; i++)
			;
		o->nvalues = i;
		apply_pending(o);
	}
	log_(DIATOM_LOG_INFO, "options: core declared %d", g_active->n);
}

static const struct retro_core_option_v2_definition *
find_v2_def(const struct retro_core_options_v2 *v2, const char *key)
{
	const struct retro_core_option_v2_definition *d;

	if (!v2 || !v2->definitions || !key) return NULL;
	for (d = v2->definitions; d->key; d++)
		if (!strcmp(d->key, key)) return d;
	return NULL;
}

void diatom_options_define_v2_intl(const struct retro_core_options_v2 *us,
                                   const struct retro_core_options_v2 *local)
{
	const struct retro_core_option_v2_definition *d;
	int translated = 0;

	if (!us || !us->definitions) {
		diatom_options_define_v2(local);
		return;
	}
	if (!local || !local->definitions) {
		diatom_options_define_v2(us);
		return;
	}
	if (!g_active) return;
	empty_table(g_active);

	/* Keys, defaults and values from us (SETOPT needs the English values).
	 * desc from local when the core filled it for GET_LANGUAGE. */
	for (d = us->definitions; d->key; d++) {
		const struct retro_core_option_v2_definition *l = find_v2_def(local, d->key);
		diatom_option *o = add(d->key, d->default_value);
		int i;

		if (!o) break;
		if (l && l->desc) {
			o->desc = l->desc;
			translated++;
		} else {
			o->desc = d->desc;
		}
		o->values = d->values;
		for (i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && d->values[i].value; i++)
			;
		o->nvalues = i;
		apply_pending(o);
	}
	log_(DIATOM_LOG_INFO, "options: core declared %d (%d translated)",
	     g_active->n, translated);
}

/* The pre-v1 format (SET_VARIABLES): value is "Description; first|second|third",
 * the text before the first ';' the option's title, the rest its values, the
 * first one the default (libretro.h, struct retro_variable). Split here into
 * the description and the values the other formats give, in one block of the
 * table's own: libretro.h says the frontend keeps its own copy, and a core
 * may build the string for each game (DSperate's GBA games in slot 2).
 *
 * Until 1.1.2 only the default was taken from it: the OPTION line had an
 * empty values= and the whole string as its desc, so Core Settings showed
 * "JIT recompiler (restart); enabled|disabled" with nothing Left or Right
 * could step to, and SETOPT took any value at all. Three shipped cores
 * declare this way, seen through Diatom's answers to retro_set_environment
 * (2026-12-15): DSperate (the Nintendo DS), ParallelN64 (the Nintendo 64)
 * and YabaSanshiro (the Saturn). */
void diatom_options_define_vars(const struct retro_variable *vars)
{
	const struct retro_variable *v;
	struct retro_core_option_value *val;
	size_t nval = 0, chars = 0;
	char *text;

	if (!vars || !g_active) return;
	empty_table(g_active);

	/* The block: every option's values, each list ended by a NULL value,
	 * then a copy of each string, cut at its ';' and at each '|' after it */
	for (v = vars; v->key; v++) {
		const char *p = v->value ? strchr(v->value, ';') : NULL;

		if (!p) continue;
		for (nval += 2; *p; p++) nval += *p == '|';
		chars += strlen(v->value) + 1;
	}
	if (nval && !(g_active->legacy = malloc(nval * sizeof *val + chars))) {
		log_(DIATOM_LOG_WARN, "options: no memory for the core's options");
		return;
	}
	/* Used only for an option with a ';', so only when the block is there */
	val = (struct retro_core_option_value *)(void *)g_active->legacy;
	text = val ? g_active->legacy + nval * sizeof *val : NULL;

	for (v = vars; v->key; v++) {
		const char *semi = v->value ? strchr(v->value, ';') : NULL;
		size_t len;
		diatom_option *o;
		char *s;
		int k = 0;

		if (!semi) {
			if (!add(v->key, NULL)) break;
			continue;
		}
		len = strlen(v->value) + 1;
		memcpy(text, v->value, len);
		text[semi - v->value] = '\0';
		for (s = text + (semi - v->value) + 1; *s == ' '; s++)
			;
		for (;;) {
			char *bar = strchr(s, '|');

			val[k].value = s;
			val[k++].label = NULL;
			if (!bar) break;
			*bar = '\0';
			s = bar + 1;
		}
		val[k].value = val[k].label = NULL;
		o = add(v->key, val[0].value);
		if (!o) break;
		o->desc = text;
		o->values = val;
		o->nvalues = k;
		apply_pending(o);
		text += len;
		val += k + 1;
	}
	log_(DIATOM_LOG_INFO, "options: core declared %d (legacy format)", g_active->n);
}

/* The Game Boy family's own screens (port/gles_draw.h, FAMILY) lay the panel's
 * colours over the core's picture, so the core must not have done it already:
 * the Game Boy's grey, the Color's and the Advance's with no colour
 * correction. While such a filter is on, these answer the core in place of
 * the value the table holds, which stays what the player chose: Core Settings
 * shows that, and it is back the moment the filter goes. A value the core
 * does not offer is not said. */
static const struct { bool dots; const char *key, *value; } LOOK[] = {
	{ true,  "gambatte_gb_colorization",      "internal" },
	{ true,  "gambatte_gb_internal_palette",  "GBC - Grayscale" },
	{ true,  "mgba_gb_colors",                "Grayscale" },
	{ false, "gambatte_gbc_color_correction", "disabled" },
	{ false, "mgba_color_correction",         "OFF" },
	{ false, "gpsp_color_correction",         "disabled" },
};
static diatom_filter g_look;

static const char *look_value(diatom_filter f, const diatom_option *o)
{
	const bool dots = f >= DIATOM_FILTER_DMG && f <= DIATOM_FILTER_LIGHT;
	size_t i;

	if (!dots && f != DIATOM_FILTER_GBC && f != DIATOM_FILTER_GBA) return NULL;
	for (i = 0; i < sizeof LOOK / sizeof LOOK[0]; i++)
		if (LOOK[i].dots == dots && !strcmp(LOOK[i].key, o->key) && offered(o, LOOK[i].value))
			return LOOK[i].value;
	return NULL;
}

void diatom_options_look(diatom_filter filter)
{
	const diatom_filter was = g_look;
	int i;

	g_look = filter;
	if (!g_active || was == filter) return;
	/* The core asks again only when told something changed */
	for (i = 0; i < g_active->n; i++) {
		const diatom_option *o = &g_active->opt[i];
		const char *a = look_value(was, o), *b = look_value(filter, o);

		if (strcmp(a ? a : o->value, b ? b : o->value)) g_active->dirty = true;
	}
}

const char *diatom_options_get(const char *key)
{
	diatom_option *o = find(key);
	const char *look = o ? look_value(g_look, o) : NULL;

	if (look) return look;
	return (o && o->value[0]) ? o->value : NULL;
}

/* Forget every value the launcher asked for. Called when a game ends, so the
 * next one starts from the core's own defaults plus whatever the launcher sends
 * for THAT game.
 *
 * Without this they were permanent. A core re-declares its options on every
 * load and `define_v2` rebuilds the table at those defaults, so the only thing
 * carrying a value across launches was this list - and it carried it to every
 * core that ever declared the same key. Measured 2026-08-28: ZyperOS pins
 * mgba_gb_model=Game Boy for its Game Boy folder, and Game Boy COLOR titles
 * launched afterwards came up in DMG green, because the same mgba serves both
 * and the pending value outlived the game it was for. Dragon Warrior III is a
 * 0xC0 cartridge and showed its own "only for Game Boy Color" warning screen.
 *
 * Per-launch is also the right model rather than merely the fixed one: the
 * launcher drives, and an option it set for one game is not a standing
 * instruction about the next. */
void diatom_options_clear_pending(void)
{
	g_npending = 0;
}

bool diatom_options_set(const char *key, const char *value)
{
	diatom_option *o = find(key);

	if (!key || !value) return false;

	/* Recorded as INTENT, always, whether or not the core has declared this key
	 * yet. The table below is the core's current state; this list is what the
	 * caller asked for, and the two are not the same thing.
	 *
	 * Both halves of that were bugs, found on 2026-08-28. Writing only the
	 * table lost the value: a core re-declares its options on every
	 * retro_load_game and define_v2 rebuilds the table at its defaults, so an
	 * option set on a resident core was wiped by the very load it was sent
	 * for, and a launcher's setting worked exactly once per core per process.
	 * Writing only the list, appended, leaked the other way - a launcher
	 * stating its preferences before every launch added an entry each time and
	 * was refused on the 33rd.
	 *
	 * So: keyed, and dropped when a game ends by
	 * diatom_options_clear_pending(). Intent survives the core re-declaring
	 * and does not survive the game it was for, which is what kept
	 * mgba_gb_model=Game Boy from a Game Boy launch and applied it to the Game
	 * Boy COLOR title after it - same core, different machine. */
	{
		int i;
		for (i = 0; i < g_npending; i++)
			if (!strcmp(g_pending[i].key, key)) break;
		if (i == g_npending) {
			if (g_npending >= MAX_PENDING) return false;
			snprintf(g_pending[i].key, sizeof g_pending[0].key, "%s", key);
			g_npending++;
		}
		snprintf(g_pending[i].value, sizeof g_pending[0].value, "%s", value);
	}

	if (!o) return true;             /* not declared yet; apply_pending will */
	if (!offered(o, value)) {
		log_(DIATOM_LOG_WARN, "options: %s does not offer '%s'", key, value);
		return false;
	}
	if (strcmp(o->value, value)) {
		snprintf(o->value, sizeof o->value, "%s", value);
		g_active->dirty = true;
	}
	return true;
}

/* Cores poll this every frame - all six measured do - so it must stay cheap and
 * must report a change exactly once. */
bool diatom_options_take_update(void)
{
	bool d;
	if (!g_active) return false;
	d = g_active->dirty;
	g_active->dirty = false;
	return d;
}


/* One line per option, for a launcher building a menu. Values are pipe-joined
 * because the protocol is tab-separated, so a tab inside a field would be
 * indistinguishable from the end of it.
 *
 * Then labels=, the words the core gives each value ("MVS Europe/Asia
 * (English)" for FBNeo's MVS_EUR), pipe-joined in the values' order, last on
 * the line and only when some value has a label that is not its value: a
 * menu shows "AES_JAP" otherwise. A label with a tab, a newline or a pipe in
 * it has a space there instead; for a value with none, an empty one or one
 * too long to keep (as long as a value may be, below), the value stands in.
 *
 * Every line fits what proto.c sends of one (1022 characters), and a list
 * that does not is carried on, whole values only: the OPTION line says
 * more=N, and N lines `OPTMORE key=<key> values=<the next values>` follow
 * it at once, each with the labels of its own values. Until 2026-12-01 the
 * values went into 512 bytes and stopped wherever that ran out: Gambatte's
 * Internal Palette ended in "Sp", half of "Special 3", and picking it was
 * ERROR code=bad_option. An older launcher ignores OPTMORE (an unknown
 * verb) and offers the first line's values, every one of them whole.
 *
 * A value is offered only when it comes back: one Diatom can hold (value[]
 * and SETOPT's pending value[] are 128 bytes) with no pipe, tab or newline in
 * it. libretro allows 128 values (RETRO_NUM_CORE_OPTION_VALUES_MAX), so a
 * list is at most 128 x 128 bytes, a few dozen lines. */
#define LINE_MAX_SENT 1022   /* what proto.c sends of a line */
#define VALUE_ROOM    ((int)sizeof ((diatom_option *)0)->value)
/* The OPTION line's own fields before the values, the description cut to
 * fit: room for "\tmore=128", and a value and its label after them */
#define HEAD_MAX      (LINE_MAX_SENT - 9 - 2 * (8 + VALUE_ROOM))

static bool offerable(const char *v)
{
	return v && v[0] && strlen(v) < (size_t)VALUE_ROOM && !strpbrk(v, "|\t\r\n");
}

/* What labels= says for value j: its label, or the value itself standing in
 * for none, an empty one or one too long to keep */
static const char *label_of(const diatom_option *o, int j)
{
	const char *l = o->values[j].label;

	return l && l[0] && strlen(l) < (size_t)VALUE_ROOM ? l : o->values[j].value;
}

static bool has_labels(const diatom_option *o)
{
	int j;

	for (j = 0; j < o->nvalues; j++)
		if (offerable(o->values[j].value) && strcmp(label_of(o, j), o->values[j].value)) return true;
	return false;
}

/* `s` onto `line` at *used, a tab, newline or pipe as a space */
static void put_clean(char *line, size_t *used, const char *s)
{
	for (; *s; s++) line[(*used)++] = *s == '\t' || *s == '\n' || *s == '\r' || *s == '|' ? ' ' : *s;
	line[*used] = '\0';
}

/* The values from `*j` that fit in `room` characters, labels too when `lab`,
 * appended to `line` at *used as "\tvalues=...[\tlabels=...]"; *j moves past
 * them (and past any not offered). False when none was left. */
static bool put_values(char *line, size_t *used, size_t room, const diatom_option *o, int *j, bool lab)
{
	char labs[LINE_MAX_SENT + 1];
	size_t lu = 0, vu = 0, start = *used;
	int k = *j, n = 0;

	labs[0] = '\0';
	memcpy(line + *used, "\tvalues=", 8);
	*used += 8;
	line[*used] = '\0';
	for (; k < o->nvalues; k++) {
		const char *v = o->values[k].value, *l;
		size_t need;

		if (!offerable(v)) continue;
		l = lab ? label_of(o, k) : "";
		need = (n ? 1 : 0) + strlen(v) + (lab ? (n ? 1 : 0) + strlen(l) : 0);
		if (8 + vu + (lab ? 8 + lu : 0) + need > room) break;
		if (n) { line[(*used)++] = '|'; vu++; }
		memcpy(line + *used, v, strlen(v));
		*used += strlen(v);
		vu += (n ? 1 : 0) + strlen(v);
		line[*used] = '\0';
		if (lab) {
			if (n) labs[lu++] = '|';
			put_clean(labs, &lu, l);
		}
		n++;
	}
	*j = k;
	if (!n) {
		*used = start;
		line[*used] = '\0';
		return false;
	}
	if (lab) {
		memcpy(line + *used, "\tlabels=", 8);
		*used += 8;
		memcpy(line + *used, labs, lu + 1);
		*used += lu;
	}
	return true;
}

/* How many OPTMORE lines follow `o`'s OPTION line, its values from `j` on */
static int more_lines(const diatom_option *o, int j, bool lab, size_t room)
{
	char scratch[LINE_MAX_SENT + 1];
	int n = 0;

	for (;;) {
		size_t used = 0;

		if (!put_values(scratch, &used, room, o, &j, lab)) return n;
		n++;
	}
}

void diatom_options_emit(void)
{
	int i;

	if (!g_active) { diatom_proto_send("OPTIONS\tcount=0"); return; }
	diatom_proto_send("OPTIONS\tcount=%d", g_active->n);
	for (i = 0; i < g_active->n; i++) {
		const diatom_option *o = &g_active->opt[i];
		const bool lab = o->values && has_labels(o);
		char line[LINE_MAX_SENT + 1], tail[LINE_MAX_SENT + 1];
		size_t used, room, more_room;
		int j = 0, more = 0, cut;

		/* Head: key, value, default; then the first values; then desc
		 * (cut to fit, at a character's start), more= and labels= */
		used = (size_t)snprintf(line, sizeof line, "OPTION\tkey=%s\tvalue=%s\tdefault=%s",
		                        o->key, o->value, o->deflt);
		snprintf(tail, sizeof tail, "\tdesc=");
		cut = (int)strlen(tail);
		if (o->desc) {
			size_t at = strlen(tail), k;

			for (k = 0; o->desc[k] && used + at < HEAD_MAX; k++) {
				char c = o->desc[k];

				tail[at++] = c == '\t' || c == '\n' || c == '\r' ? ' ' : c;
				if (((unsigned char)o->desc[k + 1] & 0xC0) != 0x80) cut = (int)at;
			}
			tail[cut] = '\0';
		}
		if (!o->values) {
			diatom_proto_send("%s\tvalues=%s", line, tail);
			continue;
		}
		room = LINE_MAX_SENT - used - strlen(tail) - 9;
		more_room = LINE_MAX_SENT - strlen("OPTMORE\tkey=") - strlen(o->key);
		{
			/* The first line's values, in a copy so desc goes after them */
			char vals[LINE_MAX_SENT + 1];
			size_t vu = 0;
			int k = 0;

			vals[0] = '\0';
			if (put_values(vals, &vu, room, o, &k, lab)) {
				char *lp = lab ? strstr(vals, "\tlabels=") : NULL;

				if (lp) *lp = '\0';
				used += (size_t)snprintf(line + used, sizeof line - used, "%s%s", vals, tail);
				more = more_lines(o, k, lab, more_room);
				if (more) used += (size_t)snprintf(line + used, sizeof line - used, "\tmore=%d", more);
				if (lp) {
					*lp = '\t';
					snprintf(line + used, sizeof line - used, "%s", lp);
				}
			} else {
				snprintf(line + used, sizeof line - used, "\tvalues=%s", tail);
			}
			j = k;
		}
		diatom_proto_send("%s", line);
		while (more-- > 0) {
			used = (size_t)snprintf(line, sizeof line, "OPTMORE\tkey=%s", o->key);
			if (!put_values(line, &used, more_room, o, &j, lab)) break;
			diatom_proto_send("%s", line);
		}
	}
}

void diatom_options_list(void)
{
	int i, j;

	if (!g_active) { printf("diatom: no options table\n"); return; }
	printf("diatom: %d core option(s)\n", g_active->n);
	for (i = 0; i < g_active->n; i++) {
		const diatom_option *o = &g_active->opt[i];
		printf("  %-40s = %-20s %s\n", o->key, o->value,
		       o->desc ? o->desc : "");
		if (!o->values) continue;
		printf("      ");
		for (j = 0; j < o->nvalues; j++)
			printf("%s%s", j ? " | " : "", o->values[j].value);
		printf("\n");
	}
}
