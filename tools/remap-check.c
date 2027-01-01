/* SPDX-License-Identifier: GPL-3.0-only */
/* The remap rules (src/remap.c) and the choices a system offers
 * (src/controls.c):
 *
 *     make check-remap
 *
 * No SDL, no device. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/config.h"
#include "../src/controls.h"
#include "../src/db.h"
#include "../src/i18n.h"
#include "../src/library.h"
#include "../src/p8pad.h"
#include "../src/device/brick_input.h"
#include "../src/device/pixel2_input.h"
#include "../src/device/r36s_input.h"
#include "../src/device/smartpro_input.h"
#include "../src/padglyph.h"
#include "../src/remap.h"
#include "../src/remapstore.h"

static int fails;

static void report(int ok, const char *name)
{
	printf("  %s %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) fails++;
}

#define DC_MAP "a:b,b:a,x:y,y:x,l1:l2,l2:l1,r1:r2,r2:r1"
#define N64_MAP "select:r2,r2:none,a:b,b:y,y:none,select+a:a,select+b:b,select+y:y,select+x:x"

static rm_table parsed(const char *spec)
{
	rm_table t;

	rm_identity(&t);
	if (!rm_parse(spec, &t)) printf("  (bad spec in the check: %s)\n", spec);
	return t;
}

static void parse_format_roundtrip(void)
{
	rm_table t = parsed(DC_MAP), u;
	char out[200];
	bool ok;

	rm_format(&t, out, sizeof out);
	ok = rm_parse(out, &u) && rm_equal(&t, &u);
	/* the same eight pairs, in the table's order */
	ok = ok && strlen(out) == strlen(DC_MAP) && strstr(out, "l1:l2") && strstr(out, "r2:r1") &&
	     strstr(out, "a:b") && strstr(out, "y:x");
	report(ok, "parse_format_roundtrip");
}

static void parse_rules(void)
{
	rm_table t;
	char out[100];
	bool ok;

	rm_identity(&t);
	ok = !rm_parse("a:zz", &t) && !rm_parse("a:b,menu:a", &t) && !rm_parse("a", &t) &&
	     !rm_parse("x:a~0", &t) && !rm_parse("x:a~31", &t) && !rm_parse("x:none~3", &t);
	t = parsed("a:b,a:x,x:a~3,y:none");
	ok = ok && t.b[RM_A].to == RT_X && t.b[RM_X].to == RT_A && t.b[RM_X].turbo == 3 &&
	     t.b[RM_Y].to == RM_NONE;
	rm_format(&t, out, sizeof out);
	ok = ok && !strcmp(out, "a:x,x:a~3,y:none");
	rm_identity(&t);
	rm_format(&t, out, sizeof out);
	ok = ok && !strcmp(out, "identity") && rm_parse("identity", &t) && rm_parse("", &t);
	report(ok, "parse_rules");
}

static void swap_y_cross(void)
{
	rm_table base, t;

	rm_identity(&base);
	rm_set(&t, &base, RM_Y, (rm_choice){ RT_B, 0 });
	report(t.b[RM_Y].to == RT_B && t.b[RM_B].to == RT_Y && t.b[RM_A].to == RT_A,
	       "swap_y_cross");
}

static void turbo_never_swaps(void)
{
	rm_table base, t;

	rm_identity(&base);
	rm_set(&t, &base, RM_Y, (rm_choice){ RT_B, 3 });
	report(t.b[RM_Y].to == RT_B && t.b[RM_Y].turbo == 3 && t.b[RM_B].to == RT_B &&
	       t.b[RM_B].turbo == 0, "turbo_never_swaps");
	rm_set(&t, &base, RM_Y, (rm_choice){ RM_NONE, 0 });
	report(t.b[RM_B].to == RT_B && t.b[RM_Y].to == RM_NONE, "none_never_swaps");
}

static void steps_do_not_pile(void)
{
	rm_table base, t;

	rm_identity(&base);
	rm_set(&t, &base, RM_Y, (rm_choice){ RT_B, 0 });
	rm_set(&t, &base, RM_Y, (rm_choice){ RT_X, 0 });
	report(t.b[RM_B].to == RT_B && t.b[RM_X].to == RT_Y && t.b[RM_Y].to == RT_X,
	       "steps_do_not_pile");
}

static void none_warns(void)
{
	rm_table def, t;
	int targets[RT_COUNT], n;
	bool ok;

	rm_identity(&def);
	rm_set(&t, &def, RM_B, (rm_choice){ RM_NONE, 0 });
	n = rm_unreached(&def, &t, targets, RT_COUNT);
	ok = n == 1 && targets[0] == RT_B;
	/* a turbo of B is a button for B (Y, which gave Y, is what is left) */
	rm_set(&t, &t, RM_Y, (rm_choice){ RT_B, 3 });
	n = rm_unreached(&def, &t, targets, RT_COUNT);
	report(ok && n == 1 && targets[0] == RT_Y, "none_warns");
}

/* Stick On/Off and Stick While Held: `stick` and `stickhold` in the map,
 * never a turbo, a swap as a game button's, and no game button to lose */
static void stick_choices(void)
{
	rm_table def, t;
	int targets[RT_COUNT], n;
	char out[100];
	bool ok;

	t = parsed("r2:stick,l2:stickhold");
	ok = t.b[RM_R2].to == RM_STICK_TOGGLE && t.b[RM_L2].to == RM_STICK_HOLD && rm_has_stick(&t);
	rm_format(&t, out, sizeof out);
	ok = ok && !strcmp(out, "l2:stickhold,r2:stick");
	ok = ok && !rm_parse("r2:stick~3", &t) && !rm_parse("r2:stickhold~3", &t) && !rm_parse("r2:sticks", &t);
	rm_identity(&t);
	ok = ok && !rm_has_stick(&t);
	/* given to Y while R2 has it: R2 takes Y's, one button turns the stick */
	def = parsed("r2:stick");
	rm_set(&t, &def, RM_Y, (rm_choice){ RM_STICK_TOGGLE, 0 });
	ok = ok && t.b[RM_Y].to == RM_STICK_TOGGLE && t.b[RM_R2].to == RT_Y;
	/* R2 given Nothing loses no game button: the stick is none of the game's */
	rm_set(&t, &def, RM_R2, (rm_choice){ RM_NONE, 0 });
	n = rm_unreached(&def, &t, targets, RT_COUNT);
	ok = ok && n == 0;
	/* and kept as pairs over the default, read back */
	rm_set(&t, &def, RM_L2, (rm_choice){ RM_STICK_HOLD, 0 });
	rm_store(&def, &t, out, sizeof out);
	ok = ok && !strcmp(out, "1;l2:stickhold");
	report(ok && rm_load(&def, out, &t) && t.b[RM_L2].to == RM_STICK_HOLD && t.b[RM_R2].to == RM_STICK_TOGGLE,
	       "stick_choices");
}

