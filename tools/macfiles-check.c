/* SPDX-License-Identifier: GPL-3.0-only */
/* make check-macfiles: the files a Mac leaves on a card (src/macfiles.h).
 *
 *   - macfile_name: every name macOS writes on a card it mounts (AppleDouble
 *     "._" twins, .DS_Store, Spotlight's index, fseventsd's log, the trash,
 *     a volume's icon and settings, a Mac zip's __MACOSX), in any case, and
 *     none of a game's, a folder's or ZyperOS's own dot folders (.media,
 *     .userdata, .dsperate, .cheevos);
 *   - card_hidden_name: those, and every dot name, ".", "..", "";
 *   - macfiles_mark on a card in a scratch folder: both marks made
 *     (.metadata_never_index, .fseventsd/no_log), then none again, a mark
 *     there kept as it is, a Mac's .fseventsd with its log kept and no_log
 *     added, a link named .fseventsd or .metadata_never_index never followed
 *     (nothing made where it points), and no folder: -1. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../src/macfiles.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;

static void ck(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	}
}

static char g_dir[512];

static void path(char *out, size_t n, const char *rel)
{
	snprintf(out, n, "%s/%s", g_dir, rel);
}

static bool there(const char *rel)
{
	char p[1024];
	struct stat st;

	path(p, sizeof p, rel);
	return lstat(p, &st) == 0;
}

static void put(const char *rel, const char *text)
{
	char p[1024];
	FILE *f;

	path(p, sizeof p, rel);
	if ((f = fopen(p, "w"))) {
		fputs(text, f);
		fclose(f);
	}
}

static bool holds(const char *rel, const char *text)
{
	char p[1024], got[64] = "";
	FILE *f;

	path(p, sizeof p, rel);
	if (!(f = fopen(p, "r"))) return false;
	if (!fgets(got, sizeof got, f)) got[0] = 0;
	fclose(f);
	return !strcmp(got, text);
}

static int mark_dir(const char *rel)
{
	char p[1024];
	int fd, made;

	path(p, sizeof p, rel);
	if ((fd = open(p, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0) return -2;
	made = macfiles_mark(fd);
	close(fd);
	return made;
}

static void names(void)
{
	static const char *const MAC[] = {
		"._Game (USA).gba", "._.DS_Store", "._", ".DS_Store", ".ds_store", ".Spotlight-V100", ".fseventsd",
		".Trashes", ".TemporaryItems", ".apdisk", ".VolumeIcon.icns", ".DocumentRevisions-V100",
		".com.apple.timemachine.donotpresent", ".metadata_never_index",
		".metadata_never_index_unless_rootfs", "__MACOSX", "__macosx",
	};
	static const char *const NOT[] = {
		"Game (USA).gba", ".media", ".userdata", ".dsperate", ".cheevos", ".zyperos", "Roms", "_bios.bin",
		"MACOSX", "__MACOSX2", ".Spotlight", ".DS_Storefront", "Trashes", "a._b",
	};
	char what[160];

	for (size_t i = 0; i < sizeof MAC / sizeof MAC[0]; i++) {
		snprintf(what, sizeof what, "\"%s\" is a Mac's, and hidden", MAC[i]);
		ck(macfile_name(MAC[i]) && card_hidden_name(MAC[i]), what);
	}
	for (size_t i = 0; i < sizeof NOT / sizeof NOT[0]; i++) {
		snprintf(what, sizeof what, "\"%s\" is not a Mac's", NOT[i]);
		ck(!macfile_name(NOT[i]), what);
	}
	ck(card_hidden_name(".media") && card_hidden_name(".userdata") && card_hidden_name(".") &&
	   card_hidden_name("..") && card_hidden_name("") && card_hidden_name(NULL),
	   "every dot name hidden from a listing, and no name");
	ck(!card_hidden_name("Game (USA).gba") && !card_hidden_name("Roms") && !card_hidden_name("_bios.bin") &&
	   !card_hidden_name("MACOSX"), "a game, a folder, a name with a dot inside: listed");
	ck(!macfile_name(NULL) && !macfile_name(""), "no name is no Mac's");
}

static void marks(void)
{
	char p[1024], q[1024];
	int fd;

	ck(mark_dir("card") == 2, "a card with neither: both marks made");
	ck(there("card/" MACFILES_NEVER_INDEX) && there("card/" MACFILES_FSEVENTS "/" MACFILES_NO_LOG),
	   "...at its top: .metadata_never_index and .fseventsd/no_log");
	ck(mark_dir("card") == 0, "again: nothing made, nothing changed");

	/* a mark there with something in it stays as it is */
	put("card/" MACFILES_NEVER_INDEX, "mine");
	path(p, sizeof p, "card/" MACFILES_FSEVENTS "/" MACFILES_NO_LOG);
	unlink(p);
	ck(mark_dir("card") == 1 && holds("card/" MACFILES_NEVER_INDEX, "mine"),
	   "a mark there kept as it is; only the missing one made");

	/* a Mac's .fseventsd, its log in it: kept, no_log added */
	path(p, sizeof p, "mac");
	mkdir(p, 0755);
	path(p, sizeof p, "mac/" MACFILES_FSEVENTS);
	mkdir(p, 0755);
	put("mac/" MACFILES_FSEVENTS "/fseventsd-uuid", "uuid");
	ck(mark_dir("mac") == 2 && holds("mac/" MACFILES_FSEVENTS "/fseventsd-uuid", "uuid") &&
	   there("mac/" MACFILES_FSEVENTS "/" MACFILES_NO_LOG), "a Mac's .fseventsd: its log kept, no_log added");

	/* links by both names, pointing off the card: never followed */
	path(p, sizeof p, "linked");
	mkdir(p, 0755);
	path(p, sizeof p, "elsewhere");
	mkdir(p, 0755);
	path(q, sizeof q, "linked/" MACFILES_FSEVENTS);
	ck(symlink(p, q) == 0, "a link named .fseventsd made");
	path(p, sizeof p, "elsewhere/never");
	path(q, sizeof q, "linked/" MACFILES_NEVER_INDEX);
	ck(symlink(p, q) == 0, "a link named .metadata_never_index made");
	ck(mark_dir("linked") == 0, "links by both names: nothing made");
	ck(!there("elsewhere/" MACFILES_NO_LOG) && !there("elsewhere/never"),
	   "...and nothing where they point: no link followed");

	/* no folder */
	put("file", "x");
	path(p, sizeof p, "file");
	fd = open(p, O_RDONLY | O_CLOEXEC);
	ck(macfiles_mark(fd) == -1 && macfiles_mark(-1) == -1, "a file or nothing: -1");
	if (fd >= 0) close(fd);
}

int main(void)
{
	char cmd[600];
	const char *tmp = getenv("TMPDIR");

	snprintf(g_dir, sizeof g_dir, "%s/zyperos-macfiles-XXXXXX", tmp && *tmp ? tmp : "/tmp");
	if (!mkdtemp(g_dir)) {
		perror("mkdtemp");
		return 1;
	}
	{
		char p[1024];

		path(p, sizeof p, "card");
		mkdir(p, 0755);
	}
	names();
	marks();
	snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
	if (system(cmd) != 0) printf("note: %s left behind\n", g_dir);
	printf("macfiles: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
