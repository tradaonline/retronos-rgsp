################################################################################
#
# retronos-rgsp-ui: Retronos/ZyperOS launcher UI + Diatom + cores for RG SP
#
################################################################################

RETRONOS_RGSP_UI_VERSION = local
RETRONOS_RGSP_UI_SITE = /zyperos
RETRONOS_RGSP_UI_SITE_METHOD = local
RETRONOS_RGSP_UI_DEPENDENCIES = sdl2 sdl2_image sdl2_ttf sqlite alsa-lib zlib xz ffmpeg mali-rgsp
RETRONOS_RGSP_UI_LICENSE = GPL-3.0-only
RETRONOS_RGSP_UI_REDISTRIBUTE = NO
RETRONOS_RGSP_UI_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS = \
	--filter=:-_.gitignore --exclude=/.claude --exclude=/AUDIOBOOKS --exclude=/plastron

RETRONOS_RGSP_UI_BUILD_DIR = build-rgsp-ui
RETRONOS_RGSP_VER = $(shell tr -d '[:space:]' < $(@D)/config/rgsp-version 2>/dev/null || echo 1.0.0)

define RETRONOS_RGSP_UI_BUILD_CMDS
	mkdir -p $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)
	printf '/* empty dev creds */\n#define SS_DEVID   ""\n#define SS_DEVPASS ""\n' \
		> $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/ss_creds.h
	printf '#include "device/profile.h"\nextern const device_profile device_profile_rgsp;\n' \
		> $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/rgsp_decl.h
	(cd $(@D) && python3 tools/i18n.py)
	$(TARGET_MAKE_ENV) $(TARGET_CC) \
		-DZYPEROS_VERSION='"$(RETRONOS_RGSP_VER)"' \
		-DZYPEROS_PROFILE=device_profile_rgsp \
		-DZYPEROS_DEVICE_ID='"rgsp"' \
		-O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-unused-parameter -std=gnu11 -D_GNU_SOURCE \
		-I$(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR) -I$(@D)/src -I$(STAGING_DIR)/usr/include/SDL2 \
		-include $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/rgsp_decl.h \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$(@D)/src/i18n_tables.c \
		$$(find $(@D)/src -maxdepth 1 -name '*.c' ! -name 'i18n_tables.c' | sort) \
		$$(find $(@D)/src/ds -maxdepth 1 -name '*.c' | sort) \
		$(@D)/src/device/rgsp.c \
		$(@D)/src/device/rgsp_profile.c \
		$(@D)/src/device/pixel2_coreopts.c \
		$(@D)/src/device/rgsp_coreopts.c \
		$(@D)/src/device/td_model.c \
		-o $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/zyperos.elf \
		-lSDL2 -lSDL2_image -lSDL2_ttf -lsqlite3 -lz -llzma -lasound -lpthread -lm
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-unused-parameter \
		-std=gnu11 -D_GNU_SOURCE -I$(STAGING_DIR)/usr/include -I$(@D)/src \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$$(find $(@D)/src/mp4d -maxdepth 1 -name '*.c' | sort) \
		-o $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/mp4d \
		-lavformat -lavcodec -lavfilter -lswscale -lswresample -lavutil -lasound -lpthread -lm
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-unused-parameter \
		-std=gnu11 -D_GNU_SOURCE -I$(STAGING_DIR)/usr/include -I$(@D)/src \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$$(find $(@D)/src/p2d -maxdepth 1 -name '*.c' | sort) \
		$(@D)/src/httpd.c $(@D)/src/captive.c \
		-o $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/p2d -lz
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a53 -Wall -Wextra -Werror \
		-std=gnu11 -D_GNU_SOURCE -I$(STAGING_DIR)/usr/include \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$(@D)/tools/rgsp-update.c \
		-o $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/zyperos-update \
		-lcurl -lcrypto
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a53 -Wall -Wextra -Werror \
		-std=gnu11 -D_GNU_SOURCE \
		$(@D)/tools/rgsp-fbmode.c \
		-o $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/rgsp-fbmode
	$(TARGET_MAKE_ENV) $(TARGET_CC) \
		-DZYPEROS_PROFILE=device_profile_rgsp \
		-DZYPEROS_DEVICE_ID='"rgsp"' \
		-O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-unused-parameter -std=gnu11 -D_GNU_SOURCE \
		-I$(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR) -I$(@D)/src -I$(@D)/diatom/src -I$(@D)/diatom/include \
		-I$(STAGING_DIR)/usr/include \
		-include $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/rgsp_decl.h \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$(@D)/tools/portkeys.c $(@D)/tools/pkkeys.c $(@D)/tools/pkset.c \
		$(@D)/src/audioout.c $(@D)/src/osdbar.c $(@D)/src/theme.c $(@D)/src/themefile.c \
		$(@D)/src/look.c $(@D)/src/clock.c $(@D)/src/sidelights.c \
		$(@D)/src/i18n.c $(@D)/src/i18n_tables.c $(@D)/src/heat.c $(@D)/src/powerhold.c \
		$(@D)/tools/pkssh.c $(@D)/src/sshlink.c $(@D)/src/rmtree.c $(@D)/src/mdns.c \
		$(@D)/src/panelgamma.c $(@D)/src/battempty.c $(@D)/tools/pkhot.c \
		$(@D)/diatom/src/chord.c $(@D)/tools/pkkbd.c $(@D)/src/idle.c \
		$(@D)/src/p8draw.c $(@D)/src/dmodefit.c $(@D)/src/p8fx.c $(@D)/src/p8fx_step.c \
		$(@D)/tools/pkover.c $(@D)/src/hud.c $(@D)/src/hudmenu.c $(@D)/src/status.c \
		$(@D)/tools/pkshot.c $(@D)/tools/pkvpad.c $(@D)/tools/pkfeel.c $(@D)/tools/pkshutter.c \
		$(@D)/src/uisound.c $(@D)/src/pcm_out.c $(@D)/src/menukeys.c $(@D)/src/hotkeys.c \
		$(@D)/src/thermal.c $(@D)/tools/pkdev.c $(@D)/tools/pkdev_rgsp.c \
		$(@D)/tools/pkfb.c $(@D)/tools/pkdisp.c \
		$(@D)/src/device/rgsp_profile.c $(@D)/src/device/rgsp_coreopts.c \
		-o $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/portkeys \
		-lsqlite3 -lz -lasound -lpthread -lm
	$(TARGET_MAKE_ENV) $(TARGET_CC) -shared -fPIC -fvisibility=hidden -O2 -mcpu=cortex-a53 \
		-Wall -Wextra -Wno-unused-parameter -std=gnu11 -D_GNU_SOURCE \
		-I$(@D)/src -I$(@D)/diatom/include -I$(@D)/diatom/src \
		-I$(STAGING_DIR)/usr/include/SDL2 -I$(STAGING_DIR)/usr/include \
		$(@D)/src/p8fx/shim.c $(@D)/src/p8fx.c $(@D)/diatom/src/scale.c $(@D)/diatom/src/border.c \
		-o $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/p8fx.so -ldl
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/diatom PORT=rgsp CC="$(TARGET_CC) -mcpu=cortex-a53"
endef

