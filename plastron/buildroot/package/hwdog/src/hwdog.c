/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * hwdog: pets the PX30's hardware watchdog, so a handheld that stops is
 * reset rather than left frozen with its backlight on.
 *
 * The chain, from power on (linux-px2.config, boot-prelude.cmd): U-Boot
 * starts the watchdog; the kernel pets it from its driver's probe until
 * something opens /dev/watchdog, for watchdog.open_timeout=60 s at most;
 * this opens it at init's first step and pets it every PET_S from then on,
 * with a WATCHDOG_S timeout. A kernel that stops anywhere, before init or
 * after, stops the petting: the watchdog's first stage, an interrupt, panics
 * (the kernel's dw_wdt patch, linux-px2.config), and the panic restarts the
 * handheld through the RK817, which pstore's RAM and the card come back
 * from; crashlog reports it at the next start. The chip's own reset, one
 * stage later, is for a kernel that takes no interrupt.
 *
 * What it must never do is reset a handheld that is only busy. The false
 * reset plastron PR #115 feared was a petter late on a slow card under a
 * long copy: so this touches no file after it starts (its every page locked
 * in RAM, mlockall, so not even a page of its own code is read back from the
 * card), runs at a real-time priority (SCHED_FIFO) above anything the copy
 * or a game runs, and has 50 s to spare at each pet.
 *
 * And the launcher, where it says it is alive: ZyperOS's launcher writes a
 * heartbeat into BEAT (a count, in RAM) while its main loop comes round or
 * holds a long task on purpose (ZyperOS's src/wdog.h), and its launch.sh
 * takes the file away once the launcher has ended. A launcher that stops
 * in its loop is its own watchdog's first, which restarts the handheld at
 * 120 s. One stuck in the kernel with every thread of it (a wait on the
 * GPU, its way out) was nobody's: the screen stayed as it was, and the
 * kernel's log went with the power when POWER was held. So a heartbeat
 * unchanged for BEAT_S: the blocked tasks into the kernel's log (sysrq w),
 * and no more petting, so the watchdog's first stage panics within
 * WATCHDOG_S and pstore keeps the whole log for crashlog (a W). That is a
 * record of the fault and a restart, not a cure. No file is no launcher on
 * purpose (a port, USB Drive, a power-off, a start before the launcher's
 * loop, a launcher from before the heartbeat): petted as before. Reading
 * it touches no card: /run is RAM.
 *
 *   hwdog -b   from init's first sysinit line: in the background at once
 *   hwdog      from a respawn line: waits for the device while another
 *              hwdog has it (EBUSY), and takes over if that one goes
 *
 * A shutdown's TERM stops the watchdog (the magic close: no NOWAYOUT), as a
 * shutdown waits on the card for as long as it takes. No /dev/watchdog (an
 * older kernel, QEMU): it says so once and does nothing more, and its
 * respawn copy waits for good rather than respawning.
 *
 * A test of the chain, zytest on the kernel's line (U-Boot's boot.scr takes
 * it from /zytest.txt on the boot partition, once, and empties the file):
 *   zytest=hang    init held at this step for good, the device never
 *                  opened: the kernel stops petting at open_timeout, and
 *                  the chip resets about 60 s into the start
 *   zytest=stall   armed and never petted: a reset about 60 s after
 */
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <fcntl.h>
#include <linux/watchdog.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define DEVICE     "/dev/watchdog"
#define KMSG       "/dev/kmsg"
#define BEAT       "/run/zyperos-heartbeat"     /* ZyperOS's WDOG_BEAT */
#define SYSRQ      "/proc/sysrq-trigger"
#define WATCHDOG_S 60
#define PET_S      10
#define BEAT_S     150       /* past the launcher's own restart, 120 s */
#define WAIT_S     5         /* between two tries while another hwdog has it */
#define RT_PRIO    10

static volatile sig_atomic_t g_stop;
/* ZyperOS's tools/hwdog-check.sh: a file for the device, the kernel's log,
 * the heartbeat and sysrq, and shorter times, from the environment, in a
 * build for it only */
static const char *g_device = DEVICE, *g_kmsg = KMSG, *g_beat = BEAT, *g_sysrq = SYSRQ;
static unsigned g_pet_s = PET_S, g_beat_s = BEAT_S;

static void on_term(int sig)
{
	(void)sig;
	g_stop = 1;
}

/* One line in the kernel's log, which pstore keeps across a reset */
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
	char line[256];
	va_list ap;
	int n, fd;

	n = snprintf(line, sizeof line, "<13>hwdog: ");
	va_start(ap, fmt);
	n += vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
	line[n++] = '\n';
	if ((fd = open(g_kmsg, O_WRONLY | O_APPEND | O_CLOEXEC)) >= 0) {
		if (write(fd, line, (size_t)n) < 0) { /* nowhere else to say it */ }
		close(fd);
	}
}

static void nap(unsigned s)
{
	struct timespec t = { (time_t)s, 0 };

	while (!g_stop && nanosleep(&t, &t) < 0 && errno == EINTR) { }
}

static void forever(void)
{
	for (;;) pause();
}

static unsigned mono_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (unsigned)t.tv_sec;
}

