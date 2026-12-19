CHECKS += check-macfiles
#| The files a Mac leaves on a card (src/macfiles.h): every name macOS writes on a card it mounts
#| (AppleDouble ._ twins, .DS_Store, Spotlight's index, fseventsd's log, its trash, a volume's icon
#| and settings, a Mac zip's __MACOSX), in any case, is a Mac's and hidden from every listing, and
#| none of a game's or ZyperOS's own dot folders is; and the marks that keep a Mac from writing its
#| index and log on a card ZyperOS uses (.metadata_never_index and .fseventsd/no_log at its top):
#| made where they are not, a mark there kept as it is, a Mac's log kept, a link by either name
#| never followed

check-macfiles: build-native/macfiles-check
	@./build-native/macfiles-check

build-native/macfiles-check: tools/macfiles-check.c src/macfiles.c src/macfiles.h FORCE
	@mkdir -p build-native
	$(CC) -std=gnu11 -Wall -Wextra -Werror -D_GNU_SOURCE -O1 -g $(MEDIA_SAN) \
	      -o $@ tools/macfiles-check.c src/macfiles.c
