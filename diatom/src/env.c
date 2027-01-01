/* The environment callback.
 *
 * Scope comes from measurement, not guesswork. The environment-call inventory
 * of 2026-08-23 ran six cores through a full lifecycle: of libretro's 77
 * environment commands, 34 appear, ~17 need real answers, 17 are declined by
 * every core with nothing breaking, and 43 never appear at all. It is a
 * working note, out of the tree since 08d33b4 and read with
 * `git show 08d33b4^:docs/spikes/2026-08-23-env-inventory.md`. Cores added
 * since are answered case by case below, each with its reason.
 *
 * Declining is a legitimate answer and cores handle it. Everything not listed
 * here returns false deliberately.
 */
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cheevos.h"
#include "diatom.h"
#include "fdsdisk.h"
#include "mic.h"
#include "netplay.h"
#include "player2.h"
#include "stick.h"

/* Experimental commands carry 0x10000, and the same command reads the same
 * with or without it. ONLY that bit: RetroArch's private commands sit at
 * 0x800000 and up, and cut to 16 bits flycast2021's ask for the clear-waits
 * callback (3 there) read as GET_CAN_DUPE (3), whose answer, true, went into
 * the core's function pointer. The core called it at unload: SIGBUS at
 * address 1 on every Quit (2026-11-04). */
#define MASK(x) ((x) & ~(unsigned)RETRO_ENVIRONMENT_EXPERIMENTAL)

/* RetroArch's own, not in libretro.h: the callback a threaded core calls
 * around the end of a game to have the frontend let go of any thread it is
 * holding. flycast2021 calls it at unload without checking it got one. */
#define RA_GET_CLEAR_ALL_THREAD_WAITS_CB (3 | 0x800000)

static bool clear_thread_waits(unsigned clear, void *data)
{
	(void)data;
	diatom_audio_hold_waits(clear == 0);
	return true;
}

static void capture_descriptors(const struct retro_input_descriptor *d);

static diatom_policy    *g_policy;
static diatom_core      *g_bound;   /* the core this callback answers for */
static diatom_port_caps *g_caps;
static bool              g_geometry_dirty;
static int               g_new_w, g_new_h;
static double            g_new_aspect;
static uint32_t          g_suppress;
/* What the poll hook said at the last poll: hidden, and given */
static diatom_poll_hook  g_poll_hook;
static diatom_link_hold_fn g_link_hold;
static uint32_t          g_hook_hide, g_hook_give;
/* What went down at the polls since the frame loop last asked */
static uint32_t          g_pressed;
/* GET_GAME_INFO_EXT's answer, while a game out of a zip loads */
static struct retro_game_info_ext g_ext;
static bool              g_ext_on;

/* RETRO_ENVIRONMENT_SHUTDOWN since the game started: see env_cb */
static bool g_core_quit;

bool diatom_env_core_quit(void)
{
	return g_core_quit;
}

void diatom_env_core_quit_reset(void)
{
	g_core_quit = false;
}

void diatom_env_suppress(uint32_t mask)
{
	g_suppress = mask;
}

void diatom_env_link_hold(diatom_link_hold_fn fn) { g_link_hold = fn; }

void diatom_env_poll_hook(diatom_poll_hook fn)
{
	g_poll_hook = fn;
	g_hook_hide = g_hook_give = 0;
}

/* The libretro pointer, for a core with a touch screen (RETRO_DEVICE_POINTER):
 * set by the host once a frame from the stylus (screens.h), read by the core
 * inside retro_run. Nothing here moves it, so a core that never asks costs
 * nothing, and one that asks with no stylus gets "not pressed". */
static bool    g_ptr_down;
static int16_t g_ptr_x, g_ptr_y;

void diatom_env_pointer(bool down, int16_t x, int16_t y)
{
	g_ptr_down = down;
	g_ptr_x = x;
	g_ptr_y = y;
}

/* Rumble: what the core last asked of each of libretro's two motors, port 0
 * only. The port runs it, unless the game is paused. A core may call from a
 * thread of its own (flycast2021 rumbles from its emulation thread) while the
 * host holds or resets from its own, hence the lock: without it a reset could
 * land between a core's two writes and leave the motor running. */
static pthread_mutex_t g_rumble_mx = PTHREAD_MUTEX_INITIALIZER;
static uint16_t        g_rumble[2];          /* [RETRO_RUMBLE_STRONG], [WEAK] */
static bool            g_rumble_held;
/* How much of what the core asks reaches the hand, in percent (RUN rumble=,
 * SETRUMBLE): the player's Rumble level times the system's share, the
 * launcher's product (src/rumble.h). 0 is Off: the motor never runs. */
static int             g_rumble_pct = 100;
/* The core asked for the motor (GET_RUMBLE_INTERFACE, answered yes), since
 * it was bound: the in-game menu's Rumble row is for its games alone. Per
 * core, not per game: a resident core asks once, as it loads (flycast2021)
 * or as it starts (pcsx_rearmed), and keeps the interface for every game. */
static bool            g_rumble_asked;
/* The boost's buzz as it opens (diatom_rumble_buzz): on for its 40 ms, over
 * the core's, which it leaves as the core asked for the end of it */
static bool            g_rumble_buzz;

/* The strengths go to the port as the core asked, the scale beside them, so
 * each port makes its own motor's sense of a level: the Pixel 2's force
 * feedback takes the product, the Brick's motor a voltage
 * (diatom_port_rumble). Off sends nothing to run. */
static void rumble_apply(void)
{
	const float scale = (float)g_rumble_pct / 100.0f;

	if (g_rumble_held || g_rumble_pct <= 0) diatom_port_rumble(0, 0, scale);
	else if (g_rumble_buzz) diatom_port_rumble(0xFFFF, 0xFFFF, scale);
	else diatom_port_rumble(g_rumble[RETRO_RUMBLE_STRONG], g_rumble[RETRO_RUMBLE_WEAK], scale);
}

void diatom_env_rumble_scale(int pct)
{
	pthread_mutex_lock(&g_rumble_mx);
	g_rumble_pct = pct >= 0 && pct <= 99 ? pct : 100;
	pthread_mutex_unlock(&g_rumble_mx);
}

/* SETRUMBLE: the same at once, over a game that runs or is paused. The
 * motor is told now when it runs (a hold keeps it still, and the resume
 * gives it back at the new level). */
void diatom_env_rumble_level(int pct)
{
	if (!g_caps || !g_caps->rumble) return;
	pthread_mutex_lock(&g_rumble_mx);
	g_rumble_pct = pct >= 0 && pct <= 99 ? pct : 100;
	rumble_apply();
	pthread_mutex_unlock(&g_rumble_mx);
}

bool diatom_rumble_asked(void)
{
	return g_rumble_asked;
}

static bool RETRO_CALLCONV cb_rumble(unsigned port, enum retro_rumble_effect effect,
                                     uint16_t strength)
{
	if (port != 0 || (effect != RETRO_RUMBLE_STRONG && effect != RETRO_RUMBLE_WEAK))
		return false;
	pthread_mutex_lock(&g_rumble_mx);
	g_rumble[effect] = strength;
	rumble_apply();
	pthread_mutex_unlock(&g_rumble_mx);
	return true;
}

void diatom_rumble_hold(bool held)
{
	if (!g_caps || !g_caps->rumble) return;
	pthread_mutex_lock(&g_rumble_mx);
	g_rumble_held = held;
	/* A buzz is a moment, not a state to give back after the menu */
	if (held) g_rumble_buzz = false;
	rumble_apply();
	pthread_mutex_unlock(&g_rumble_mx);
}

void diatom_rumble_buzz(bool on)
{
	if (!g_caps || !g_caps->rumble) return;
	pthread_mutex_lock(&g_rumble_mx);
	if (g_rumble_buzz != on) {
		g_rumble_buzz = on;
		rumble_apply();
	}
	pthread_mutex_unlock(&g_rumble_mx);
}

/* A game sent somewhere else - reset to its title, a state loaded - says
 * nothing of the motor it had going: a core says a strength when the game
 * changes it, and the game it is now may never stop what the game it was
 * started. So the motor stops, as at a stop, but a hold stays: the menu's
 * Reset and Load rows act while it is open. */
void diatom_rumble_forget(void)
{
	if (!g_caps || !g_caps->rumble) return;
	pthread_mutex_lock(&g_rumble_mx);
	g_rumble[RETRO_RUMBLE_STRONG] = g_rumble[RETRO_RUMBLE_WEAK] = 0;
	rumble_apply();
	pthread_mutex_unlock(&g_rumble_mx);
}

void diatom_rumble_reset(void)
{
	if (!g_caps || !g_caps->rumble) return;
	pthread_mutex_lock(&g_rumble_mx);
	g_rumble[RETRO_RUMBLE_STRONG] = g_rumble[RETRO_RUMBLE_WEAK] = 0;
	g_rumble_held = false;
	g_rumble_buzz = false;
	rumble_apply();
	pthread_mutex_unlock(&g_rumble_mx);
}