/* The launcher's heartbeat: its file's start in `v`, or false for no file */
static bool beat_read(char *v, size_t size)
{
	int fd = open(g_beat, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0) return false;
	n = read(fd, v, size - 1);
	close(fd);
	v[n > 0 ? n : 0] = '\0';
	return true;
}

/* Whether the launcher's heartbeat has stood still for g_beat_s, looked at
 * once a pet. A new file, or a file again after none, starts the count. */
static bool beat_stopped(void)
{
	static char last[32];
	static bool watching, said;
	static unsigned since;
	char v[32];
	unsigned now = mono_s();

	if (!beat_read(v, sizeof v)) {
		watching = false;
		return false;
	}
	if (!watching || strcmp(v, last)) {
		if (!said) say("watching the launcher's heartbeat, %s: %u s unchanged is a stuck launcher", g_beat, g_beat_s);
		said = true;
		watching = true;
		snprintf(last, sizeof last, "%s", v);
		since = now;
		return false;
	}
	return now - since >= g_beat_s;
}

static void sysrq(char what)
{
	int fd = open(g_sysrq, O_WRONLY | O_CLOEXEC);

	if (fd < 0) return;
	if (write(fd, &what, 1) < 0) { /* the panic still comes */ }
	close(fd);
}

int main(int argc, char **argv)
{
	const char *test = getenv("zytest");
	bool background = argc > 1 && !strcmp(argv[1], "-b");
	struct sigaction sa;
	struct sched_param sp = { .sched_priority = RT_PRIO };
	int fd, timeout = WATCHDOG_S;
	bool waited = false;

#ifdef HWDOG_CHECK
	if (getenv("HWDOG_DEVICE")) g_device = getenv("HWDOG_DEVICE");
	if (getenv("HWDOG_KMSG")) g_kmsg = getenv("HWDOG_KMSG");
	if (getenv("HWDOG_BEAT")) g_beat = getenv("HWDOG_BEAT");
	if (getenv("HWDOG_SYSRQ")) g_sysrq = getenv("HWDOG_SYSRQ");
	if (getenv("HWDOG_PET_S")) g_pet_s = (unsigned)atoi(getenv("HWDOG_PET_S"));
	if (getenv("HWDOG_BEAT_S")) g_beat_s = (unsigned)atoi(getenv("HWDOG_BEAT_S"));
#endif

	if (background && test && !strncmp(test, "hang", 4)) {
		say("zytest=hang: init held here, %s never opened: the kernel pets it until "
		    "watchdog.open_timeout, then the chip resets (a test)", g_device);
		forever();
	}
	if (background) {
		pid_t pid = fork();

		if (pid < 0) return 1;
		if (pid > 0) return 0;               /* init goes on at once */
		setsid();
	}
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_term;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	signal(SIGHUP, SIG_IGN);
	/* Nothing of this read from the card again, and first in line for the CPU */
	if (mlockall(MCL_CURRENT | MCL_FUTURE)) say("mlockall failed (%s): going on", strerror(errno));
	if (sched_setscheduler(0, SCHED_FIFO, &sp)) say("no real-time priority (%s): going on", strerror(errno));

	for (;;) {
		if ((fd = open(g_device, O_WRONLY | O_CLOEXEC)) >= 0) break;
		if (errno == EBUSY) {                /* the other hwdog has it */
			waited = true;
			nap(WAIT_S);
			if (g_stop) return 0;
			continue;
		}
		if (background) {
			say("no %s (%s): nothing to pet", g_device, strerror(errno));
			return 0;
		}
		forever();                           /* respawned: wait for good, quietly */
	}
	if (ioctl(fd, WDIOC_SETTIMEOUT, &timeout) < 0) {
		say("the timeout not set (%s)", strerror(errno));
		timeout = 0;
		ioctl(fd, WDIOC_GETTIMEOUT, &timeout);
	}
	/* Keep at least 3 pets per hardware window (e.g. Allwinner sunxi_wdt maxes at 16 s). */
	if (timeout > 0 && g_pet_s > (unsigned)(timeout / 3))
		g_pet_s = timeout >= 3 ? (unsigned)(timeout / 3) : 1;
	say("%s armed%s: %d s, petted every %u s", g_device, waited ? ", taken over" : "", timeout, g_pet_s);
	if (test && !strncmp(test, "stall", 5)) {
		say("zytest=stall: never petted from here: the chip resets in %d s (a test)", timeout);
		forever();
	}
	while (!g_stop) {
		if (beat_stopped()) {
			say("the launcher's heartbeat has not changed for %u s: its blocked tasks below (sysrq w), "
			    "and %s no longer petted, so its first stage panics within %d s and pstore keeps this",
			    g_beat_s, g_device, timeout);
			sysrq('w');
			/* For good: a shutdown's TERM no longer stops it, and the
			 * respawned hwdog never gets the device */
			forever();
		}
		ioctl(fd, WDIOC_KEEPALIVE, 0);
		nap(g_pet_s);
	}
	/* A shutdown: stopped, so its wait on the card is never cut short */
	if (write(fd, "V", 1) != 1) say("the magic close failed (%s)", strerror(errno));
	close(fd);
	say("stopped at the shutdown");
	return 0;
}