/* Hold-modifier turbo (`r2:turbo` / `r2:turbo~N`) */
static void turbo_hold_map(void)
{
	rm_table def, t;
	int targets[RT_COUNT];
	char out[256];
	bool ok;

	t = parsed("r2:turbo");
	ok = t.b[RM_R2].to == RM_TURBO_HOLD && t.b[RM_R2].turbo == 0;
	rm_format(&t, out, sizeof out);
	ok = ok && !strcmp(out, "r2:turbo");
	t = parsed("r2:turbo~3");
	rm_format(&t, out, sizeof out);
	ok = ok && t.b[RM_R2].to == RM_TURBO_HOLD && t.b[RM_R2].turbo == 0 && !strcmp(out, "r2:turbo");
	t = parsed("r2:turbo~5");
	rm_format(&t, out, sizeof out);
	ok = ok && t.b[RM_R2].to == RM_TURBO_HOLD && t.b[RM_R2].turbo == 5 && !strcmp(out, "r2:turbo~5");
	ok = ok && !rm_parse("r2:turbo~0", &t) && !rm_parse("r2:turbo~31", &t) && !rm_parse("r2:turbos", &t);
	/* store / load round-trip */
	rm_identity(&def);
	t = parsed("r2:turbo");
	rm_store(&def, &t, out, sizeof out);
	ok = ok && !strcmp(out, "1;r2:turbo") && rm_load(&def, out, &t) && t.b[RM_R2].to == RM_TURBO_HOLD;
	t = parsed("l2:turbo~5");
	rm_store(&def, &t, out, sizeof out);
	ok = ok && !strcmp(out, "1;l2:turbo~5") && rm_load(&def, out, &t) &&
	     t.b[RM_L2].to == RM_TURBO_HOLD && t.b[RM_L2].turbo == 5;
	/* clearing r2:turbo loses no game button */
	def = parsed("r2:turbo");
	rm_set(&t, &def, RM_R2, (rm_choice){ RM_NONE, 0 });
	ok = ok && rm_unreached(&def, &t, targets, RT_COUNT) == 0;
	/* PICO-8 pad line ignores RM_TURBO_HOLD */
	{
		const dev_sdl_pad pad = PIXEL2_SDL_PAD;
		ok = ok && p8_pad_line(&def, &pad, out, sizeof out) && !strstr(out, "turbo") &&
		     !strstr(out, "righttrigger:b7");
	}
	report(ok, "turbo_hold_map");
}

/* Two buttons on one game button (issue #305): rm_share gives a button a
 * target with no swap, a step off a shared row swaps as ever, and a game
 * button no button gives still warns */
static void share_rules(void)
{
	rm_table def, t, u;
	int targets[RT_COUNT], n;
	char out[100];
	bool ok;

	rm_identity(&def);
	/* Y given B as well: both give B, and Y's own Y has no button now */
	rm_share(&t, &def, RM_Y, (rm_choice){ RT_B, 0 });
	ok = t.b[RM_Y].to == RT_B && t.b[RM_B].to == RT_B;
	n = rm_unreached(&def, &t, targets, RT_COUNT);
	ok = ok && n == 1 && targets[0] == RT_Y;
	/* kept as the pair it is, and read back */
	rm_store(&def, &t, out, sizeof out);
	ok = ok && !strcmp(out, "1;y:b") && rm_load(&def, out, &u) && rm_equal(&t, &u);
	/* X given A as well, the issue's own: A+X give A, B+Y give B */
	rm_share(&t, &t, RM_X, (rm_choice){ RT_A, 0 });
	ok = ok && t.b[RM_X].to == RT_A && t.b[RM_A].to == RT_A && t.b[RM_B].to == RT_B;
	/* the shared row unshared: B steps to X, and A, which gives... nothing
	 * gives X now but the swap's partner: X (the handheld's) keeps A, and
	 * the swap finds no one with X, so B gives X alone */
	rm_set(&u, &t, RM_B, (rm_choice){ RT_X, 0 });
	ok = ok && u.b[RM_B].to == RT_X && u.b[RM_Y].to == RT_B;
	/* a swap from a shared row hands its old value to the other button,
	 * which then shares it: Y (B, shared with B) given A swaps with A, so A
	 * gives B beside the B button */
	rm_set(&u, &t, RM_Y, (rm_choice){ RT_A, 0 });
	ok = ok && u.b[RM_Y].to == RT_A && u.b[RM_A].to == RT_B && u.b[RM_B].to == RT_B;
	report(ok, "share_rules");
}

static void store_equal_is_empty(void)
{
	rm_table def = parsed(DC_MAP);
	char out[100] = "x";

	rm_store(&def, &def, out, sizeof out);
	report(out[0] == '\0', "store_equal_is_empty");
}

static void store_load_roundtrip(void)
{
	rm_table def = parsed(DC_MAP), t, back;
	char out[200];
	bool ok;

	rm_set(&t, &def, RM_Y, (rm_choice){ RT_A, 0 });
	t.b[RM_R1] = (rm_choice){ RT_L1, 3 };
	t.b[RM_START] = (rm_choice){ RM_NONE, 0 };
	rm_store(&def, &t, out, sizeof out);
	ok = !strncmp(out, "1;", 2) && rm_load(&def, out, &back) && rm_equal(&t, &back);
	/* only what differs is kept */
	ok = ok && !strstr(out, "a:b") && strstr(out, "r1:l1~3") && strstr(out, "start:none");
	report(ok, "store_load_roundtrip");
}

