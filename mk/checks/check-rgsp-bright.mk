CHECKS += check-rgsp-bright
#| The RG SP's brightness rungs (src/device/rgsp_levels.h, tools/rgsp-bright-check.c): twelve,
#| each brighter than the last, none 0 (the screen off), 8 (about 3%) to 255.

check-rgsp-bright:
	@mkdir -p build-native
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -o build-native/rgsp-bright-check tools/rgsp-bright-check.c
	@build-native/rgsp-bright-check
