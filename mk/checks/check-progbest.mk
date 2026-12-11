CHECKS += check-progbest
#| Achievement progress pop-ups only at a new best for the game (diatom/src/progbest.h,
#| tools/progbest-check.c): a count reset by the game says nothing until it passes its best.

check-progbest:
	@mkdir -p build-native
	@$(CC) -std=gnu11 -Wall -Wextra -Werror -o build-native/progbest-check tools/progbest-check.c
	@build-native/progbest-check