static void stored_bad_version_falls_back(void)
{
	rm_table def = parsed(DC_MAP), out;

	memset(&out, 0, sizeof out);
	report(!rm_load(&def, "2;a:b", &out) && rm_equal(&out, &def),
	       "stored_bad_version_falls_back");
}

static void stored_bad_pair_falls_back(void)
{
	rm_table def = parsed(DC_MAP), out;
	bool ok;

	memset(&out, 0, sizeof out);
	ok = !rm_load(&def, "1;a:zz", &out) && rm_equal(&out, &def);
	ok = ok && !rm_load(&def, "1;x:a,a:zz", &out) && rm_equal(&out, &def);
	report(ok, "stored_bad_pair_falls_back");
}

/* What a cap gives while SELECT is held, as Diatom's env.c reads a table:
 * the layer's pair for it, else its plain binding. A target (RT_*), or
 * RM_NONE. */
static int under_select(const rm_table *t, int cap)
{
	static const char *const SPEC[RM_BUTTONS] = {
		"a", "b", "x", "y", "l1", "r1", "l2", "r2", "start", "select"
	};
	static const char *const TO[RT_COUNT] = {
		"up", "down", "left", "right", "a", "b", "x", "y",
		"l1", "r1", "l2", "r2", "select", "start"
	};
	char want[24];
	const char *p, *v;
	int k;

	snprintf(want, sizeof want, "select+%s:", SPEC[cap]);
	for (p = t->layer; (p = strstr(p, want)); p++) {
		if (p != t->layer && p[-1] != ',') continue;
		v = p + strlen(want);
		for (k = 0; k < RT_COUNT; k++)
			if (!strncmp(v, TO[k], strlen(TO[k])) && (v[strlen(TO[k])] == ',' || !v[strlen(TO[k])]))
				return k;
		return RM_NONE;
	}
	return t->b[cap].to;
}

/* The N64's C buttons are the core's own A, B, X and Y under SELECT (which
 * holds its R2): C right on the A cap, C down on B, C up on X, C left on Y */
static bool c_buttons(const rm_table *t)
{
	return t->b[RM_SELECT].to == RT_R2 && under_select(t, RM_A) == RT_A &&
	       under_select(t, RM_B) == RT_B && under_select(t, RM_X) == RT_X &&
	       under_select(t, RM_Y) == RT_Y;
}

/* A system's map| line as config/systems.cfg has it, not a copy of it, so a
 * change there is what this holds */
static bool map_of_cfg(const char *tag, char *out, size_t n)
{
	static systems_cfg all;
	int i;

	if (!cfg_load_systems("config/systems.cfg", &all)) return false;
	for (i = 0; i < all.count; i++)
		if (!strcmp(all.systems[i].tag, tag)) {
			snprintf(out, n, "%s", all.systems[i].map);
			return true;
		}
	return false;
}

static void n64_layer_survives_change(void)
{
	char map[160];
	rm_table def, t;
	bool ok = map_of_cfg("N64", map, sizeof map);

	ok = ok && !strcmp(map, N64_MAP);
	if (!ok) printf("    systems.cfg's map|N64 is \"%s\", this check's copy \"%s\"\n", map, N64_MAP);
	def = parsed(map);
	ok = ok && c_buttons(&def);
	/* A given the N64's B (the core's Y): its C right stays under SELECT */
	rm_set(&t, &def, RM_A, (rm_choice){ RT_Y, 0 });
	ok = ok && t.b[RM_A].to == RT_Y && c_buttons(&t);
	/* X, which reads Nothing, given the N64's A (the core's B): A takes
	 * what X gave, and SELECT+X is still C up, not a second C down */
	rm_set(&t, &def, RM_X, (rm_choice){ RT_B, 0 });
	ok = ok && t.b[RM_X].to == RT_B && t.b[RM_A].to == RT_X && c_buttons(&t);
	/* X given Z (the core's L2): L2 takes x, and C up is still on X */
	rm_set(&t, &def, RM_X, (rm_choice){ RT_L2, 0 });
	ok = ok && t.b[RM_X].to == RT_L2 && t.b[RM_L2].to == RT_X && c_buttons(&t);
	report(ok, "n64_layer_survives_change");
}

/* What each handheld button gives in a game of tag, by the core's own name
 * for it, with t as the table */
static bool gives(const char *tag, const rm_table *t, int button, const char *want)
{
	static const char *const NAME[RM_BUTTONS] = {
		"A", "B", "X", "Y", "L1", "R1", "L2", "R2", "START", "SELECT"
	};
	char s[64];

	ctl_remap_say(tag, NULL, NULL, t->b[button], s, sizeof s);
	if (strcmp(s, want)) printf("    %s: %s gives \"%s\", wanted \"%s\"\n", tag, NAME[button], s, want);
	return !strcmp(s, want);
}

/* The Saturn's pad on the handheld, from systems.cfg's own map|SATURN:
 * each face cap the button it names, and the shoulders as YabaSanshiro's
 * standalone and Beetle Saturn put them, the Saturn's C on R1 and its Z on
 * L1. With C on L1 (1.0.0 to 1.1.0), Virtua Fighter 2's kick was on no
 * button a player tried: its Guard, Punch and Kick are the pad's A, B and C,
 * and R1 gave the Z it does not use (r00zxx, 2026-11-20). */
