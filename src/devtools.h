/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_DEVTOOLS_H
#define ZYPEROS_DEVTOOLS_H

/* Developer Tools (DESIGN.md 11.80, 2026-12-11):
 * pages for debugging and growing ZyperOS on the handheld itself, behind
 * MENU > About's last row, which is there only while Developer Mode is on
 * (src/devmode.h). A player who never unlocks Developer Mode sees nothing
 * of it.
 *
 * Its rules, one for every page:
 *  - Five groups of pages, L1/R1 going round the groups on its first
 *    screen, each page a row with a live line; A opens a page, and in a
 *    page L1/R1 go to the group's next one, the heading counting them.
 *  - A page is a readout, then rows: its main values large, the rest in
 *    rows, on the R36S's 640 x 480 as on the Smart Pro's wide screen.
 *  - Cheap values are read live while the page is open (DS_MS_DEV_READ,
 *    twice a second); a heavy read waits for A. Nothing is read in the
 *    background, and nothing once the page closes.
 *  - Nothing that changes the handheld's state happens without A asking
 *    first; a page that reads only says so ("Read Only"). The table of
 *    what each page's A does (devtools_acts) holds it, and
 *    tools/devtools-check.c holds the table.
 *  - Y saves a snapshot of the page: its values as text and its picture,
 *    side by side in the card's Developer folder (src/devmode.h's
 *    DEVMODE_KEYS_DIR, where Developer Mode's keys go).
 *  - English only (but About's row, sysmenu.devtools): a tool for people
 *    who use SSH, kept out of res/strings
 *    so translators never get it, and its raw names (BTN_SOUTH, gpio3 PB6)
 *    raw.
 *
 * The groups and pages are added here as they are built: a group with no
 * page yet has no tab.
 *
 * Buttons and Input's test (the capture): every key, both sticks, MENU,
 * START, the shoulders, the volume keys and the hotkey chords only light
 * their picture and show what the kernel sent (the evdev code, down, up or
 * a repeat, and how long since the last of that key); nothing navigates and
 * nothing fires. B held DS_MS_HOLD_TEST_END (five seconds) ends it, a ring
 * filling round B's glyph, and a short B is tested as any key; nothing
 * pressed, held or pushed for DS_MS_HOLD_TEST_IDLE (ten seconds) ends it
 * too. Nothing is read from the keys before A starts it.
 * POWER pressed shows and does not lock; held, it turns the handheld off as
 * POWER held always does (src/powerhold.h). MENU+START held still goes Home
 * (tools/zyhome.c): it runs outside the launcher, the way out of a screen
 * that stops answering, and a test is no reason to take that away.
 *
 * Everything here is plain C with no SDL and no device, so
 * tools/devtools-check.c drives it; the screens are src/devtools_screen.c. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "device/profile.h"

/* ---- the groups and their pages ------------------------------------------ */

typedef enum { DT_INPUT, DT_OUTPUT, DT_HARDWARE, DT_SYSTEM, DT_DESIGN, DT_GROUPS } dt_group;

typedef enum {
	DT_BUTTONS,   /* Buttons and Input: the controls, their test */
	DT_GPIO,      /* GPIO: every line the device tree names, read only */
	DT_HWCHECK,   /* Hardware Check: the motor's buzz, the lights' walk */
	DT_SCREEN,    /* Screen: test patterns, the backlight's steps, frame time */
	DT_SOUND,     /* Sound: tones on each side, the volume's window */
	DT_POWER,     /* Power and USB: the battery, the chargers, the port */
	DT_CLOCKS,    /* Clocks: the CPU's, the GPU's and the memory's steps */
	DT_MEMORY,    /* Memory and Card: RAM by process, the card's speed */
	DT_NETWORK,   /* Network: Wi-Fi, the cable, zyperos.local, SSH */
	DT_LOGS,      /* Logs: zyperos.log, the kernel's, crashes, the last restart */
	DT_DSYS,      /* Design System: the tokens, the type, the motion, Zyper */
	DT_GLYPHS,    /* Glyphs: every handheld's buttons as it prints them */
	DT_MODEL,     /* 3D Model: the Controls tab's handheld, turned by hand */
	DT_TEXT,      /* Text: every string in each language, overflow marked */
	DT_PAGES
} dt_page;

const char *devtools_group_name(dt_group g);
const char *devtools_page_name(dt_page p);
/* A page's short id, for its snapshot's file name: "buttons", "gpio" */
const char *devtools_page_id(dt_page p);
dt_group devtools_page_group(dt_page p);
/* The groups that have pages, in their order, into out; how many */
int devtools_groups(dt_group out[DT_GROUPS]);
/* A group's pages, in their order, into out; how many */
int devtools_group_pages(dt_group g, dt_page out[DT_PAGES]);

