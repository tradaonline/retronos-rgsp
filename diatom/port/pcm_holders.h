/* Whether a process other than `self` holds a file open on the character
 * device `rdev`, by its file descriptors as the kernel lists them under
 * `proc` (/proc/<pid>/fd/<n>, each a link to what it holds). One pass, at
 * the moment of asking: the kernel's own word on who has the device, not a
 * guess from timing. -1 when `proc` cannot be read.
 *
 * port/rgsp.c asks it of the codec's PCM node when a session finds the
 * stream it holds running or run dry: with nobody else holding the node,
 * whoever played into it died before it let go (see codec_start). Header
 * only, for the host's check (test/pcmholders_test.c). */
#ifndef DIATOM_PCM_HOLDERS_H
#define DIATOM_PCM_HOLDERS_H

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>

static int pcm_holders_other(const char *proc, dev_t rdev, pid_t self)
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

		if (*end || pid <= 0 || (pid_t)pid == self) continue;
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

#endif