static void saturn_buttons(void)
{
	char map[160];
	rm_table def, letters, t;
	bool ok = map_of_cfg("SATURN", map, sizeof map);

	if (!ok) printf("    no map|SATURN in config/systems.cfg\n");
	def = parsed(map);
	ok = ok && gives("SATURN", &def, RM_A, "A") && gives("SATURN", &def, RM_B, "B");
	ok = ok && gives("SATURN", &def, RM_X, "X") && gives("SATURN", &def, RM_Y, "Y");
	ok = ok && gives("SATURN", &def, RM_L1, "Z") && gives("SATURN", &def, RM_R1, "C");
	ok = ok && gives("SATURN", &def, RM_L2, "L") && gives("SATURN", &def, RM_R2, "R");
	ok = ok && gives("SATURN", &def, RM_START, "Start");
	/* Face Buttons still reads By Letter, and By Place moves the faces alone */
	ok = ok && ctl_letter_layout("SATURN", &letters) && rm_faces_of(&def, &letters) == 0;
	t = def;
	rm_identity(&letters);
	rm_faces(&t, &letters);
	ok = ok && gives("SATURN", &t, RM_A, "B") && gives("SATURN", &t, RM_B, "A") &&
	     gives("SATURN", &t, RM_R1, "C") && gives("SATURN", &t, RM_L1, "Z");
	/* A player's own pairs hold over the new default: the faces they set
	 * stay theirs, the shoulders they never set follow it */
	ok = ok && rm_load(&def, "1;a:x,x:b", &t);
	ok = ok && gives("SATURN", &t, RM_A, "Y") && gives("SATURN", &t, RM_X, "A") &&
	     gives("SATURN", &t, RM_R1, "C") && gives("SATURN", &t, RM_L1, "Z");
	/* and one who had put C on R1 under the old default keeps it there */
	ok = ok && rm_load(&def, "1;l1:r1,r1:l1", &t) && rm_equal(&t, &def);
	/* the core's C is the RetroPad's L, its Z the RetroPad's R (libretro.c) */
	ok = ok && def.b[RM_R1].to == RT_L1 && def.b[RM_L1].to == RT_R1;
	report(ok, "saturn_buttons");
}

static void letters_dc_place_identity(void)
{
	rm_table letters, t;
	bool ok;

	ok = ctl_letter_layout("DC", &letters);
	rm_identity(&t);
	rm_faces(&t, &letters);
	/* the letters: each cap the button it names, so the Dreamcast's A is the
	 * core's B (and so on) as map|DC has it */
	ok = ok && rm_faces_of(&t, &letters) == 0;
	rm_identity(&t);
	ok = ok && rm_faces_of(&t, &letters) == 1;
	rm_set(&t, &t, RM_A, (rm_choice){ RT_X, 0 });
	ok = ok && rm_faces_of(&t, &letters) == 2;
	rm_identity(&t);
	rm_faces(&t, &letters);
	ok = ok && t.b[RM_A].to == RT_B && t.b[RM_B].to == RT_A && t.b[RM_X].to == RT_Y &&
	     t.b[RM_Y].to == RT_X;
	report(ok, "letters_dc_place_identity");
}

static void letters_per_system(void)
{
	static const char *const yes[] = { "DC", "SATURN", "NGP", "NGPC" };
	static const char *const no[] = { "PS1", "PSP", "NAOMI", "NES", "GBA", "MD", "NEOGEO", "N64" };
	rm_table l;
	bool ok = true;
	size_t i;

	for (i = 0; i < sizeof yes / sizeof yes[0]; i++) {
		bool got = ctl_letter_layout(yes[i], &l);

		if (!got) printf("    %s should have a letter layout\n", yes[i]);
		ok = ok && got;
	}
	for (i = 0; i < sizeof no / sizeof no[0]; i++) {
		bool got = ctl_letter_layout(no[i], &l);

		if (got) printf("    %s should have none\n", no[i]);
		ok = ok && !got;
	}
	report(ok && !ctl_letter_layout("NOPE", &l), "letters_per_system");
}

static bool says(const char *tag, rm_choice c, const char *want)
{
	char s[64];

	ctl_remap_say(tag, NULL, NULL, c, s, sizeof s);
	if (strcmp(s, want)) printf("    %s said \"%s\", wanted \"%s\"\n", tag, s, want);
	return !strcmp(s, want);
}

static void choices_dc(void)
{
	static const char *const want[] = {
		"A", "B", "X", "Y", "L trigger", "R trigger", "Start",
		"Turbo A", "Turbo B", "Turbo X", "Turbo Y", "Nothing"
	};
	rm_choice c[24];
	int n = ctl_remap_choices("DC", NULL, NULL, DC_MAP, c, 24), i;
	bool ok = n == 12;

	for (i = 0; ok && i < n; i++) {
		char s[64];

		ctl_remap_say("DC", NULL, NULL, c[i], s, sizeof s);
		if (strcmp(s, want[i])) { printf("    %d: \"%s\" not \"%s\"\n", i, s, want[i]); ok = false; }
	}
	/* a short list is cut, not overrun */
	ok = ok && ctl_remap_choices("DC", NULL, NULL, DC_MAP, c, 5) == 5;
	ok = ok && c[11].to == RM_NONE;
	report(ok, "choices_dc");
}

static void choices_others(void)
{
	rm_choice c[24];
	int n = ctl_remap_choices("PS1", NULL, NULL, "", c, 24);
	/* the PlayStation: four faces, six others, four turbos, nothing */
	bool ok = n == 4 + 6 + 4 + 1;

	/* circle, cross, triangle, square first */
	ok = ok && c[0].to == RT_A && c[1].to == RT_B && c[2].to == RT_X && c[3].to == RT_Y;
	ok = ok && says("PS1", c[1], PAD_CROSS) && says("PS1", (rm_choice){ RT_B, 3 }, "Turbo " PAD_CROSS);
	ok = ok && ctl_remap_choices("NOPE", NULL, NULL, "", c, 24) == 0;
	/* the N64: its cap A gives the core's B, which the N64 calls A */
	n = ctl_remap_choices("N64", NULL, NULL, N64_MAP, c, 24);
	ok = ok && n > 0 && says("N64", c[0], "A") && says("N64", c[1], "B");
	report(ok, "choices_others");
}


/* ---- what is kept on the card (src/remapstore.c), in a temporary library ---- */

/* platform.c's, which this check does not link: the nine two-button systems'
 * turbo, as src/db.c seeds it */
const char *plat_turbo_map(const char *tag)
{
	return tag && !strcmp(tag, "NES") ? "x:a~3,y:b~3" : NULL;
}

