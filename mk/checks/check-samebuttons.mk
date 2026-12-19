CHECKS += check-samebuttons
#| Same Buttons end to end (DESIGN.md 11.43): the real launcher in desk mode's dummy window with
#| Diatom's desktop build and its stub core as the SNES's, as every handheld desk mode runs (the
#| Pixel 2, the Brick, the R36S). An SNES game's Game tab has the Player 2 row; Right and Left on it
#| turn Same Buttons on and off at once (Diatom puts port 1 on port 0); A opens the one page on the
#| one in force, Left and Right go along Off and Same Buttons (no phone there), A takes one, B goes
#| back to the row; Continue says Player 2 over Same Buttons (and over Off) in the pop-up; and the
#| game started again has it off (this play only)

# Same Buttons end to end (tools/samebuttons-check.py): Diatom and its stub
# built first. Skipped without SDL2.
check-samebuttons: native
	@if pkg-config --exists sdl2 2>/dev/null; then \
		$(MAKE) --no-print-directory -C diatom $(NATIVE_J) all stub >/dev/null && \
		python3 tools/samebuttons-check.py; \
	else echo "check-samebuttons: skipped, no SDL2"; fi