/* The game's rotation, in quarter turns counter-clockwise, as SET_ROTATION
 * gave it. A core says it while loading a game, and a resident core loads
 * many: the last game's answer must not turn the next one, so it is cleared
 * before every load (diatom_core_start), and a game that never asks runs
 * upright. */
static unsigned g_rotation;

void diatom_env_rotation_begin(void)
{
	g_rotation = 0;
}

unsigned diatom_env_rotation(void)
{
	return g_rotation;
}

/* A core describes its geometry in the buffer's own terms, before the turn:
 * a vertical CPS game is 384x224. What reaches the screen is 224x384, and
 * every rect is computed from that. The aspect is NOT swapped: FinalBurn
 * Neo already reports the turned picture's (3:4 for a vertical game), and
 * RetroArch, which it is written against, applies it to the turned picture. */
void diatom_env_rotate_dims(int *w, int *h)
{
	if (g_rotation & 1) {
		int t = *w;
		*w = *h;
		*h = t;
	}
}

bool diatom_env_geometry_changed(void)
{
	bool v = g_geometry_dirty;
	g_geometry_dirty = false;
	return v;
}

/* What the core changed it TO. Only meaningful straight after
 * diatom_env_geometry_changed() returned true. */
bool diatom_env_new_geometry(int *w, int *h, double *aspect)
{
	if (g_new_w <= 0 || g_new_h <= 0) return false;
	*w = g_new_w;
	*h = g_new_h;
	diatom_env_rotate_dims(w, h);
	*aspect = g_new_aspect > 0.0 ? g_new_aspect
	                             : (double)*w / (double)*h;
	return true;
}

/* Raised once the game is running. Cores are free to be as chatty as they like
 * at DEBUG/INFO and some are extravagant: mGBA logs EVERY DMA transfer at info,
 * measured at 5.2 lines per frame on Ninja Five-0.
 *
 * That is not a tidiness problem. Under the launcher the host's stdout is a
 * file on the SD card, and the cost of writing it wrecks the frame budget.
 * Measured 2026-08-28, same ROM, same display mode, only the destination
 * changed:
 *
 *   output discarded    59.73 fps    0 resyncs   0 dropped   queue min 445
 *   output to the card  43.18 fps   68 resyncs  24 dropped   queue min   0
 *
 * A queue minimum of zero is a real underrun, which is an audible gap, and it
 * was reported as the game and its audio stuttering badly. Standalone testing
 * never saw it because a pipe is cheap and an SD card is not.
 *
 * Load-time INFO is kept - that is where a core announces its version, which is
 * worth having in a log. Only the per-frame flood is dropped, and
 * DIATOM_CORE_LOG=1 keeps everything for anyone debugging a core.
 *
 * WARN and ERROR still go through, but each only the first time while a game
 * runs. Warnings were assumed rare, and a game can make one every frame:
 * Apotris writes to cartridge hardware mGBA doesn't give it, and mGBA warned
 * twice a frame, 2,120 pairs in 2,119 frames, measured 2026-10-27 on the
 * Pixel 2 - 4.4 MB of log in four minutes, the card write above in every
 * frame. A repeat is counted instead, and the counts are said at exit
 * (diatom_env_core_log_summary). */
static bool g_core_log_quiet;

/* The warnings said so far this game. Sixteen distinct ones is far more than
 * any game has needed; past that they are only counted, so a core whose
 * messages differ every time still can't write a line a frame. */
#define WARN_SLOTS 16
static struct { char text[160]; unsigned long repeats; } g_warned[WARN_SLOTS];
static int           g_warned_n;
static unsigned long g_warn_unlisted;

void diatom_env_core_log_quiet(bool quiet)
{
	static int forced = -1;
	if (forced < 0) {
		const char *e = getenv("DIATOM_CORE_LOG");
		forced = (e && *e && *e != '0') ? 1 : 0;
	}
	g_core_log_quiet = forced ? false : quiet;
	/* Raised at the start of every game, so each game's count starts empty */
	g_warned_n = 0;
	g_warn_unlisted = 0;
}

/* True when a warning should be written: the first of its kind this game. */
static bool warn_first(const char *text)
{
	int i;

	for (i = 0; i < g_warned_n; i++)
		if (!strncmp(g_warned[i].text, text, sizeof g_warned[i].text - 1)) {
			g_warned[i].repeats++;
			return false;
		}
	if (g_warned_n == WARN_SLOTS) {
		g_warn_unlisted++;
		return false;
	}
	snprintf(g_warned[g_warned_n].text, sizeof g_warned[g_warned_n].text, "%s", text);
	g_warned[g_warned_n].repeats = 0;
	g_warned_n++;
	return true;
}

void diatom_env_core_log_summary(void)
{
	int i;

	for (i = 0; i < g_warned_n; i++)
		if (g_warned[i].repeats)
			printf("diatom: core warning repeated %lu more time(s), not logged: %s\n",
			       g_warned[i].repeats, g_warned[i].text);
	if (g_warn_unlisted)
		printf("diatom: %lu more core warning(s) of other kinds, not logged\n",
		       g_warn_unlisted);
}

/* Fast forward draws one frame in several, and a core that renders in software
 * spends much of each frame drawing it: in a heavy GBA game at 2x to 4x, mGBA
 * reached 1.44x to 1.53x on the Pixel 2, measured 2026-10-27. A core can skip
 * the drawing and still run the game, but it has to be told which frames, and
 * the only way libretro gives a frontend to tell it is the audio buffer status
 * callback: a core's frameskip in "auto" skips a frame reported as about to
 * underrun. So Diatom reports "underrun" for a frame it won't show, and nothing
 * else: at 1x every frame is shown, so a core never skips one there, whatever
 * the audio is doing.
 *
 * GET_AUDIO_VIDEO_ENABLE, the call meant for this, does nothing for mGBA: its
 * libretro core never asks. */
static retro_audio_buffer_status_callback_t g_frame_status;

bool diatom_env_frame_skippable(void)
{
	return g_frame_status != NULL;
}

void diatom_env_frame_shown(bool shown)
{
	/* Full when shown, empty when not, so a frameskip by threshold
	 * ("auto_threshold") answers the same as "auto" */
	if (g_frame_status) g_frame_status(true, shown ? 100 : 0, !shown);
}

static void core_log(enum retro_log_level level, const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	diatom_log_level l = level >= RETRO_LOG_ERROR ? DIATOM_LOG_ERROR
	                   : level >= RETRO_LOG_WARN  ? DIATOM_LOG_WARN
	                   : DIATOM_LOG_INFO;

	if (g_core_log_quiet && level < RETRO_LOG_WARN) return;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);

	buf[strcspn(buf, "\n")] = '\0';
	if (!buf[0]) return;
	if (g_core_log_quiet && !warn_first(buf)) return;
	diatom_port_log(l, buf);
}

/* The performance interface: a clock and the CPU's SIMD, and counters that
 * count nothing. flycast2021 reads the clock in retro_serialize without
 * asking whether it got one, so declining it crashed every save state there
 * (the game restarted at the BIOS logo, 2026-11-04). */
static retro_time_t perf_time_usec(void) { return (retro_time_t)diatom_port_now_us(); }
static uint64_t perf_cpu_features(void)
{
#if defined(__aarch64__)
	return RETRO_SIMD_NEON | RETRO_SIMD_ASIMD;
#else
	return 0;
#endif
}
static retro_perf_tick_t perf_counter(void) { return diatom_port_now_us(); }
static void perf_register(struct retro_perf_counter *c) { c->registered = true; }
static void perf_nothing(struct retro_perf_counter *c) { (void)c; }
static void perf_log(void) {}

