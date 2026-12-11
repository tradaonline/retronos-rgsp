/* Whether a process other than `self` and `also` (0: none) holds a file open
 * on the character device `rdev`, by its file descriptors as the kernel lists them under
 * `proc` (/proc/<pid>/fd/<n>, each a link to what it holds). One pass, at
 * the moment of asking: the kernel's own word on who has the device, not a
 * guess from timing. -1 when `proc` cannot be read.
 *
 * port/rgsp.c asks it of the codec's PCM node when a session finds the
 * stream it holds running or run dry: with nobody else holding the node,
 * whoever played into it died before it let go (see codec_start). The
 * launcher asks it too when it joins the codec and finds the same
 * (src/pcm_out.c), Diatom's bare hold of the node being `also`. Header only,
 * for the host's check (test/pcmholders_test.c). */
#ifndef DIATOM_PCM_HOLDERS_H
#define DIATOM_PCM_HOLDERS_H

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>

static int pcm_holders_other(const char *proc, dev_t rdev, pid_t self, pid_t also)
{
	DIR *d = opendir(proc), *fds;
	struct dirent *p, *f;
	char path[320];
	struct stat st;
	int found = 0;

	if (!d) return -1;
	while (!found && (p = readdir(d))) {
		char *end;
		long pid = strtol(p->d_name, &end, 10);

		if (*end || pid <= 0 || (pid_t)pid == self || (also > 0 && (pid_t)pid == also))
			continue;
		snprintf(path, sizeof path, "%s/%ld/fd", proc, pid);
		if (!(fds = opendir(path))) continue;   /* gone, or not ours to read */
		while (!found && (f = readdir(fds))) {
			if (f->d_name[0] == '.') continue;
			snprintf(path, sizeof path, "%s/%ld/fd/%s", proc, pid, f->d_name);
			if (stat(path, &st) == 0 && S_ISCHR(st.st_mode) && st.st_rdev == rdev)
				found = 1;
		}
		closedir(fds);
	}
	closedir(d);
	return found;
}

/* An orphaned stream stopped and its hardware parameters freed, from any
 * descriptor on its substream: the kernel's own DROP and HW_FREE
 * (sound/core/pcm_native.c), which act on the stream whichever descriptor
 * set it up, where alsa-lib's refuse a handle it has not set up itself.
 * Defined here, not by <sound/asound.h>, whose types clash with alsa-lib's.
 * 0, or the failing call's -errno. */
#define PCM_HOLDERS_HW_FREE _IO('A', 0x12)
#define PCM_HOLDERS_DROP    _IO('A', 0x43)

static int pcm_holders_reset(int fd)
{
	if (ioctl(fd, PCM_HOLDERS_DROP) != 0 || ioctl(fd, PCM_HOLDERS_HW_FREE) != 0) return -errno;
	return 0;
}

#endif
