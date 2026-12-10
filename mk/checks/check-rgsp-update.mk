CHECKS += check-rgsp-update
#| MENU > System Update's client on the RG SP (tools/rgsp-update.c, installed as zyperos-update),
#| built for this computer against a local server standing in for the GitHub release: the same
#| version is up to date; a SHA-256 that is not the manifest's stages nothing; a newer version is
#| offered, a download cut short resumes from where it stopped, and the system is staged with its
#| .sha256 beside it for the initramfs; rollback takes the staged files away. Needs libcurl and
#| OpenSSL's headers.

check-rgsp-update:
	@sh tools/rgsp-update-check.sh