static bool env_cb(unsigned cmd, void *data)
{
	if (cmd == RA_GET_CLEAR_ALL_THREAD_WAITS_CB) {
		if (!data) return false;
		*(retro_environment_t *)data = clear_thread_waits;
		return true;
	}
	/* ZyperOS's own, from its Gambatte (diatom.h): false where nothing
	 * holds a game, and the core then waits in its read */
	if (cmd == DIATOM_ENV_LINK_HOLD || cmd == DIATOM_ENV_LINK_LOST) {
		struct diatom_link_hold *h = data;
		int r;

		if (!h || !g_link_hold || (r = g_link_hold(h->fd, cmd == DIATOM_ENV_LINK_LOST)) < 0) return false;
		h->result = r;
		return true;
	}
	switch (MASK(cmd)) {

	/* ---- video ---------------------------------------------------------- */
	case MASK(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT): {
		enum retro_pixel_format f = *(const enum retro_pixel_format *)data;
		if (f == RETRO_PIXEL_FORMAT_RGB565)
			g_policy->pixfmt = DIATOM_PIX_RGB565;
		else if (f == RETRO_PIXEL_FORMAT_XRGB8888)
			g_policy->pixfmt = DIATOM_PIX_XRGB8888;
		else
			return false;              /* 0RGB1555 refused */
		g_policy->pixfmt_set = true;
		return true;
	}
	case MASK(RETRO_ENVIRONMENT_SET_HW_RENDER):
		/* A core that draws with the GPU. See hw.c. */
		return data && diatom_hw_request(data, g_caps);
	case MASK(RETRO_ENVIRONMENT_GET_PERF_INTERFACE): {
		struct retro_perf_callback *p = data;

		if (!p) return false;

		p->get_time_usec    = perf_time_usec;
		p->get_cpu_features = perf_cpu_features;
		p->get_perf_counter = perf_counter;
		p->perf_register    = perf_register;
		p->perf_start       = perf_nothing;
		p->perf_stop        = perf_nothing;
		p->perf_log         = perf_log;
		return true;
	}
	case MASK(RETRO_ENVIRONMENT_GET_FASTFORWARDING):
		/* flycast2021 asks every frame and, with threaded rendering, makes
		 * its sound only while the answer is no; unanswered, it made none at
		 * all. */
		if (data) *(bool *)data = diatom_fast_forwarding();
		return true;
	case MASK(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER):
		/* OpenGL ES 3, which runs an ES 2 core too. Asked before the core
		 * says which it wants; a port with no GPU frames prefers none. */
		if (!g_caps || !g_caps->gpu || !data) return false;
		*(unsigned *)data = RETRO_HW_CONTEXT_OPENGLES3;
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_GEOMETRY):
	case MASK(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO): {
		/* The new geometry is CARRIED now, not just flagged.
		 *
		 * The rect was locked from load-time geometry on the theory that a
		 * mid-run change is a hires excursion. Measured 2026-08-26, that is
		 * false for Genesis: genesis_plus_gx reports 256x192 at load and
		 * switches to 320x224 at frame 1 (Phantasy Star IV) or 29 (Herzog
		 * Zwei), then stays there. The load-time value is a boot artifact and
		 * the caller cannot tell without seeing what replaced it. */
		const struct retro_game_geometry *g = data;

		if (MASK(cmd) == MASK(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO) && data)
			g = &((const struct retro_system_av_info *)data)->geometry;
		if (g && g->base_width && g->base_height) {
			g_new_w      = (int)g->base_width;
			g_new_h      = (int)g->base_height;
			g_new_aspect = (double)g->aspect_ratio;
		}
		g_geometry_dirty = true;
		return true;
	}
	case MASK(RETRO_ENVIRONMENT_GET_CAN_DUPE):
		*(bool *)data = true;
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_ROTATION): {
		/* Honored, and done here in software: diatom_on_video turns each
		 * frame before the port sees it. It was declined until 2026-11-03
		 * on the theory that the port already owns rotation and this would
		 * turn the picture twice. The two are different turns: the port's
		 * is the PANEL's, mounted sideways in the case, and is the same for
		 * every game; this one is the GAME's, a monitor stood on its side
		 * in the cabinet, and differs per game. They compose.
		 *
		 * The assumption failed on the first arcade core. FinalBurn Neo
		 * draws a vertical game (1941, 19XX, Progear) into its native
		 * sideways buffer, 384x224, asks for rotation 1 and has no fallback
		 * when refused: the game came up lying on its side. RetroArch turns
		 * it the same way, which is what the core is written against. */
		unsigned r = data ? *(const unsigned *)data : 0;
		char msg[64];

		if (r > 3) return false;
		g_rotation = r;
		snprintf(msg, sizeof msg, "rotation %u (x90 counter-clockwise)", r);
		diatom_port_log(DIATOM_LOG_INFO, msg);
		return true;
	}

	/* ---- audio ---------------------------------------------------------- */
	case MASK(RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE):
		/* A lever the inventory turned up: a core that asks can generate at
		 * the device rate natively and skip resampling entirely. */
		*(unsigned *)data = (unsigned)g_caps->audio_rate;
		return true;
	case MASK(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE):
		*(int *)data = 3;              /* both enabled; asked every frame */
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK): {
		/* Not for the audio: it is how a core's frameskip learns which frames
		 * to skip. See diatom_env_frame_shown. NULL takes it back. */
		const struct retro_audio_buffer_status_callback *cb = data;
		g_frame_status = cb ? cb->callback : NULL;
		return true;
	}

	/* ---- paths - supplied by the host, never by the port ----------------- */
	/* Handed out of buffers of Diatom's own, PATH_MAX long and zero past the
	 * string, never as the caller's pointer. FinalBurn Neo copies the answer
	 * with memcpy(g_save_dir, dir, sizeof g_save_dir) - a fixed MAX_PATH
	 * bytes, however long the string is - and the policy's pointers are argv
	 * strings, which sit near the top of the stack. When little environment
	 * followed them the copy read off the end of the stack: every FBNeo load
	 * segfaulted in a container started with a short environment, measured
	 * 2026-11-03, and the same build loaded fine with one more variable set.
	 * A launcher's environment is not something to rest that on. */
	case MASK(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY): {
		static char dir[4096];

		if (!g_policy->system_dir) return false;
		memset(dir, 0, sizeof dir);
		snprintf(dir, sizeof dir, "%s", g_policy->system_dir);
		*(const char **)data = dir;
		return true;
	}
	case MASK(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY): {
		static char dir[4096];

		if (!g_policy->save_dir) return false;
		memset(dir, 0, sizeof dir);
		snprintf(dir, sizeof dir, "%s", g_policy->save_dir);
		*(const char **)data = dir;
		return true;
	}

	/* ---- core options ---------------------------------------------------- */
	case MASK(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION):
		*(unsigned *)data = 2;
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL):
		/* `us` is English (keys, defaults, values); `local` is the same keys
		 * in GET_LANGUAGE's tongue, with NULL fields falling back to us.
		 * Core Settings shows local's desc when the core shipped one. */
		if (data) {
			const struct retro_core_options_v2_intl *in = data;
			diatom_options_define_v2_intl(in->us, in->local);
		}
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2):
		diatom_options_define_v2(data);
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_CORE_OPTIONS):
		/* v1: same as v2 minus categories. fake08 (and any core that only
		 * checks GET_CORE_OPTIONS_VERSION >= 1) still uses this even when
		 * we advertise version 2. Ignoring it left Core Settings empty. */
		diatom_options_define(data);
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL):
		if (data) diatom_options_define_intl(data);
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_VARIABLES):
		diatom_options_define_vars(data);
		return true;
	case MASK(RETRO_ENVIRONMENT_GET_VARIABLE): {
		struct retro_variable *v = data;
		if (!v) return false;
		v->value = diatom_options_get(v->key);
		/* Returning false means "no value set", which tells the core to keep
		 * its own default. That is the right answer for an unknown key. */
		return v->value != NULL;
	}
	case MASK(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE):
		/* Every frame, all six cores. Must stay this cheap. */
		*(bool *)data = diatom_options_take_update();
		return true;

	case MASK(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS):
		/* "B = Jump" for this game, offered free on every load. Kept rather
		 * than discarded because it is what makes a remap screen readable:
		 * without it a launcher can only offer `B -> ?`. */
		capture_descriptors((const struct retro_input_descriptor *)data);
		return true;

	/* ---- accepted and ignored ------------------------------------------- */
	case MASK(RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL):
		return true;
	/* How many ports the core has, which is all Diatom reads of it: player
	 * 2's guests get a joypad on a port only where the core has one
	 * (main.c's player2_set). Kept per core, as the disc tray is: a
	 * resident core may say it only once. */
	case MASK(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO): {
		const struct retro_controller_info *ci = data;
		unsigned n = 0;

		if (!g_bound || !ci) return true;
		while (n < 64 && (ci[n].types || ci[n].num_types)) n++;
		g_bound->ports = (int)n;
		return true;
	}

	/* ---- kept for achievements ------------------------------------------- */
	/* Both were in the ignore list above until 2026-08-29. The map in
	 * particular had to be captured rather than noted: the header says the
	 * frontend must keep its own copy, because the core's is valid only for
	 * the duration of this call. */
	case MASK(RETRO_ENVIRONMENT_SET_MEMORY_MAPS):
		diatom_cheevos_note_map(data);
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS):
		diatom_cheevos_note_support(data ? *(const bool *)data : true);
		return true;

	/* ---- discs ----------------------------------------------------------- */
	/* A multi-disc game - one .m3u, or one .pbp holding several discs - needs
	 * the frontend to change discs when the game asks for the next one, and
	 * the core gives the frontend its tray through these. Declining them was
	 * harmless for every cartridge core and is not for pcsx_rearmed, which
	 * then loads disc 1 and leaves a player at "insert disc 2" for good.
	 *
	 * Version 1 is the EXT interface, which adds labels and paths. pcsx_rearmed
	 * asks for the version from retro_init and hands over EXT when told 1 or
	 * more, the plain one otherwise; both are taken. Kept on the core, not
	 * here: see `disc` in diatom.h for why a global would be wrong. */
	case MASK(RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION):
		*(unsigned *)data = 1;
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE):
		if (!g_bound || !data) return false;
		g_bound->disc     = *(const struct retro_disk_control_ext_callback *)data;
		g_bound->disc_set = true;
		return true;
	case MASK(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE): {
		const struct retro_disk_control_callback *d = data;

		if (!g_bound || !d) return false;
		memset(&g_bound->disc, 0, sizeof g_bound->disc);
		g_bound->disc.set_eject_state     = d->set_eject_state;
		g_bound->disc.get_eject_state     = d->get_eject_state;
		g_bound->disc.get_image_index     = d->get_image_index;
		g_bound->disc.set_image_index     = d->set_image_index;
		g_bound->disc.get_num_images      = d->get_num_images;
		g_bound->disc.replace_image_index = d->replace_image_index;
		g_bound->disc.add_image_index     = d->add_image_index;
		g_bound->disc_set = true;
		return true;
	}

	/* The game as it came out of its zip, for a core that takes the bytes
	 * (core.c, describe_in_archive): Handy reads its cart from nothing
	 * else. Answered only while such a game loads, which is also the only
	 * time libretro lets a core ask; every other load is refused as it
	 * always was, so no core loading a plain file changes how it does. */
	case MASK(RETRO_ENVIRONMENT_GET_GAME_INFO_EXT):
		if (!g_ext_on || !data) return false;
		*(const struct retro_game_info_ext **)data = &g_ext;
		return true;

	case MASK(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME):
		/* Recorded rather than ignored: such a core is loaded with
		 * retro_load_game(NULL), and passing it a path instead fails. */
		g_policy->supports_no_game = data ? *(const bool *)data : true;
		return true;

	/* ---- misc ------------------------------------------------------------ */
	case MASK(RETRO_ENVIRONMENT_GET_LOG_INTERFACE):
		((struct retro_log_callback *)data)->log = core_log;
		return true;
	case MASK(RETRO_ENVIRONMENT_GET_LANGUAGE):
		/* So a core fills SET_CORE_OPTIONS_V2_INTL's local for the UI language
		 * (--language). English until the launcher says otherwise. */
		*(unsigned *)data = g_policy ? g_policy->language : RETRO_LANGUAGE_ENGLISH;
		return true;

	/* ---- rumble ---------------------------------------------------------- */
	/* Answered only where the port has a motor (caps.rumble): a core told
	 * yes on a device without one would spend its effort on nothing, and
	 * mGBA and pcsx_rearmed check the answer. flycast2021 asks as it loads
	 * a game and had no Puru Puru pack until this was answered. */
	case MASK(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE): {
		struct retro_rumble_interface *r = data;

		if (!g_caps || !g_caps->rumble || !r) return false;
		r->set_rumble_state = cb_rumble;
		g_rumble_asked = true;
		return true;
	}

	/* ---- the game's own end ---------------------------------------------- */
	/* The core ending its game itself: PrBoom's Quit Game, ScummVM's Quit.
	 * Taken as the player quitting (main.c ends the session at the end of
	 * this frame, its state on exit written, EXIT reason=user), since the
	 * player chose it in the game. Declined until 1.0.6, which left PrBoom
	 * running no frames on the last picture for good: a hang, to the player.
	 * A core that asks before RUNNING asks of a game that never ran, and the
	 * flag is cleared at each start. */
	case MASK(RETRO_ENVIRONMENT_SHUTDOWN):
		g_core_quit = true;
		return true;

	/* ---- a core's own words ---------------------------------------------- */
	/* What a core says on the screen, in its English: RetroArch draws it
	 * over the game. ZyperOS draws none of it, but for the one that answers
	 * a press: FCEUmm's word on a Famicom Disk System disk, after L1 or R1
	 * (src/fdsdisk.h), which goes to the launcher as DISK, and its pop-up
	 * says it in the player's language ("Disk 1 · Side B"). Every other
	 * message is the core talking to nobody, as it was when this was
	 * declined. Called inside retro_run, on the frame loop's thread, as the
	 * STICK line is sent. */
	case MASK(RETRO_ENVIRONMENT_SET_MESSAGE): {
		const struct retro_message *msg = data;
		fdsdisk_msg d;

		if (!msg || !diatom_fdsdisk_parse(msg->msg, &d)) return false;
		if (d.what == FDSDISK_EJECT_FIRST)
			diatom_proto_send("DISK\tstate=%s", diatom_fdsdisk_word(d.what));
		else
			diatom_proto_send("DISK\tstate=%s\tdisk=%d\tof=%d\tside=%c",
			                  diatom_fdsdisk_word(d.what), d.disk, d.of, d.side);
		return true;
	}

	/* ---- the microphone -------------------------------------------------- */
	/* No handheld has one, so it is the Microphone hotkey's (src/mic.h): a
	 * blow while SELECT+Y is held, silence otherwise, the one a desktop
	 * gets too. dsperate-lr asks once a game, at load, and opens it the
	 * first time the game reads the DS's microphone; until then, and in a
	 * game that never listens, nothing changes. Declined until 1.1.2,
	 * which left a game that asks the player to blow waiting for good. */
	case MASK(RETRO_ENVIRONMENT_GET_MICROPHONE_INTERFACE):
		return diatom_mic_interface(data);

	default:
		/* Declined on purpose: the 17 commands the inventory found cores
		 * asking for and shrugging off when refused, and anything new. */
		return false;
	}
}

