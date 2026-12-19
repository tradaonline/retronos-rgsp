/* SPDX-License-Identifier: GPL-3.0-only */
/* See macfiles.h. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "macfiles.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

/* An empty file named `name` in `dir`, made new: true when this made it */
static bool make_new(int dir, const char *name)
{
	int fd = openat(dir, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);

	if (fd < 0) return false;
	close(fd);
	return true;
}

int macfiles_mark(int root)
{
	struct stat st;
	struct statvfs sv;
	int made = 0, dir;

	if (root < 0 || fstat(root, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
	if (fstatvfs(root, &sv) == 0 && (sv.f_flag & ST_RDONLY)) return 0;
	if (make_new(root, MACFILES_NEVER_INDEX)) made++;
	/* .fseventsd is a folder; a link by that name is not followed, and
	 * anything else there is not this folder */
	if (mkdirat(root, MACFILES_FSEVENTS, 0755) != 0 && errno != EEXIST) return made;
	dir = openat(root, MACFILES_FSEVENTS, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (dir < 0) return made;
	if (make_new(dir, MACFILES_NO_LOG)) made++;
	close(dir);
	return made;
}
