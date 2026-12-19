/* SPDX-License-Identifier: GPL-3.0-only */
/* The files a Mac leaves on a card it mounts, and the one rule every
 * listing of a card holds them to.
 *
 * macOS writes its own files on any FAT, exFAT or ext card it mounts: an
 * AppleDouble twin ("._Game.gba") beside each file a program gave extended
 * attributes, a .DS_Store in each folder Finder showed, and at the card's
 * top Spotlight's index (.Spotlight-V100), its file system event log
 * (.fseventsd), Finder's trash (.Trashes), its temporary folder
 * (.TemporaryItems), and a volume's own icon and settings (.VolumeIcon.icns,
 * .apdisk). A zip made on a Mac carries its twins in a __MACOSX folder,
 * which an unpacking on any other system makes a real folder. None of it is
 * a game, a song, a port or anything a person put there; on a damaged card
 * Spotlight's index can even sit on the clusters of a game's folder (my
 * R36S's stock card, 2026-12-17: a mount the kernel refused after a Mac
 * indexed it).
 *
 * card_hidden_name is what a listing of a card never shows as content: a
 * dot name (every system's hidden file, and every name a Mac writes but
 * one) and __MACOSX. Every listing of games, ports, songs, videos, covers
 * and downloads holds its names to it. macfile_name is the Mac's alone:
 * for the places where ZyperOS's own dot folders are content (Storage's
 * sizes, where .media is art and .userdata saves; File Transfer with hidden
 * files shown), a Mac's files are still nothing. No SDL, no other file: a
 * header, so a small check links nothing more. */
#ifndef ZYPEROS_MACFILES_H
#define ZYPEROS_MACFILES_H

#include <stdbool.h>
#include <strings.h>

/* Spotlight's mark at a card's top: a volume that has it is never indexed */
#define MACFILES_NEVER_INDEX ".metadata_never_index"
/* fseventsd's folder at a card's top, and the mark in it that turns its log
 * off for that volume (Apple's File System Events Programming Guide) */
#define MACFILES_FSEVENTS    ".fseventsd"
#define MACFILES_NO_LOG      "no_log"

/* A name a Mac writes on a card it mounts, in any case (FAT and exFAT keep
 * the case written, and match without it): its AppleDouble twins, and its
 * folders and files at the top of a volume */
static inline bool macfile_name(const char *name)
{
	static const char *const MAC[] = {
		".DS_Store", ".Spotlight-V100", MACFILES_FSEVENTS, ".Trashes", ".TemporaryItems",
		".apdisk", ".VolumeIcon.icns", ".DocumentRevisions-V100",
		".com.apple.timemachine.donotpresent", MACFILES_NEVER_INDEX,
		".metadata_never_index_unless_rootfs", "__MACOSX",
	};

	if (!name || !*name) return false;
	if (name[0] == '.' && name[1] == '_') return true;
	for (unsigned i = 0; i < sizeof MAC / sizeof MAC[0]; i++)
		if (!strcasecmp(name, MAC[i])) return true;
	return false;
}

/* What a listing of a card never shows as content: ".", "..", any other
 * dot name, and the Mac's (__MACOSX is its one name without a dot) */
static inline bool card_hidden_name(const char *name)
{
	return !name || !*name || name[0] == '.' || macfile_name(name);
}

/* The two marks that keep a Mac from writing its index and its event log on
 * a card, made at the card's top (`root`, an open folder) where they are
 * not: .metadata_never_index and .fseventsd/no_log, each made new, a link
 * or anything else under either name left as it is and never followed.
 * Nothing on a card mounted read-only. How many it made (0, 1 or 2), -1 when
 * `root` is no folder. Only on a card ZyperOS uses: the system card, and a
 * second card whose games are in the library (DESIGN.md 11.77); never a
 * card kept for another system. */
int macfiles_mark(int root);

#endif