/* Defined down with the map, which is the state it exists to advance. */
static void turbo_tick(void);

/* The pad is read here, inside the core's frame, so a press is new to the
 * core on the very frame it is new to Diatom. Whatever judges a press as it
 * comes (SELECT's chords, main.c) judges it here too, or the frame it goes
 * down would reach the game before anything had seen it.
 *
 * Once a frame, at the core's poll or at its first question about the pad,
 * whichever comes first. Most cores poll at the top of retro_run, and nothing
 * changes for them. Mupen64Plus-Next polls at the N64's vertical interrupt,
 * which is the END of its retro_run, and the game reads the pad during the
 * next one: what it read had waited out the frame loop's sleep, most of the
 * 16.7 ms of a frame, before the game saw it. Read at the first question
 * instead, a press is as fresh as the frame that reads it. RetroArch reads
 * the pad the same way by default (input_poll_type_behavior "late"). A poll
 * after that in the same frame is a repeat and is dropped, so a frame is still
 * one turn of SELECT's chords and of the turbo pulse. */
static bool g_polled;
/* The guests' pads (player2.h), read with player 1's: once a frame, and
 * ports 1 to 3 answer from them, g_p2_pad[port - 1], 0 for every port past
 * the system's players. Neither read nor answered while player 2 is off, so
 * a game without it polls and reads its pads exactly as before it. */
static uint32_t g_p2_pad[P2S_GUESTS];
/* Same Buttons (diatom.h): port 1 answers as port 0 while it is on and no
 * guest has port 1 */
static bool g_same;

void diatom_input_set_same(bool on)
{
	g_same = on;
}

bool diatom_input_same(void)
{
	return g_same;
}

void diatom_env_frame_begin(void)
{
	g_polled = false;
}

/* RUN lstick=dpad: the left stick is the d-pad too (stick.h). g_lstick is
 * the d-pad it holds at the last poll, g_lstick_down what of it went down
 * there and was not held already, by the d-pad or by the stick, and
 * g_pad_was the pad, the stick's d-pad in it, at the poll before. */
static bool     g_lstick_on;
static uint32_t g_lstick, g_lstick_down, g_pad_was;

void diatom_input_set_lstick(bool on)
{
	g_lstick_on = on;
	g_lstick = g_lstick_down = g_pad_was = 0;
}

void diatom_env_input_poll(void)
{
	int16_t x, y;

	g_pad_was = diatom_port_input_state() | g_lstick;
	diatom_port_input_poll();
	g_lstick = g_lstick_on && diatom_port_input_lstick(&x, &y)
	         ? stick_dpad_of(g_lstick, x, y, STICK_FULL) : 0;
	g_lstick_down = g_lstick & ~g_pad_was;
}

uint32_t diatom_env_input_state(void)
{
	return diatom_port_input_state() | g_lstick;
}

/* What went down at the last poll, the stick's d-pad's too */
static uint32_t env_input_pressed(void)
{
	return diatom_port_input_pressed() | g_lstick_down;
}

static void cb_input_poll(void)
{
	if (g_polled) return;
	g_polled = true;
	diatom_env_input_poll();
	g_pressed |= env_input_pressed();
	if (g_poll_hook)
		g_hook_hide = g_poll_hook(diatom_env_input_state(), env_input_pressed(),
		                          &g_hook_give);
	turbo_tick();
	if (p2_on()) p2_pads((unsigned)(diatom_port_now_us() / 1000), g_p2_pad);
}

uint32_t diatom_env_pressed(void)
{
	const uint32_t p = g_pressed;

	g_pressed = 0;
	return p;
}