define RETRONOS_RGSP_UI_INSTALL_TARGET_CMDS
	P=$(TARGET_DIR)/usr/share/retronos/ZyperOS; \
	rm -rf "$$P/res/loading" "$$P/zyper.png"; \
	mkdir -p "$$P/system-icons" "$$P/cores" "$$P/res/bgm" "$$P/res/tour" "$$P/res/shaderdemo/720x480" "$$P/res/web"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/zyperos.elf "$$P/zyperos.elf"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/mp4d "$$P/mp4d"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/p2d "$$P/p2d"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/zyperos-update "$$P/zyperos-update"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/portkeys "$$P/portkeys"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/rgsp-fbmode "$(TARGET_DIR)/usr/sbin/rgsp-fbmode"; \
	printf '%s\n' "$(RETRONOS_RGSP_VER)" > "$$P/VERSION"; \
	mkdir -p "$(TARGET_DIR)/etc/zyperos"; \
	printf 'version %s\nupdate %s\ndevice rgsp\nhas hostapd usbdrive\n' "$(RETRONOS_RGSP_VER)" "$(RETRONOS_RGSP_VER)" > "$(TARGET_DIR)/etc/zyperos/system"; \
	$(INSTALL) -m 0755 $(@D)/diatom/build/rgsp/diatom "$$P/diatom"; \
	$(INSTALL) -m 0644 $(@D)/sd/zyperos/bt-alsa.sh "$$P/bt-alsa.sh"; \
	cp /zyperos-vendor/cores/*_libretro.so "$$P/cores/"; \
	if [ -d /zyperos-vendor/ppsspp ]; then mkdir -p "$$P/ppsspp" && cp -R /zyperos-vendor/ppsspp/* "$$P/ppsspp/"; fi; \
	cp $(@D)/config/systems.cfg "$$P/"; \
	cp $(@D)/config/coreopts-show.cfg "$$P/coreopts-show.cfg"; \
	cp $(@D)/res/system-icons/*.png "$$P/system-icons/"; \
	cp $(@D)/res/fonts/menu.ttf $(@D)/res/fonts/title.ttf \
	   $(@D)/res/fonts/zh-menu.otf $(@D)/res/fonts/zh-title.otf \
	   $(@D)/res/fonts/ja-menu.otf $(@D)/res/fonts/ja-title.otf \
	   $(@D)/res/fonts/hand.ttf "$$P/"; \
	cp $(@D)/res/singles.png $(@D)/res/ssl/cacert.pem "$$P/"; \
	for v in $(@D)/res/sounds/*/; do \
		bn=$$(basename "$$v"); \
		mkdir -p "$$P/res/sounds/$$bn"; \
		cp "$$v"*.wav "$$P/res/sounds/$$bn/"; \
	done; \
	cp $(@D)/res/bgm/*.mp3 "$$P/res/bgm/"; \
	cp $(@D)/res/tour/*.png "$$P/res/tour/"; \
	cp $(@D)/res/shaderdemo/640x480/*.png "$$P/res/shaderdemo/720x480/"; \
	mkdir -p "$$P/res/shaders" && cp $(@D)/res/shaders/*.glsl "$$P/res/shaders/" || exit 1; \
	cp -R $(@D)/res/web/* "$$P/res/web/" && \
	rm -f "$$P/res/web/icon.svg" "$$P/res/web/mark"*.svg "$$P/res/web/zyper"*.svg; \
	mkdir -p "$$P/pico8/bin"; \
	$(INSTALL) -m 0755 $(@D)/sd/zyperos/PICO-8.sh "$$P/pico8/PICO-8.sh"; \
	$(INSTALL) -m 0755 $(@D)/sd/zyperos/PICO-8-wget.sh "$$P/pico8/bin/wget"; \
	$(INSTALL) -m 0644 $(@D)/res/pico8/cover-light.png $(@D)/res/pico8/cover-dark.png $(@D)/res/pico8/icon.png "$$P/pico8/"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_RGSP_UI_BUILD_DIR)/p8fx.so "$$P/pico8/p8fx.so"; \
	mkdir -p "$$P/portmaster"; \
	$(INSTALL) -m 0644 $(@D)/res/portmaster/control.txt $(@D)/res/portmaster/libgl_ZyperOS.txt \
		$(@D)/res/portmaster/mod_ZyperOS.txt $(@D)/res/portmaster/cover-dark.png \
		$(@D)/res/portmaster/cover-light.png $(@D)/res/portmaster/icon.png "$$P/portmaster/"; \
	$(INSTALL) -m 0755 $(@D)/res/portmaster/pm-install.py "$$P/portmaster/pm-install.py"; \
	$(INSTALL) -m 0644 $(@D)/sd/rgsp/portmaster.txt "$$P/portmaster/device.txt"
endef

$(eval $(generic-package))
