/* port/pcm_holders.h over a /proc made here: links to /dev/null stand for
 * the codec's PCM node, /dev/zero for another device, and a pid that is
 * the asker's own does not count. */
#include "../port/pcm_holders.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failed;

static void ck(int ok, const char *what)
{
	printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) failed++;
}

static void link_fd(const char *root, int pid, int fd, const char *to)
{
	char path[256];

	snprintf(path, sizeof path, "%s/%d", root, pid);
	mkdir(path, 0700);
	snprintf(path, sizeof path, "%s/%d/fd", root, pid);
	mkdir(path, 0700);
	snprintf(path, sizeof path, "%s/%d/fd/%d", root, pid, fd);
	if (symlink(to, path) != 0) { perror(path); exit(1); }
}

int main(void)
{
	char root[] = "/tmp/pcmholders-XXXXXX";
	struct stat null_st;

	if (!mkdtemp(root) || stat("/dev/null", &null_st) != 0) { perror("setup"); return 1; }
	printf("pcmholders: who else holds the codec's node\n");

	ck(pcm_holders_other(root, null_st.st_rdev, 100, 0) == 0, "an empty /proc: nobody");
	link_fd(root, 100, 3, "/dev/null");
	ck(pcm_holders_other(root, null_st.st_rdev, 100, 0) == 0, "the asker's own handle does not count");
	link_fd(root, 200, 4, "/dev/zero");
	link_fd(root, 200, 5, "/nonexistent");
	ck(pcm_holders_other(root, null_st.st_rdev, 100, 0) == 0, "another device, or a dangling link: nobody");
	link_fd(root, 300, 7, "/dev/null");
	ck(pcm_holders_other(root, null_st.st_rdev, 100, 0) == 1, "another process on the node: held");
	/* The launcher's question: itself (100) and Diatom's bare hold (300)
	 * do not count, a third holder does */
	ck(pcm_holders_other(root, null_st.st_rdev, 100, 300) == 0,
	   "the asker and the one named beside it: nobody else");
	ck(pcm_holders_other(root, null_st.st_rdev, 300, 100) == 0, "either way round");
	link_fd(root, 400, 9, "/dev/null");
	ck(pcm_holders_other(root, null_st.st_rdev, 100, 300) == 1, "a third process on the node: held");
	ck(pcm_holders_other(root, null_st.st_rdev, 100, 0) == 1, "nobody named beside the asker: both count");
	ck(pcm_holders_other("/nonexistent-proc", null_st.st_rdev, 100, 0) == -1, "an unreadable /proc says so");
	{
		char cmd[300];
		snprintf(cmd, sizeof cmd, "rm -rf %s", root);
		if (system(cmd) != 0) fprintf(stderr, "could not remove %s\n", root);
	}
	if (failed) { printf("pcmholders: %d FAILED\n", failed); return 1; }
	printf("ok: an orphaned stream is told from a held one\n");
	return 0;
}