static uint32_t diatom_bits_to_retropad_mask(uint32_t bits)
{
	static const int to_rp[DIATOM_BTN_COUNT] = {
		[DIATOM_BTN_UP]     = RETRO_DEVICE_ID_JOYPAD_UP,
		[DIATOM_BTN_DOWN]   = RETRO_DEVICE_ID_JOYPAD_DOWN,
		[DIATOM_BTN_LEFT]   = RETRO_DEVICE_ID_JOYPAD_LEFT,
		[DIATOM_BTN_RIGHT]  = RETRO_DEVICE_ID_JOYPAD_RIGHT,
		[DIATOM_BTN_A]      = RETRO_DEVICE_ID_JOYPAD_A,
		[DIATOM_BTN_B]      = RETRO_DEVICE_ID_JOYPAD_B,
		[DIATOM_BTN_X]      = RETRO_DEVICE_ID_JOYPAD_X,
		[DIATOM_BTN_Y]      = RETRO_DEVICE_ID_JOYPAD_Y,
		[DIATOM_BTN_L1]     = RETRO_DEVICE_ID_JOYPAD_L,
		[DIATOM_BTN_R1]     = RETRO_DEVICE_ID_JOYPAD_R,
		[DIATOM_BTN_L2]     = RETRO_DEVICE_ID_JOYPAD_L2,
		[DIATOM_BTN_R2]     = RETRO_DEVICE_ID_JOYPAD_R2,
		[DIATOM_BTN_SELECT] = RETRO_DEVICE_ID_JOYPAD_SELECT,
		[DIATOM_BTN_START]  = RETRO_DEVICE_ID_JOYPAD_START,
		[DIATOM_BTN_MENU]   = -1,
		[DIATOM_BTN_L3]     = RETRO_DEVICE_ID_JOYPAD_L3,
		[DIATOM_BTN_R3]     = RETRO_DEVICE_ID_JOYPAD_R3,
		[DIATOM_BTN_HOME]   = -1,
	};
	uint32_t mask = 0;

	for (int b = 0; b < DIATOM_BTN_COUNT; b++) {
		if ((bits & DIATOM_BIT(b)) && to_rp[b] >= 0)
			mask |= 1u << to_rp[b];
	}
	return mask;
}

uint32_t diatom_env_p2_pad(void)
{
	uint32_t any = diatom_bits_to_retropad_mask(diatom_port_input_p2_state());

	if (!p2_on()) return any;
	for (unsigned k = 0; k < P2S_GUESTS; k++) any |= g_p2_pad[k];
	return any;
}

/* Canonical button names. The protocol speaks these, never retropad numbers,
 * so libretro's numbering stops at this file exactly as it stops at the port.
 * Order matches the enum. */
static const char *const button_names[DIATOM_BTN_COUNT] = {
	"up", "down", "left", "right", "a", "b", "x", "y",
	"l1", "r1", "l2", "r2", "select", "start", "menu", "l3", "r3"
};

/* Canonical Diatom buttons -> retropad. Near-identity by design; its purpose is
 * keeping libretro.h out of the port, not translation.
 *
 * No longer const: this is the ONE layer a remap touches, so there is one
 * implementation of remapping however many ports exist. It is data, and
 * `identity_map` below is what RUN resets it to. */
static int button_map[DIATOM_BTN_COUNT] = {
	[DIATOM_BTN_UP]     = RETRO_DEVICE_ID_JOYPAD_UP,
	[DIATOM_BTN_DOWN]   = RETRO_DEVICE_ID_JOYPAD_DOWN,
	[DIATOM_BTN_LEFT]   = RETRO_DEVICE_ID_JOYPAD_LEFT,
	[DIATOM_BTN_RIGHT]  = RETRO_DEVICE_ID_JOYPAD_RIGHT,
	[DIATOM_BTN_A]      = RETRO_DEVICE_ID_JOYPAD_A,
	[DIATOM_BTN_B]      = RETRO_DEVICE_ID_JOYPAD_B,
	[DIATOM_BTN_X]      = RETRO_DEVICE_ID_JOYPAD_X,
	[DIATOM_BTN_Y]      = RETRO_DEVICE_ID_JOYPAD_Y,
	[DIATOM_BTN_L1]     = RETRO_DEVICE_ID_JOYPAD_L,
	[DIATOM_BTN_R1]     = RETRO_DEVICE_ID_JOYPAD_R,
	[DIATOM_BTN_L2]     = RETRO_DEVICE_ID_JOYPAD_L2,
	[DIATOM_BTN_R2]     = RETRO_DEVICE_ID_JOYPAD_R2,
	[DIATOM_BTN_SELECT] = RETRO_DEVICE_ID_JOYPAD_SELECT,
	[DIATOM_BTN_START]  = RETRO_DEVICE_ID_JOYPAD_START,
	[DIATOM_BTN_MENU]   = -1,          /* Diatom's own; never reaches a core */
	[DIATOM_BTN_L3]     = RETRO_DEVICE_ID_JOYPAD_L3,
	[DIATOM_BTN_R3]     = RETRO_DEVICE_ID_JOYPAD_R3,
	[DIATOM_BTN_HOME]   = -1,          /* Diatom's own; never reaches a core */
};

static int identity_map[DIATOM_BTN_COUNT];
static bool g_map_saved;

/* A second layer of the map, in force while one button is held: in a pair
 * `select+a:a`, SELECT is that button (shift_src) and the pair is a's
 * binding under it. A button the layer does not name keeps its binding. For
 * a system whose core reads the same caps two ways - the N64's: the A cap is
 * the N64's A (a:b, the core reading its A from the RetroPad's B), and under
 * SELECT, which holds the core's R2, the four caps are the C buttons where
 * they sit, which the core reads from the RetroPad's own A, B, X and Y. No
 * turbo in the layer. -1: no layer. */
static int  shift_src = -1;
static int  shift_map[DIATOM_BTN_COUNT];
static bool shift_set[DIATOM_BTN_COUNT];

/* Turbo. A pulse is a property of a BINDING, so this table is written and
 * reset in lockstep with button_map above and never on its own: two tables
 * that both answer "what does X do" would be free to disagree, and that class
 * of disagreement is why the state plane gives each item one owner.
 *
 * turbo_period[b] is half a cycle in FRAMES - `x:a~3` is three frames pressed,
 * three released - and 0 means an ordinary binding. Frames rather than
 * milliseconds because the core advances in frames, so the pulse is
 * deterministic, reproducible, and does not drift when the frame rate does.
 *
 * turbo_anchor[b] is the frame the source last went down. The phase is measured
 * from there rather than from an absolute counter so the first frame of a press
 * is always ON; anchored absolutely, half of all presses would open on an OFF
 * half-cycle and the button would feel like it had missed. */
#define TURBO_PERIOD_MAX 30       /* frames; a slower pulse is a typo */
static int  turbo_period[DIATOM_BTN_COUNT];
static long turbo_anchor[DIATOM_BTN_COUNT];
static uint32_t turbo_prev;      /* held mask at the previous poll, for edges */

/* Hold-modifier turbo (`r2:turbo` or `r2:turbo~N`): while this button is held
 * (and not hidden by a SELECT hotkey chord), eligible held action buttons
 * pulse at `turbo_mod_period` half-period frames and the modifier itself is
 * hidden from the core. D-pad, START, SELECT, MENU, and analog clicks are
 * excluded so movement and pause never stutter. */
#define TURBO_MOD_DEFAULT 3
#define TURBO_MOD_ELIGIBLE ( \
	DIATOM_BIT(DIATOM_BTN_A) | DIATOM_BIT(DIATOM_BTN_B) | \
	DIATOM_BIT(DIATOM_BTN_X) | DIATOM_BIT(DIATOM_BTN_Y) | \
	DIATOM_BIT(DIATOM_BTN_L1) | DIATOM_BIT(DIATOM_BTN_R1) | \
	DIATOM_BIT(DIATOM_BTN_L2) | DIATOM_BIT(DIATOM_BTN_R2))
static int turbo_mod_period[DIATOM_BTN_COUNT];

static int active_turbo_mod_period(uint32_t state)
{
	int b;

	for (b = 0; b < DIATOM_BTN_COUNT; b++)
		if (turbo_mod_period[b] && (state & DIATOM_BIT(b)))
			return turbo_mod_period[b];
	return 0;
}

static int effective_turbo_period(int b, int mod_p)
{
	if (turbo_period[b]) return turbo_period[b];
	if (mod_p && (TURBO_MOD_ELIGIBLE & DIATOM_BIT(b))) return mod_p;
	return 0;
}

/* Advanced once per frame by cb_input_poll, which libretro guarantees is called
 * once per retro_run before any input_state query. That makes it exactly the
 * right clock for pulsing input, and means no frame number has to be plumbed in
 * from the host. */
static long g_input_frame;

/* RUN stick=dpad: the d-pad is the left analog stick (stick.h). g_stick_sel
 * is the SELECT rule's answer at the last poll: the d-pad is the game's
 * D-pad for now. */
static bool     g_stick_on, g_stick_sel;
static stick    g_stick;
static uint32_t g_stick_was;
/* RUN stick=toggle: no SELECT rule; the d-pad is the d-pad or the stick, by
 * its side alone. */
static bool     g_stick_toggle;
/* RUN stick=plain: the toggle's stick side, and the d-pad stays the joypad's
 * d-pad too, so a game that reads only the d-pad still moves (a PlayStation
 * game whose DualShock stays digital): the d-pad is both */