static system_cfg sys_of(const char *tag, const char *map, const char *stick, bool off)
{
	system_cfg s;

	memset(&s, 0, sizeof s);
	snprintf(s.tag, sizeof s.tag, "%s", tag);
	snprintf(s.map, sizeof s.map, "%s", map);
	snprintf(s.stick, sizeof s.stick, "%s", stick);
	s.stick_off = off;
	return s;
}

static void game_key_deleted_when_equal_system(void)
{
	system_cfg s = sys_of("PS1", "", "plain", true);
	rm_table sys, t;
	bool ok;

	rms_game(&s, "Spyro.chd", &t);
	rm_set(&t, &t, RM_R1, (rm_choice){ RT_L1, 0 });
	rms_put(&s, "Spyro.chd", &t);
	ok = db_has(db_lib(), "map.PS1.Spyro.chd");
	rms_system(&s, &sys);
	rms_put(&s, "Spyro.chd", &sys);
	report(ok && !db_has(db_lib(), "map.PS1.Spyro.chd"), "game_key_deleted_when_equal_system");
}

static void system_key_deleted_when_equal_default(void)
{
	system_cfg s = sys_of("DC", "a:b,b:a", "dpad", true);
	rm_table def, t;
	bool ok;

	rms_default(&s, &def);
	rm_set(&t, &def, RM_START, (rm_choice){ RT_SELECT, 0 });
	rms_put(&s, NULL, &t);
	ok = db_has(db_lib(), "map.DC") && rms_system(&s, &t) && !rm_equal(&t, &def);
	rms_put(&s, NULL, &def);
	report(ok && !db_has(db_lib(), "map.DC") && !rms_system(&s, &t), "system_key_deleted_when_equal_default");
}

static void game_copies_system(void)
{
	system_cfg s = sys_of("SAT", "", "", false);
	rm_table sys, g, back;
	char v[200];
	bool ok;

	rm_identity(&sys);
	rm_set(&sys, &sys, RM_B, (rm_choice){ RT_Y, 0 });
	rms_put(&s, NULL, &sys);
	rms_game(&s, "Nights.chd", &g);
	rm_set(&g, &g, RM_R1, (rm_choice){ RT_L1, 0 });
	rms_put(&s, "Nights.chd", &g);
	/* the game's key holds the system's swap and R1, over ZyperOS's default */
	ok = db_get_str(db_lib(), "map.SAT.Nights.chd", v, sizeof v, NULL) && !strncmp(v, "1;", 2);
	ok = ok && strstr(v, "b:y") && strstr(v, "y:b") && strstr(v, "r1:l1");
	ok = ok && rms_game(&s, "Nights.chd", &back) && rm_equal(&back, &g);
	report(ok && back.b[RM_B].to == RT_Y && back.b[RM_R1].to == RT_L1, "game_copies_system");
}

static void game_ignores_later_system_change(void)
{
	system_cfg s = sys_of("SAT", "", "", false);
	rm_table sys, g, back;
	bool ok;

	rm_identity(&sys);
	rm_set(&sys, &sys, RM_B, (rm_choice){ RT_Y, 0 });
	rms_put(&s, NULL, &sys);
	rms_game(&s, "Panzer.chd", &g);
	rm_set(&g, &g, RM_R1, (rm_choice){ RT_L1, 0 });
	rms_put(&s, "Panzer.chd", &g);
	/* the system's swap is taken away: the game keeps it, and R1 */
	rm_identity(&sys);
	rms_put(&s, NULL, &sys);
	ok = rms_game(&s, "Panzer.chd", &back);
	ok = ok && back.b[RM_B].to == RT_Y && back.b[RM_Y].to == RT_B && back.b[RM_R1].to == RT_L1;
	/* a game set to the default under a system that differs keeps it */
	rm_set(&sys, &sys, RM_B, (rm_choice){ RT_Y, 0 });
	rms_put(&s, NULL, &sys);
	rm_identity(&g);
	rms_put(&s, "Panzer.chd", &g);
	ok = ok && rms_game(&s, "Panzer.chd", &back) && back.b[RM_B].to == RT_B;
	/* a game without a key of its own follows the system */
	rms_game(&s, "Other.chd", &back);
	report(ok && back.b[RM_B].to == RT_Y, "game_ignores_later_system_change");
}

static void stick_default_n64_on_dc_off(void)
{
	system_cfg n64 = sys_of("N64", "", "dpad", false), dc = sys_of("DC", "", "dpad", true);
	system_cfg psp = sys_of("PSP", "", "toggle", false), none = sys_of("NES", "", "", false);

	report(rms_stick_default(&n64) && rms_stick_get(&n64, "mario.z64") &&
	       !rms_stick_default(&dc) && !rms_stick_get(&dc, "soul.chd") &&
	       !rms_stick_default(&psp) && !rms_stick_get(&psp, "gow.iso") &&
	       !rms_stick_offered(&none) && !rms_stick_get(&none, "x.nes"),
	       "stick_default_n64_on_dc_off");
}

static void stick_put_default_deletes(void)
{
	system_cfg n64 = sys_of("N64", "", "dpad", false), psp = sys_of("PSP", "", "toggle", false);
	bool ok;

	rms_stick_put(&n64, "z.z64", false);
	ok = db_has(db_lib(), "stick.N64.z.z64") && !rms_stick_get(&n64, "z.z64");
	rms_stick_put(&n64, "z.z64", true);
	ok = ok && !db_has(db_lib(), "stick.N64.z.z64") && rms_stick_get(&n64, "z.z64");
	/* the PSP: R2's turn on, then back, leaves nothing (it wrote "0" before) */
	rms_stick_put(&psp, "a.iso", true);
	ok = ok && db_has(db_lib(), "stick.PSP.a.iso") && rms_stick_get(&psp, "a.iso");
	rms_stick_put(&psp, "a.iso", false);
	report(ok && !db_has(db_lib(), "stick.PSP.a.iso") && !rms_stick_get(&psp, "a.iso"),
	       "stick_put_default_deletes");
}