/* ---- what A does on each page ---------------------------------------------
 *
 * One row each: the page, what its A does in words, and its kind. A READ
 * reads (a detail, a heavy value); a TEST changes nothing that stays (the
 * button test, a buzz, a tone, a pattern); a WRITE changes the handheld
 * until a restart (a clock step, a GPIO level), and asks first, its
 * question's words here. */
typedef enum { DT_ACT_READ, DT_ACT_TEST, DT_ACT_WRITE } dt_act_kind;

typedef struct {
	dt_page     page;
	const char *what;      /* "Start Test", "Details" */
	dt_act_kind kind;
	const char *ask;       /* a WRITE's question, NULL for the others */
} dt_act;

/* Every page's A, `n` of them */
const dt_act *devtools_acts(int *n);

/* ---- what the pages read, plain ---------------------------------------------- */

/* The frequencies a sysfs list holds ("408000 600000 816000", cpufreq's in
 * kHz, devfreq's in Hz), each divided by `per` (1000 for kHz, 1000000 for
 * Hz) into MHz, in `out`, at most `max`, in the list's order; how many */
int devtools_freqs(const char *text, long per, int *out, int max);
/* /proc/meminfo's total, available and cached, in kB; false where the
 * text has no total */
bool devtools_meminfo(const char *text, long *total, long *avail, long *cached);
/* A /proc/<pid>/status: its Name and its VmRSS in kB (0 for a kernel
 * thread, which has none); false where the text has no Name */
bool devtools_proc_status(const char *text, char *name, size_t n, long *rss);
/* Rating of a microSD card for handheld emulation performance from measured
 * sequential read (tenths of MB/s), sequential write (tenths of MB/s), and
 * average 4 KB sync write latency (tenths of ms, <=0 if unmeasured). */
typedef enum {
	DT_CARD_POOR = 0,
	DT_CARD_GOOD = 1,
	DT_CARD_EXCELLENT = 2
} dt_card_grade;
dt_card_grade devtools_card_grade(int read10, int write10, int sync10);
/* Microvolts, microamps or millidegrees as power_supply and thermal write
 * them, as a number: false for none */
bool devtools_long(const char *text, long *out);
/* The end of the file at `path` into `buf`, `cap` bytes in all: as much of
 * its tail as fits in cap - 1, from the first line that starts inside it
 * (a file that fits whole, whole), always ended with a NUL, nothing written
 * past buf[cap - 1]. Its length, -1 where the file cannot be read (buf
 * then ""); 0 with a cap of 0, nothing written */
long devtools_tail(const char *path, char *buf, size_t cap);
/* Logs' Restart: "code <code>" on its own line, then the tail of the kept
 * summary at `path` in what room is left, into `buf` of `cap` bytes; the
 * header cut to the room where the room is less, the text always ended
 * with a NUL inside buf. Its length */
size_t devtools_restart_text(const char *code, const char *path, char *buf, size_t cap);

/* WCAG's contrast of two colors (0xRRGGBB), in hundredths: 2100 is 21:1,
 * black on white; 100 is a color on itself */
int devtools_contrast(unsigned a, unsigned b);

/* ---- the button test ------------------------------------------------------ */

#define DT_LOG 64   /* the events kept, newest first */

typedef enum { DT_EV_UP, DT_EV_DOWN, DT_EV_REPEAT } dt_ev_kind;

typedef struct {
	int        code;      /* the evdev EV_KEY code */
	in_button  b;         /* the button it is on this handheld, IN_NONE for none */
	dt_ev_kind kind;
	unsigned   at;        /* when, ms */
	/* Up: how long it was held; Repeat: since its last down or repeat;
	 * Down: 0 */
	unsigned   ms;
} dt_event;

/* How a test ended */
typedef enum { DT_CAP_ON, DT_CAP_END_HOLD, DT_CAP_END_IDLE } dt_cap_end;

typedef struct {
	bool     on;
	unsigned start, last;     /* when it started, and the last input */
	unsigned b_since;         /* B down since (b_down) */
	bool     b_down;
	dt_event log[DT_LOG];     /* newest first */
	int      nlog;
	int      events;          /* keys' downs, ups and repeats seen */
	/* each key down now, and since when: by code, a few at once */
	struct { int code; unsigned since, last; } held[16];
	int      nheld;
	dt_cap_end ended;         /* how the last one ended */
	int      ended_events;    /* ...and the events it saw */
} dt_capture;