static bool     g_stick_both;
/* The side the d-pad is on, in every mode: true while it is the d-pad
 * (stick=toggle, and the -pad modes, start there). A button the map gives
 * Stick On/Off turns it (`r2:stick`, the PSP's R2: main.c), and while one
 * given Stick While Held (`l2:stickhold`) is held the d-pad is on the other
 * side (g_stick_holding). On the stick side, stick=dpad's SELECT rule still
 * gives the d-pad to the game's D-pad. */
static bool     g_stick_pad, g_stick_holding;
/* Those buttons, from the map (diatom_input_set_map). The map gives them
 * none: the core never sees them. */
static uint32_t g_stick_tog_keys, g_stick_hold_keys;

/* The d-pad is the game's d-pad now, not the stick: on the d-pad's side, or
 * on the stick's with SELECT's rule giving it to the D-pad */
static bool stick_dpad_now(void)
{
	return (g_stick_pad != g_stick_holding) || (!g_stick_toggle && g_stick_sel);
}

/* Labels the core gave us, indexed by canonical button after resolving the
 * active map - so they track a remap for free and a launcher never has to. */
static char g_label[DIATOM_BTN_COUNT][64];
static char g_retro_label[16][64];   /* by retropad id, as the core sends them */

static void relabel(void)
{
	int b;

	for (b = 0; b < DIATOM_BTN_COUNT; b++) {
		int id = button_map[b];
		g_label[b][0] = '\0';
		if (id >= 0 && id < (int)(sizeof g_retro_label / sizeof g_retro_label[0]))
			snprintf(g_label[b], sizeof g_label[b], "%s", g_retro_label[id]);
	}
}

static void capture_descriptors(const struct retro_input_descriptor *d)
{
	memset(g_retro_label, 0, sizeof g_retro_label);
	/* Port 0 only. Multiple controller ports are not in scope (input is
	 * digital only; nothing here has asked for a second pad yet), and taking
	 * port 0's labels is right for the single-player case that does exist. */
	for (; d && d->description; d++)
		if (d->port == 0 && d->device == RETRO_DEVICE_JOYPAD &&
		    d->id < sizeof g_retro_label / sizeof g_retro_label[0])
			snprintf(g_retro_label[d->id], sizeof g_retro_label[d->id],
			         "%s", d->description);
	relabel();
}

static int button_by_name(const char *name)
{
	int b;

	for (b = 0; b < DIATOM_BTN_COUNT; b++)
		if (button_names[b] && !strcmp(button_names[b], name)) return b;
	return -1;
}

static void ensure_identity(void)
{
	if (g_map_saved) return;                 /* what we shipped with IS identity */
	memcpy(identity_map, button_map, sizeof identity_map);
	g_map_saved = true;
}

/* One frame of pulse bookkeeping, from the one callback libretro promises is
 * called exactly once per retro_run and before any input_state query. Doing it
 * here rather than inside cb_input_state is the whole reason two buttons cannot
 * disagree about where in the cycle they are: that function runs several times
 * a frame, once per queried id. */
static void turbo_tick(void)
{
	uint32_t held;
	int b;

	g_input_frame++;
	held = (diatom_env_input_state() & ~(g_suppress | g_hook_hide)) | g_hook_give;
	if (g_stick_on && !g_stick_toggle) {
		/* The pad as pressed, less only what was held as the game began:
		 * SELECT goes by the stick's own rule here, not by the chords' */
		uint32_t pad = diatom_env_input_state() & ~g_suppress;

		g_stick_sel = stick_turn(&g_stick, pad, g_stick_was);
		g_stick_was = pad;
	}
	{
		int mod_p = active_turbo_mod_period(held);
		uint32_t next_prev = 0;

		for (b = 0; b < DIATOM_BTN_COUNT; b++) {
			int eff_p = effective_turbo_period(b, mod_p);

			if (eff_p && (held & DIATOM_BIT(b))) {
				next_prev |= DIATOM_BIT(b);
				if (!(turbo_prev & DIATOM_BIT(b)))
					turbo_anchor[b] = g_input_frame;
			}
		}
		turbo_prev = next_prev;
	}
}

/* RUN resets the map. Diatom is resident, so without this a table sent for one
 * game silently governs the next - a footgun that fires only on the games the
 * user did NOT configure, which is the worst possible place for it. */
void diatom_input_reset_map(void)
{
	ensure_identity();
	memcpy(button_map, identity_map, sizeof button_map);
	shift_src = -1;
	memset(shift_set, 0, sizeof shift_set);
	g_stick_tog_keys = g_stick_hold_keys = 0;
	g_stick_holding = false;
	memset(turbo_period, 0, sizeof turbo_period);
	memset(turbo_mod_period, 0, sizeof turbo_mod_period);
	memset(turbo_anchor, 0, sizeof turbo_anchor);
	turbo_prev = 0;
	relabel();
}

void diatom_input_set_stick(bool dpad)
{
	g_stick_on = dpad;
	g_stick_sel = false;
	g_stick_toggle = false;
	g_stick_both = false;
	g_stick_pad = false;
	g_stick_holding = false;
	g_stick_was = 0;
	stick_reset(&g_stick);
}

void diatom_input_set_stick_toggle(bool as_stick)
{
	diatom_input_set_stick(true);
	g_stick_toggle = true;
	g_stick_pad = !as_stick;
}

void diatom_input_set_stick_plain(void)
{
	diatom_input_set_stick_toggle(true);
	g_stick_both = true;
}

void diatom_input_stick_side(bool pad)
{
	g_stick_pad = pad;
}

bool diatom_input_stick_flip(void)
{
	if (g_stick_on) g_stick_pad = !g_stick_pad;
	return g_stick_on && !g_stick_pad;
}

void diatom_input_stick_hold(bool held)
{
	g_stick_holding = g_stick_on && held;
}

uint32_t diatom_input_stick_keys(uint32_t *hold)
{
	if (hold) *hold = g_stick_on ? g_stick_hold_keys : 0;
	return g_stick_on ? g_stick_tog_keys : 0;
}

/* `spec` is the state plane's whole-table form: `a:b,x:none`, or `identity`.
 * Applied whole or not at all - a half-applied map is unplayable in a way that
 * is hard to diagnose, so a single bad pair rejects the message. */
bool diatom_input_set_map(const char *spec)
{
	int next[DIATOM_BTN_COUNT], next_period[DIATOM_BTN_COUNT], next_mod[DIATOM_BTN_COUNT];
	int next_shift[DIATOM_BTN_COUNT], next_src = -1;
	bool next_set[DIATOM_BTN_COUNT];
	uint32_t next_tog = 0, next_hold = 0;
	char buf[512], *save = NULL, *pair;

	ensure_identity();
	if (!spec || !*spec || !strcmp(spec, "identity")) {
		diatom_input_reset_map();
		return true;
	}

	/* Built beside the live table, never in it. Rejecting a bad pair after
	 * having already cleared the old map would be a silent third outcome:
	 * neither the requested map nor the one the launcher still believes in. */
	memcpy(next, identity_map, sizeof next);
	memset(next_period, 0, sizeof next_period);
	memset(next_mod, 0, sizeof next_mod);
	memset(next_set, 0, sizeof next_set);
	memset(next_shift, 0, sizeof next_shift);
	snprintf(buf, sizeof buf, "%s", spec);

	for (pair = strtok_r(buf, ",", &save); pair; pair = strtok_r(NULL, ",", &save)) {
		char *colon = strchr(pair, ':'), *tilde, *plus;
		int from, to, period = 0;

		if (!colon) return false;
		*colon = '\0';
		/* The layer's pairs, `held+from:to` (shift_src above): one held
		 * button for the whole map, never MENU, and no turbo */
		plus = strchr(pair, '+');
		if (plus) {
			int src;

			*plus = '\0';
			src = button_by_name(pair);
			from = button_by_name(plus + 1);
			if (src < 0 || src == DIATOM_BTN_MENU || (next_src >= 0 && src != next_src))
				return false;
			if (from < 0 || from == DIATOM_BTN_MENU || from == src) return false;
			if (strchr(colon + 1, '~')) return false;
			next_src = src;
			if (!strcmp(colon + 1, "none")) {
				next_shift[from] = -1;
			} else {
				to = button_by_name(colon + 1);
				if (to < 0 || to == DIATOM_BTN_MENU) return false;
				next_shift[from] = identity_map[to];
			}
			next_set[from] = true;
			continue;
		}
		from = button_by_name(pair);
		/* MENU is unmappable BY CONSTRUCTION, not by policy. Refusing it on
		 * either side is the only place that rule can actually be enforced,
		 * and letting it through would let a user map away the button that
		 * opens the screen which would undo it. */
		if (from < 0 || from == DIATOM_BTN_MENU) return false;

		/* The turbo pulse. Split the target from its period BEFORE naming the
		 * target, so `a~3` reads as the button `a` at period 3 rather than as a
		 * button nobody has - which is also exactly why a Diatom older than
		 * this rejects the whole map instead of misreading it. */
		tilde = strchr(colon + 1, '~');
		if (tilde) {
			char *end;
			long v;

			*tilde = '\0';
			v = strtol(tilde + 1, &end, 10);
			/* `~0` is a plain binding in a costume, and the ceiling keeps a
			 * typo from producing a pulse slower than any game can use. */
			if (end == tilde + 1 || *end || v < 1 || v > TURBO_PERIOD_MAX)
				return false;
			period = (int)v;
		}

		if (!strcmp(colon + 1, "none")) {
			/* A period against an unbound button would store a pulse nothing
			 * can emit and read back as a map the launcher never sent. */
			if (period) return false;
			next[from] = -1;
			continue;
		}
		/* The d-pad's side on a button (g_stick_pad): no button of the
		 * core's, so none, and never a pulse */
		if (!strcmp(colon + 1, "stick") || !strcmp(colon + 1, "stickhold")) {
			if (period) return false;
			next[from] = -1;
			if (colon[6]) next_hold |= DIATOM_BIT(from);
			else          next_tog |= DIATOM_BIT(from);
			continue;
		}
		/* Hold-modifier turbo (`r2:turbo` or `r2:turbo~N`): hidden from the
		 * core, pulses held action buttons while held */
		if (!strcmp(colon + 1, "turbo")) {
			next[from] = -1;
			next_mod[from] = period ? period : TURBO_MOD_DEFAULT;
			continue;
		}
		to = button_by_name(colon + 1);
		if (to < 0 || to == DIATOM_BTN_MENU) return false;
		next[from] = identity_map[to];
		next_period[from] = period;
	}

	memcpy(button_map, next, sizeof button_map);
	memcpy(turbo_period, next_period, sizeof turbo_period);
	memcpy(turbo_mod_period, next_mod, sizeof turbo_mod_period);
	g_stick_tog_keys = next_tog;
	g_stick_hold_keys = next_hold;
	if (!next_hold) g_stick_holding = false;
	shift_src = next_src;
	memcpy(shift_map, next_shift, sizeof shift_map);
	memcpy(shift_set, next_set, sizeof shift_set);
	/* Say what landed. A map arrives once a launch, from a config file nobody
	 * looks at, and silence here cost an hour on 2026-08-31: a turbo that did
	 * nothing was indistinguishable from a map that never arrived, from one
	 * that was refused, and from a test rig that could not press the button.
	 * Options already log this way, for the same reason. */
	{
		char msg[560];
		snprintf(msg, sizeof msg, "map: %s", spec);
		diatom_port_log(DIATOM_LOG_INFO, msg);
	}
	/* Any pulse in flight was measured from a press of a binding that no longer
	 * exists. Clearing turbo_prev as well guarantees the next poll sees a held
	 * button as a fresh edge and re-anchors it. */
	memset(turbo_anchor, 0, sizeof turbo_anchor);
	turbo_prev = 0;
	relabel();
	return true;
}