static void run_stick_keys(void)
{
	system_cfg dc = sys_of("DC", "", "dpad", true), ps1 = sys_of("PS1", "", "plain", true);
	system_cfg psp = sys_of("PSP", "", "toggle", false), n64 = sys_of("N64", "", "dpad", false);
	char k[32];
	bool ok;

	rms_run_stick(&dc, true, false, k, sizeof k);
	ok = !strcmp(k, "stick=dpad");
	rms_run_stick(&ps1, true, false, k, sizeof k);
	ok = ok && !strcmp(k, "stick=plain");
	rms_run_stick(&psp, true, true, k, sizeof k);
	ok = ok && !strcmp(k, "stick=toggle-stick");
	/* the PSP with the d-pad as the d-pad still has its R2's turn */
	rms_run_stick(&psp, false, true, k, sizeof k);
	ok = ok && !strcmp(k, "stick=toggle");
	rms_run_stick(&n64, false, false, k, sizeof k);
	ok = ok && k[0] == '\0';
	rms_run_stick(&dc, false, false, k, sizeof k);
	ok = ok && k[0] == '\0';
	/* a stick that is off, with a button that turns it: the d-pad's side */
	rms_run_stick(&n64, false, true, k, sizeof k);
	ok = ok && !strcmp(k, "stick=dpad-pad");
	rms_run_stick(&ps1, false, true, k, sizeof k);
	ok = ok && !strcmp(k, "stick=plain-pad");
	/* and one that is on is as before, a button or not */
	rms_run_stick(&n64, true, true, k, sizeof k);
	report(ok && !strcmp(k, "stick=dpad"), "run_stick_keys");
}

static void select_rule_keeps_default(void)
{
	system_cfg n64 = sys_of("N64", N64_MAP, "dpad", false);
	system_cfg dc = sys_of("DC", DC_MAP, "dpad", true);
	rm_table t, sent;
	bool ok;

	/* the N64's own select:r2 is its default, and its C buttons need it */
	rms_sent(&n64, "z.z64", true, &sent);
	ok = sent.b[RM_SELECT].to == RT_R2;
	/* a SELECT pair the player set loses to the stick's rule on the Dreamcast */
	rms_game(&dc, "s.chd", &t);
	rm_set(&t, &t, RM_SELECT, (rm_choice){ RT_START, 0 });
	rms_put(&dc, "s.chd", &t);
	rms_sent(&dc, "s.chd", true, &sent);
	ok = ok && sent.b[RM_SELECT].to == RT_SELECT && sent.b[RM_SELECT].turbo == 0;
	/* with the stick off the pair is sent as stored; the rest is untouched */
	rms_sent(&dc, "s.chd", false, &sent);
	ok = ok && sent.b[RM_SELECT].to == RT_START;
	rms_sent(&dc, "s.chd", true, &sent);
	report(ok && sent.b[RM_A].to == RT_B, "select_rule_keeps_default");
}

/* The stick's rule puts back the default's SELECT, not a plain one: an N64
 * key with SELECT changed (a hand-edited one; its row is dead) still holds
 * the C buttons' R2 */
static void select_rule_puts_default_back(void)
{
	system_cfg n64 = sys_of("N64", N64_MAP, "dpad", false);
	rm_table sent;

	db_set_str(db_lib(), "map.N64.c.z64", "1;select:start");
	rms_sent(&n64, "c.z64", true, &sent);
	report(sent.b[RM_SELECT].to == RT_R2 && sent.b[RM_SELECT].turbo == 0 && c_buttons(&sent),
	       "select_rule_puts_default_back");
	db_del(db_lib(), "map.N64.c.z64");
}

/* A game's key that came to equal the system's table, because the system's
 * changed later, is deleted when tidied; one that differs stays */
static void game_tidy_deletes_equal(void)
{
	system_cfg s = sys_of("PS1", "", "plain", true);
	rm_table g, sys;
	bool ok;

	rm_identity(&g);
	rm_set(&g, &g, RM_B, (rm_choice){ RT_Y, 0 });
	rms_put(&s, "Ape.chd", &g);
	ok = db_has(db_lib(), "map.PS1.Ape.chd") && !rms_game_tidy(&s, "Ape.chd") &&
	     db_has(db_lib(), "map.PS1.Ape.chd");
	sys = g;
	rms_put(&s, NULL, &sys);
	ok = ok && db_has(db_lib(), "map.PS1.Ape.chd") && rms_game_tidy(&s, "Ape.chd") &&
	     !db_has(db_lib(), "map.PS1.Ape.chd") && !rms_game(&s, "Ape.chd", &g) &&
	     g.b[RM_B].to == RT_Y;
	ok = ok && !rms_game_tidy(&s, "Ape.chd") && !rms_game_tidy(&s, NULL);
	/* a newer release's value reads as the default here, and is kept */
	rms_reset(&s, NULL);
	db_set_str(db_lib(), "map.PS1.New.chd", "2;b:y");
	ok = ok && !rms_game_tidy(&s, "New.chd") && db_has(db_lib(), "map.PS1.New.chd");
	db_del(db_lib(), "map.PS1.New.chd");
	report(ok, "game_tidy_deletes_equal");
}

/* A long name's key is whole, as Rename and Delete Game build it, so they
 * find it: cut at 416 bytes it was missed by both */
static void long_key_whole(void)
{
	system_cfg s = sys_of("PS1", "", "plain", true);
	char file[LIB_PATH], key[LIB_PATH + 64];
	rm_table t;
	bool ok;

	memset(file, 'n', 500);
	snprintf(file + 500, sizeof file - 500, ".chd");
	snprintf(key, sizeof key, "map.PS1.%s", file);
	rm_identity(&t);
	rm_set(&t, &t, RM_B, (rm_choice){ RT_Y, 0 });
	rms_put(&s, file, &t);
	ok = db_has(db_lib(), key) && rms_game(&s, file, &t) && t.b[RM_B].to == RT_Y;
	rms_stick_put(&s, file, true);
	snprintf(key, sizeof key, "stick.PS1.%s", file);
	ok = ok && db_has(db_lib(), key) && rms_stick_get(&s, file);
	rms_stick_put(&s, file, false);
	rms_reset(&s, file);
	report(ok && !db_has(db_lib(), key), "long_key_whole");
}

/* A stored value this release cannot read is said once for its key, not on
 * every read (the menu reads the card on its frames) */