/* A test from `now`, its log empty */
void devtools_cap_start(dt_capture *c, unsigned now);
/* An EV_KEY at `now`: `value` 1 down, 0 up, 2 a repeat; `b` the button the
 * handheld's table says it is (ie_code), IN_BACK being the one whose hold
 * ends the test. The repeats and the let-go of a key that went down before
 * the test (the A that started it) are input, and no event */
void devtools_cap_key(dt_capture *c, int code, in_button b, int value, unsigned now);
/* A stick pushed out of its dead middle at `now`: input, for the idle's
 * clock; no event in the log */
void devtools_cap_push(dt_capture *c, unsigned now);
/* Each pass: whether it goes on, or ended now (B held its time, or nothing
 * pressed or held for the idle's), and off when it ended */
dt_cap_end devtools_cap_step(dt_capture *c, unsigned now);
/* B's ring, 0 to 1: how far B's hold has come */
float devtools_cap_ring(const dt_capture *c, unsigned now);

/* ---- names -----------------------------------------------------------------*/

/* An evdev key code's name, "BTN_SOUTH"; NULL for a code this does not know */
const char *devtools_code_name(int code);
/* "BTN_SOUTH 304", or "705" alone, into out: decimal, as evtest writes it */
void devtools_code_text(int code, char *out, size_t n);
/* An event's value column: "Down", "Up · 212 ms", "Repeat · 33 ms" */
void devtools_event_text(const dt_event *e, char *out, size_t n);

/* ---- GPIO ---------------------------------------------------------------------
 *
 * What the kernel says of a line now, from debugfs's gpio file: a heading a
 * chip, then a line a GPIO a driver holds. Since 6.x it numbers the lines
 * from 0 in each chip, under "gpiochip3: 32 GPIOs, parent: platform/
 * ff260000.gpio, gpio3:" (drivers/gpio/gpiolib.c, gpiolib_seq_show, read in
 * the R36S's 7.1.2 tree, whose Rockchip chips take their numbers as they
 * come: gpio-rockchip.c's base -1); before, the whole system's numbers,
 * under "gpiochip0: GPIOs 0-287, ..., 300b000.pinctrl:" (the Brick's 4.9).
 * A line: " gpio-13  (                    |DPAD-UP             ) in  hi IRQ
 * ACTIVE LOW". A table row is matched by its SoC number (devgpio.h): a
 * Rockchip chip's lines by its bank ("gpio3": 3 x 32 + the line), a chip
 * numbered the old way by the number itself. Only the lines a driver holds
 * are there: a line none holds says nothing, and the page says so. */
typedef struct {
	int  number;         /* the SoC's number (devgpio.h), -1 for a line no row can be */
	bool known;          /* the file had it */
	bool out;
	int  level;          /* 0 or 1 as the pin is, -1 where the chip could not say */
	bool active_low;
	char consumer[32];   /* the label the driver gave it */
} dt_gpio_now;

/* How a chip's lines are numbered, from its heading */
typedef struct {
	bool from_zero;      /* each chip's lines from 0 (6.x and later) */
	int  bank;           /* its Rockchip bank ("gpio3": 3), -1 for none */
} dt_gpio_chip;

/* A chip's heading into `c`; false for a line that is none */
bool devtools_gpio_chip(const char *line, dt_gpio_chip *c);
/* One line of a chip's into `g`, its number as the file writes it; false
 * for a line that is no held GPIO's */
bool devtools_gpio_parse(const char *line, dt_gpio_now *g);
/* A line's SoC number under chip `c`, -1 where it has none */
int devtools_gpio_soc(const dt_gpio_chip *c, int number);
/* The whole file `f` into `now`, one a table row (`rows`, `n` of them),
 * matched by SoC number; how many were found */
int devtools_gpio_read(FILE *f, const dev_gpio *rows, int n, dt_gpio_now *now);
/* Whether line `k` is active now: its pin's level (debugfs writes the raw
 * level, "lo" for a key held down on an active-low line) turned by its
 * active-low, the kernel's flag where it writes one ("ACTIVE LOW", 5.x
 * and later) or the tree's (`g`, its table row: 4.9 writes none). 1
 * active, 0 not, -1 unknown (not held by a driver, or no level read) */
int devtools_gpio_active(const dt_gpio_now *k, const dev_gpio *g);
/* A group's name for the filters: "Keys", "Power", "Lights", "Other" */
const char *devtools_gpio_group_name(dev_gpio_group g);
const char *devtools_pull_name(dev_pull p);

#endif