void diatom_input_emit_map(void)
{
	char out[512];
	size_t n = 0;
	int b;

	/* Not optional. `identity_map` is zero until something saves it, and every
	 * canonical button then compares unequal to its own identity and reports
	 * `none` - so an idle Diatom, asked for its map before any game had run,
	 * answered that every button was unbound. Found on hardware 2026-08-26;
	 * the desktop test missed it because RUN saves identity on the way past. */
	ensure_identity();
	out[0] = '\0';
	for (b = 0; b < DIATOM_BTN_COUNT; b++) {
		const char *to = "none";
		int t;

		if (button_map[b] == identity_map[b] && !turbo_period[b] && !turbo_mod_period[b]) continue;
		if (turbo_mod_period[b]) {
			if (turbo_mod_period[b] == TURBO_MOD_DEFAULT)
				n += (size_t)snprintf(out + n, sizeof out - n, "%s%s:turbo",
				                      n ? "," : "", button_names[b]);
			else
				n += (size_t)snprintf(out + n, sizeof out - n, "%s%s:turbo~%d",
				                      n ? "," : "", button_names[b], turbo_mod_period[b]);
			if (n >= sizeof out) break;
			continue;
		}
		for (t = 0; t < DIATOM_BTN_COUNT; t++)
			if (button_map[b] >= 0 && identity_map[t] == button_map[b]) {
				to = button_names[t];
				break;
			}
		if (g_stick_tog_keys & DIATOM_BIT(b)) to = "stick";
		if (g_stick_hold_keys & DIATOM_BIT(b)) to = "stickhold";
		n += (size_t)snprintf(out + n, sizeof out - n, "%s%s:%s",
		                      n ? "," : "", button_names[b], to);
		/* Checked between the two writes, not only after: snprintf returns what
		 * it WOULD have written, so a second call with an already-overflowed n
		 * would underflow `sizeof out - n` and write past the buffer. */
		if (n >= sizeof out) break;
		if (turbo_period[b])
			n += (size_t)snprintf(out + n, sizeof out - n, "~%d",
			                      turbo_period[b]);
		if (n >= sizeof out) break;
	}
	/* And the layer, as it was sent */
	for (b = 0; shift_src >= 0 && b < DIATOM_BTN_COUNT && n < sizeof out; b++) {
		const char *to = "none";
		int t;

		if (!shift_set[b]) continue;
		for (t = 0; t < DIATOM_BTN_COUNT; t++)
			if (shift_map[b] >= 0 && identity_map[t] == shift_map[b]) {
				to = button_names[t];
				break;
			}
		n += (size_t)snprintf(out + n, sizeof out - n, "%s%s+%s:%s", n ? "," : "",
		                      button_names[shift_src], button_names[b], to);
	}
	if (n >= sizeof out) out[sizeof out - 1] = '\0';
	diatom_proto_send("MAP\tmap=%s", out[0] ? out : "identity");
}

void diatom_input_emit_labels(void)
{
	int b, n = 0;

	for (b = 0; b < DIATOM_BTN_COUNT; b++)
		if (g_label[b][0]) n++;

	/* A button with no label is omitted and does not count. Many cores
	 * describe nothing at all, several describe only some buttons, and a
	 * button mapped to `none` has nothing to describe - one rule covers all
	 * three, and a launcher shows its own name for whatever is absent. */
	diatom_proto_send("INPUTS\tcount=%d", n);
	for (b = 0; b < DIATOM_BTN_COUNT; b++)
		if (g_label[b][0])
			diatom_proto_send("INPUT\tid=%s\tlabel=%s",
			                  button_names[b], g_label[b]);
}

uint16_t diatom_env_local_joypad_mask(void)
{
	uint32_t state = (diatom_env_input_state() & ~(g_suppress | g_hook_hide)) | g_hook_give;
	uint16_t mask = 0;
	bool layer;
	int b;

	if (g_stick_on && !stick_dpad_now() && !g_stick_both) state &= ~STICK_DPAD;
	const int mod_p = active_turbo_mod_period(state);
	layer = shift_src >= 0 && (state & DIATOM_BIT(shift_src));
	for (b = 0; b < DIATOM_BTN_COUNT; b++) {
		int target, p;
		if (layer && shift_set[b]) {
			target = shift_map[b];
			if (target >= 0 && target <= 15 && (state & DIATOM_BIT(b)))
				mask |= (uint16_t)(1u << target);
			continue;
		}
		target = button_map[b];
		if (target < 0 || target > 15 || !(state & DIATOM_BIT(b))) continue;
		p = effective_turbo_period(b, mod_p);
		if (!p || (((g_input_frame - turbo_anchor[b]) / p) % 2 == 0))
			mask |= (uint16_t)(1u << target);
	}
	return mask;
}