static void bad_value_said_once(void)
{
	system_cfg s = sys_of("PS1", "", "plain", true);
	char path[] = "/tmp/remap-check-err-XXXXXX", line[256];
	int fd = mkstemp(path), keep = dup(2), said = 0, other = 0, i;
	rm_table t;
	FILE *f;

	if (fd < 0 || keep < 0) { report(0, "bad_value_said_once"); return; }
	fflush(stderr);
	dup2(fd, 2);
	db_set_str(db_lib(), "map.PS1.Bad.chd", "2;b:y");
	db_set_str(db_lib(), "map.PS1.Odd.chd", "1;b:zz");
	for (i = 0; i < 5; i++) {
		rms_game(&s, "Bad.chd", &t);
		rms_game(&s, "Odd.chd", &t);
	}
	fflush(stderr);
	dup2(keep, 2);
	close(keep);
	f = fopen(path, "r");
	while (f && fgets(line, sizeof line, f)) {
		if (strstr(line, "remap: map.PS1.Bad.chd: not read, ZyperOS's default")) said++;
		else if (strstr(line, "remap: map.PS1.Odd.chd: not read")) other++;
	}
	if (f) fclose(f);
	close(fd);
	unlink(path);
	db_del(db_lib(), "map.PS1.Bad.chd");
	db_del(db_lib(), "map.PS1.Odd.chd");
	report(said == 1 && other == 1, "bad_value_said_once");
}

static void turbo_joins_default(void)
{
	system_cfg nes = sys_of("NES", "", "", false);
	rm_table t;

	rms_default(&nes, &t);
	report(t.b[RM_X].to == RT_A && t.b[RM_X].turbo == RM_TURBO &&
	       t.b[RM_Y].to == RT_B && t.b[RM_Y].turbo == RM_TURBO, "turbo_joins_default");
}

static void systems_stick_lines(void)
{
	static systems_cfg all;
	const system_cfg *n64 = NULL, *dc = NULL, *ps1 = NULL, *psp = NULL;
	int i;

	if (!cfg_load_systems("config/systems.cfg", &all)) { report(0, "systems_stick_lines"); return; }
	for (i = 0; i < all.count; i++) {
		const system_cfg *s = &all.systems[i];

		if (!strcmp(s->tag, "N64")) n64 = s;
		if (!strcmp(s->tag, "DC")) dc = s;
		if (!strcmp(s->tag, "PS1")) ps1 = s;
		if (!strcmp(s->tag, "PSP")) psp = s;
	}
	{
		rm_table pspd;

		/* the PSP's R2 is Stick On/Off by default (map|PSP|r2:stick) */
		if (psp) rms_default(psp, &pspd);
		report(n64 && dc && ps1 && psp &&
		       rms_stick_default(n64) && !rms_stick_default(dc) && !rms_stick_default(ps1) &&
		       !rms_stick_default(psp) && rms_stick_offered(psp) &&
		       !strcmp(dc->stick, "dpad") && !strcmp(ps1->stick, "plain") &&
		       pspd.b[RM_R2].to == RM_STICK_TOGGLE && rm_has_stick(&pspd), "systems_stick_lines");
	}
}

static int store_checks(void)
{
	char dev[] = "/tmp/remap-check-dev-XXXXXX", lib[] = "/tmp/remap-check-lib-XXXXXX";
	int fd = mkstemp(dev), fl = mkstemp(lib);

	if (fd >= 0) close(fd);
	if (fl >= 0) close(fl);
	if (fd < 0 || fl < 0 || !db_init(dev, lib, "/dev/null")) {
		printf("  (no temporary database)\n");
		return 1;
	}
	game_key_deleted_when_equal_system();
	system_key_deleted_when_equal_default();
	game_copies_system();
	game_ignores_later_system_change();
	stick_default_n64_on_dc_off();
	stick_put_default_deletes();
	run_stick_keys();
	select_rule_keeps_default();
	select_rule_puts_default_back();
	game_tidy_deletes_equal();
	long_key_whole();
	bad_value_said_once();
	turbo_joins_default();
	systems_stick_lines();
	db_shutdown();
	unlink(dev);
	unlink(lib);
	return 0;
}

/* Your PICO-8's buttons as SDL's mapping line (src/p8pad.h): the table of
 * nothing changed is the line PICO-8.sh shipped fixed, to the byte; a swap,
 * a button on None, two on one target, a turbo, the N64's layer */
#define P8_SHIPS "190043d2010000000221000000010000,gkd_pixel2_joypad,a:b1,b:b0,x:b2,y:b3,back:b8," \
                 "start:b9,leftshoulder:b4,rightshoulder:b5,dpup:b10,dpdown:b11,dpleft:b12," \
                 "dpright:b13,lefttrigger:b6,righttrigger:b7,crc:d243,platform:Linux,"
static const dev_sdl_pad PX2_PAD = PIXEL2_SDL_PAD, BRICK_PAD = BRICK_SDL_PAD, SP_PAD = SMARTPRO_SDL_PAD,
                         R36S_PAD = R36S_SDL_PAD;
#define BRICK_HEAD "19001eec427269636b2047616d657000,Brick Gamepad,a:b1,b:b0,x:b2,y:b3,"
#define SP_HEAD    "06002fd7536d6172742050726f204700,Smart Pro Gamepad,a:b1,b:b0,x:b2,y:b3,"
/* The R36S's A cap sends BTN_EAST, b1, and its B cap BTN_SOUTH, b0: O on the
 * B cap at the bottom and X on the A cap at the right, as on the Pixel 2 */
#define R36S_HEAD "19003982010000008811000088010000,r36s_Gamepad,a:b0,b:b1,x:b2,y:b3,"

