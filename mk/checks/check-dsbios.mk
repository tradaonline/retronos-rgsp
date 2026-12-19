CHECKS += check-dsbios
#| a Nintendo DS game's resume by the BIOS it was made with (src/dsbios.h): the hash DSperate keeps
#| in a state read back from Diatom's file (packed with LZ4 or not, as diatom/src/statefile.c writes
#| it), the card's (the free BIOS with no dumps, the dumps' FNV-1a with both, none with one alone or
#| one of another size), and a resume made with other BIOS files refused; mk/dsperate-bios-check.sh
#| holds the same to a built core

check-dsbios: build-native/dsbios-check
	@./build-native/dsbios-check

build-native/dsbios-check: tools/dsbios-check.c src/dsbios.c src/dsbios.h diatom/src/statefile.c \
                           diatom/src/statefile.h diatom/vendor/lz4/lz4.c FORCE
	@mkdir -p build-native
	$(CC) -std=gnu11 -Wall -Wextra -Werror -O1 -g -Idiatom/vendor/lz4 \
	      -o $@ tools/dsbios-check.c src/dsbios.c diatom/src/statefile.c diatom/vendor/lz4/lz4.c
