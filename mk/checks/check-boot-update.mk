CHECKS += check-boot-update
#| The RG SP's boot image over Wi-Fi (plastron's `rgsp-boot-update`, run by rgsp-ui-start): against a
#| 64 MiB file for p4, a card folder and a made-up sysfs, with plastron/out/rgsp-boot.img when it was
#| built and a made-up Android v2 image when not. A file with no SHA-256, the wrong one, not ANDROID!,
#| or shorter than its header says is set aside and p4 untouched; another partition than "boot" is
#| skipped; a low battery with no charger waits; a write cut short keeps the file and the next run
#| writes it, reads it back and removes it, touching nothing past the image; p4 already holding it
#| writes nothing.

check-boot-update:
	@sh tools/boot-update-check.sh