static void pico8_pad_line(void)
{
	char line[600], small[40];
	const dev_sdl_pad none = { NULL, NULL, NULL, 0, 0 };
	rm_table t;

	rm_identity(&t);
	report(p8_pad_line(&t, &PX2_PAD, line, sizeof line) && !strcmp(line, P8_SHIPS),
	       "pico8 pad: nothing changed is the line that shipped (O on the B cap, X on the A cap)");
	t = parsed("a:b,b:a");
	p8_pad_line(&t, &PX2_PAD, line, sizeof line);
	report(strstr(line, ",a:b0,b:b1,x:b2,") != NULL, "pico8 pad: A and B swapped: O on the A cap");
	t = parsed("start:none,select:start");
	p8_pad_line(&t, &PX2_PAD, line, sizeof line);
	report(!strstr(line, "start:b9") && strstr(line, "back:") == NULL && strstr(line, "start:b8,") != NULL,
	       "pico8 pad: START on None is on nothing, SELECT on the pause menu is");
	t = parsed("y:b");
	p8_pad_line(&t, &PX2_PAD, line, sizeof line);
	report(strstr(line, ",a:b1,a:b3,") != NULL && !strstr(line, "y:b3"), "pico8 pad: two buttons on O, both SDL's a");
	t = parsed("x:a~3");
	p8_pad_line(&t, &PX2_PAD, line, sizeof line);
	report(strstr(line, ",b:b0,b:b2,") != NULL, "pico8 pad: a turbo is the plain button");
	t = parsed("l1:up");
	p8_pad_line(&t, &PX2_PAD, line, sizeof line);
	report(strstr(line, "dpup:b10,dpup:b4,") != NULL && !strstr(line, "leftshoulder"),
	       "pico8 pad: a button on Up, the d-pad's own Up kept");
	t = parsed(N64_MAP);
	report(p8_pad_line(&t, &PX2_PAD, line, sizeof line) && !strchr(line, '+'), "pico8 pad: a layer is not sent");
	rm_identity(&t);
	report(!p8_pad_line(&t, &PX2_PAD, small, sizeof small) && !small[0], "pico8 pad: a line that does not fit is none");
	/* The Brick's pad: its own GUID, name and checksum, and its d-pad from
	 * b13, after MENU and the two front keys; a handheld whose pad is not
	 * known has no line */
	rm_identity(&t);
	report(p8_pad_line(&t, &BRICK_PAD, line, sizeof line) &&
	       !strncmp(line, BRICK_HEAD, sizeof BRICK_HEAD - 1) &&
	       strstr(line, ",dpup:b13,dpdown:b14,dpleft:b15,dpright:b16,") && strstr(line, ",crc:ec1e,platform:Linux,"),
	       "pico8 pad: the Brick's line, its GUID and checksum, its d-pad from b13");
	t = parsed("l1:up");
	p8_pad_line(&t, &BRICK_PAD, line, sizeof line);
	report(strstr(line, "dpup:b13,dpup:b4,") != NULL, "pico8 pad: on the Brick, a button on Up beside its d-pad's own");
	/* The Smart Pro's, sppad's: no front keys, so its d-pad from b11 */
	rm_identity(&t);
	report(p8_pad_line(&t, &SP_PAD, line, sizeof line) && !strncmp(line, SP_HEAD, sizeof SP_HEAD - 1) &&
	       strstr(line, ",dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,") && strstr(line, ",crc:d72f,platform:Linux,"),
	       "pico8 pad: the Smart Pro's line, sppad's GUID and checksum, its d-pad from b11");
	t = parsed("l1:up");
	report(!p8_pad_line(&t, &none, line, sizeof line) && !line[0] && !p8_pad_line(&t, NULL, line, sizeof line),
	       "pico8 pad: no line for a pad SDL's name is not known for");
	/* The R36S's pad: its GUID (vendor 1, product 0x1188, version 0x188 from
	 * its tree), its checksum, A and B the other way round and its d-pad from
	 * b13, after MENU and the sticks' clicks */
	rm_identity(&t);
	report(p8_pad_line(&t, &R36S_PAD, line, sizeof line) &&
	       !strncmp(line, R36S_HEAD, sizeof R36S_HEAD - 1) &&
	       strstr(line, ",dpup:b13,dpdown:b14,dpleft:b15,dpright:b16,") && strstr(line, ",crc:8239,platform:Linux,"),
	       "pico8 pad: the R36S's line, O on its B cap (b0) and X on its A cap (b1), its d-pad from b13");
	t = parsed("a:b,b:a");
	p8_pad_line(&t, &R36S_PAD, line, sizeof line);
	report(strstr(line, ",a:b1,b:b0,x:b2,") != NULL, "pico8 pad: on the R36S, A and B swapped: O on the A cap (b1)");
	rm_identity(&t);
	/* portkeys's pad (tools/pkvpad.h): its GUID and name, the Pixel 2's
	 * joypad's body, no checksum */
	p8_vpad_line(&t, 0, line, sizeof line);
	report(!strncmp(line, "06000000595a00000900000001000000,ZyperOS pad for PICO-8,a:b1,b:b0,x:b2,", 71) &&
	       !strstr(line, "crc:") && strstr(line, ",dpright:b13,lefttrigger:b6,righttrigger:b7,platform:Linux,"),
	       "pico8 pad: portkeys's pad's line, the joypad's body under its own GUID");
	/* On the R36S it passes on the R36S's own codes, so its A and B too */
	p8_vpad_line(&t, R36S_PAD.a, line, sizeof line);
	report(!strncmp(line, "06000000595a00000900000001000000,ZyperOS pad for PICO-8,a:b0,b:b1,x:b2,", 71),
	       "pico8 pad: portkeys's pad on the R36S, O on the B cap (b0)");
}

int main(void)
{
	printf("remap: the rules\n");
	parse_format_roundtrip();
	parse_rules();
	swap_y_cross();
	turbo_never_swaps();
	steps_do_not_pile();
	none_warns();
	stick_choices();
	turbo_hold_map();
	share_rules();
	store_equal_is_empty();
	store_load_roundtrip();
	stored_bad_version_falls_back();
	stored_bad_pair_falls_back();
	n64_layer_survives_change();
	saturn_buttons();
	letters_dc_place_identity();
	letters_per_system();
	choices_dc();
	choices_others();
	pico8_pad_line();
	printf("remap: kept on the card\n");
	fails += store_checks();
	if (fails) {
		printf("\n%d failure%s\n", fails, fails == 1 ? "" : "s");
		return 1;
	}
	printf("ok\n");
	return 0;
}