static int16_t cb_input_state(unsigned port, unsigned device,
                              unsigned index, unsigned id)
{
	uint32_t state;
	int b;

	if (port == 0 && device == RETRO_DEVICE_POINTER && index == 0) {
		switch (id) {
		case RETRO_DEVICE_ID_POINTER_X:       return g_ptr_x;
		case RETRO_DEVICE_ID_POINTER_Y:       return g_ptr_y;
		case RETRO_DEVICE_ID_POINTER_PRESSED: return g_ptr_down;
		case RETRO_DEVICE_ID_POINTER_COUNT:   return g_ptr_down ? 1 : 0;
		default:                              return 0;
		}
	}
	/* A core that asks before it polls, this frame: see cb_input_poll */
	if (!g_polled) cb_input_poll();

	/* Rollback netplay owns every joypad port while linked so replays and
	 * both handhelds observe identical synchronized input masks. */
	if (diatom_netplay_active() && device == RETRO_DEVICE_JOYPAD) {
		if (port < NP_MAX_PLAYERS) {
			uint16_t mask = diatom_netplay_pad(port);
			if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return (int16_t)mask;
			return id <= 15 && ((mask >> id) & 1u);
		}
		return 0;
	}

	/* Same Buttons: player 2's joypad and sticks are player 1's, the very
	 * answer port 0 gets below (the map, turbo, the chords' hidden buttons
	 * and the stick's d-pad included), so the game hears one pad as both
	 * controllers. A guest of player 2 has port 1 instead (the phone wins);
	 * the launcher turns this off before it starts one, and an on while one
	 * plays is refused (main.c), so this only keeps the one owner. */
	if (port == 1 && g_same && !p2_on() &&
	    (device == RETRO_DEVICE_JOYPAD || device == RETRO_DEVICE_ANALOG))
		port = 0;

	/* The left stick, from the d-pad (RUN stick=dpad), with the same buttons
	 * hidden and given as the joypad's below; centered while the SELECT rule
	 * gives the d-pad to the game's D-pad. Under stick=plain the joypad keeps
	 * the d-pad as well (below). And the handheld's own sticks, where it has
	 * them (diatom_port_input_axes): its left one whenever the d-pad is not
	 * pushing the stick, its right one always. Without them, centered. */
	if (port == 0 && device == RETRO_DEVICE_ANALOG) {
		int16_t x = 0, y = 0, axes[4];
		bool own = index <= RETRO_DEVICE_INDEX_ANALOG_RIGHT && diatom_port_input_axes(axes);

		if (g_stick_on && !stick_dpad_now() && index == RETRO_DEVICE_INDEX_ANALOG_LEFT) {
			state = (diatom_env_input_state() & ~(g_suppress | g_hook_hide)) | g_hook_give;
			stick_axes(state, &x, &y);
		}
		if (!x && !y && own) {
			x = axes[index * 2];
			y = axes[index * 2 + 1];
		}
		return id == RETRO_DEVICE_ID_ANALOG_X ? x : id == RETRO_DEVICE_ID_ANALOG_Y ? y : 0;
	}
	/* Local hardware Player 2 analog sticks (when an external controller is
	 * assigned to Player 2). */
	if (port == 1 && device == RETRO_DEVICE_ANALOG &&
	    index <= RETRO_DEVICE_INDEX_ANALOG_RIGHT) {
		int16_t axes[4];

		if (diatom_port_input_p2_axes(axes))
			return id == RETRO_DEVICE_ID_ANALOG_X ? axes[index * 2]
			     : id == RETRO_DEVICE_ID_ANALOG_Y ? axes[index * 2 + 1] : 0;
		return 0;
	}
	/* Ports 1 to 3 are the guests' joypads, as p2d wrote them, plus optional
	 * local hardware Player 2 merged onto port 1. */
	if (port >= 1 && port <= P2S_GUESTS && device == RETRO_DEVICE_JOYPAD &&
	    (p2_on() || (port == 1 && diatom_port_input_p2_present()))) {
		uint32_t pad = p2_on() ? g_p2_pad[port - 1] : 0;

		if (port == 1) pad |= diatom_bits_to_retropad_mask(diatom_port_input_p2_state());
		if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return (int16_t)pad;
		return id <= 15 && ((pad >> id) & 1u);
	}
	if (port != 0 || device != RETRO_DEVICE_JOYPAD) return 0;

	/* The pad, the left stick's d-pad in it under RUN lstick=dpad: the
	 * stick moves the game as the d-pad does, through the same map */
	state = (diatom_env_input_state() & ~(g_suppress | g_hook_hide)) | g_hook_give;
	/* The d-pad is the stick, and only the stick, unless SELECT says; or
	 * both, under stick=plain */
	if (g_stick_on && !stick_dpad_now() && !g_stick_both) state &= ~STICK_DPAD;

	/* OR, not first-match. Under an identity map no two canonical buttons
	 * share a target so returning the first was always correct; remapping
	 * makes sharing legal, and `SETMAP map=x:b,y:b` must fire for either.
	 * Returning early would have silently dropped one of them.
	 *
	 * A pulse is applied PER SOURCE, inside this loop, before the OR has
	 * finished: holding A while a turbo-X also targets A must give a
	 * continuously held A rather than an interference pattern between the two.
	 * So a source in its OFF half-cycle keeps looking instead of returning 0.
	 */
	{
		/* The layer, while its button is held as the game sees it */
		const int mod_p = active_turbo_mod_period(state);
		const bool layer = shift_src >= 0 && (state & DIATOM_BIT(shift_src));

		for (b = 0; b < DIATOM_BTN_COUNT; b++) {
			int p;

			if (layer && shift_set[b]) {
				if (shift_map[b] == (int)id && (state & DIATOM_BIT(b))) return 1;
				continue;
			}
			if (button_map[b] != (int)id || !(state & DIATOM_BIT(b))) continue;
			p = effective_turbo_period(b, mod_p);
			if (!p) return 1;
			if (((g_input_frame - turbo_anchor[b]) / p) % 2 == 0)
				return 1;
		}
	}
	return 0;
}

/* Video and audio callbacks live in main.c, which owns the frame buffer and
 * the pacing decision - the frame is consumed after retro_run returns, not
 * from inside the callback. */
extern void diatom_on_video(const void *data, unsigned w, unsigned h, size_t pitch);
extern void diatom_on_audio_batch_store(const int16_t *data, size_t frames);

static void cb_video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	diatom_on_video(data, w, h, pitch);
	/* Player 2's copy of the frame (player2.h), after Diatom's own, so the
	 * Pixel's picture never waits on it. Nothing for a dupe, for a frame the
	 * GPU drew, or while player 2 is off. As the core drew it: a game that
	 * turns its screen (SET_ROTATION) is not one player 2 is offered for. */
	p2_frame(data, w, h, pitch,
	         g_policy->pixfmt == DIATOM_PIX_RGB565 ? RETRO_PIXEL_FORMAT_RGB565
	                                               : RETRO_PIXEL_FORMAT_XRGB8888);
}
static size_t cb_audio_batch(const int16_t *data, size_t frames)
{
	diatom_on_audio_batch_store(data, frames);
	return frames;
}
static void cb_audio_sample(int16_t l, int16_t r)
{
	int16_t f[2] = { l, r };
	diatom_on_audio_batch_store(f, 1);
}

/* THE PIXEL FORMAT IS THE ONE THING A CORE DOES NOT RE-DECLARE.
 *
 * A core announces it from retro_init, which runs ONCE for the life of the
 * process: Diatom keeps every core dlopen'd and never unloads it, so the
 * second game on a core skips straight to load_game. Everything else a core
 * says about itself it says again every load, which is why
 * diatom_cheevos_reset can simply throw the old answer away. The format is the
 * exception, and it is the one piece of that state which is process-global.
 *
 * So the format belongs to whichever core initialized LAST, and a core that
 * already spent its retro_init cannot take it back. Read off the device log
 * 2026-09-10, in play order:
 *
 *   retro_init mgba              declares RGB565, GBA correct
 *   retro_init mednafen_pce_fast declares RGB565, PC Engine correct
 *   retro_init fceumm            declares XRGB8888  <- everything flips here
 *   present 240x160 pitch 512    GBA now read 4 bytes to the pixel
 *
 * A 240 pixel row in a 512 byte buffer became a 128 pixel stride, so each row
 * pulled in the next one: every GBA and PC Engine game drew twice across the
 * screen in scrambled color, and stayed that way. genesis_plus_gx was
 * unaffected only because it initialized after the flip.
 *
 * Reported 2026-08-31 and unreproducible for ten days because it needs a
 * specific order - play a core, play a core that disagrees, go back to the
 * first. Nothing about it is rare once you know to do that. */
void diatom_env_pixfmt_begin(void)
{
	if (!g_policy) return;
	/* Back to the default rather than left on the last game's answer, so a
	 * core that has never declared one gets something documented instead of
	 * something inherited. libretro's own default is 0RGB1555, which Diatom
	 * refuses. */
	g_policy->pixfmt     = DIATOM_PIX_RGB565;
	g_policy->pixfmt_set = false;
}

void diatom_env_pixfmt_settle(diatom_core *c)
{
	if (!g_policy || !c) return;

	if (g_policy->pixfmt_set) {          /* it spoke: believe it, and record it */
		c->pixfmt       = g_policy->pixfmt;
		c->pixfmt_known = true;
	} else if (c->pixfmt_known) {        /* it did not: it has not changed its mind */
		g_policy->pixfmt = c->pixfmt;
	}
}

void diatom_env_set_game_info_ext(const struct retro_game_info_ext *ext)
{
	if (ext) g_ext = *ext;
	else memset(&g_ext, 0, sizeof g_ext);
	g_ext_on = ext != NULL;
}

void diatom_env_bind(diatom_core *c, diatom_policy *p, diatom_port_caps *caps)
{
	g_policy = p;
	g_caps   = caps;
	/* A new core asks for the motor itself, or does not */
	g_rumble_asked = false;
	/* Before set_environment, and for the same reason as the option table
	 * below: a core may hand over its disc tray from inside that call. */
	g_bound  = c;
	/* The last core's, and never this one's: a core that wants it hands it
	 * over again as it loads the game (mGBA does, in retro_load_game). */
	g_frame_status = NULL;

	/* Bind the option table BEFORE set_environment: a core declares its
	 * options from inside that call, and they must land in its own table. */
	diatom_options_bind(c);

	c->set_environment(env_cb);
	c->set_video_refresh(cb_video);
	c->set_audio_sample(cb_audio_sample);
	c->set_audio_sample_batch(cb_audio_batch);
	c->set_input_poll(cb_input_poll);
	c->set_input_state(cb_input_state);
}
