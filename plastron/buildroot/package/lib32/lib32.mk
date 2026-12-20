################################################################################
#
# lib32: the 32-bit ARM libraries, from the build of FLAVOR=lib32
# (reused from upstream ZyperOS package/lib32/lib32.mk)
#
################################################################################

LIB32_SOURCE =
LIB32_LICENSE = the 32-bit build's packages' (its legal-info)

LIB32_WORLD = $(BASE_DIR)-lib32/target

LIB32_BIN_ARCH_EXCLUDE = /usr/lib32

define LIB32_INSTALL_TARGET_CMDS
	@test -x $(LIB32_WORLD)/lib/ld-linux-armhf.so.3 || { \
		echo "lib32: no 32-bit libraries in $(LIB32_WORLD): scripts/build.sh builds them first (FLAVOR=lib32)" >&2; \
		exit 1; }
	rm -rf $(TARGET_DIR)/usr/lib32
	mkdir -p $(TARGET_DIR)/usr/lib32
	$(INSTALL) -m 0755 $(LIB32_WORLD)/lib/ld-linux-armhf.so.3 $(TARGET_DIR)/usr/lib32/
	ln -sf ../usr/lib32/ld-linux-armhf.so.3 $(TARGET_DIR)/lib/ld-linux-armhf.so.3
	for d in lib usr/lib; do \
		find $(LIB32_WORLD)/$$d -maxdepth 1 \( -name '*.so' -o -name '*.so.*' \) \
			! -name ld-linux-armhf.so.3 ! -name '*-gdb.py' \
			-exec cp -a {} $(TARGET_DIR)/usr/lib32/ \; || exit 1; \
	done
	for sub in gbm ladspa pulseaudio; do \
		if [ -d $(LIB32_WORLD)/usr/lib/$$sub ]; then \
			cp -a $(LIB32_WORLD)/usr/lib/$$sub $(TARGET_DIR)/usr/lib32/ || exit 1; \
		fi; \
	done
	find $(TARGET_DIR)/usr/lib32 -type l | while read -r l; do \
		[ -e "$$l" ] && continue; \
		t=$$(basename "$$(readlink "$$l")"); \
		if [ -e "$$(dirname "$$l")/$$t" ]; then ln -sf "$$t" "$$l"; \
		else echo "lib32: $$l points nowhere ($$(readlink "$$l"))" >&2; exit 1; fi; \
	done
	$(LIB32_THEORA_LINK)
endef

define LIB32_THEORA_LINK
	if [ -e $(TARGET_DIR)/usr/lib32/libtheoradec.so.2 ]; then \
		ln -sf libtheoradec.so.2 $(TARGET_DIR)/usr/lib32/libtheoradec.so.1; \
	fi
endef

$(eval $(generic-package))
