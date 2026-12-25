################################################################################
#
# retronos-tg5050-ui: Retronos/ZyperOS launcher UI for TG5050 Stage-2 bring-up
#
################################################################################

RETRONOS_TG5050_UI_VERSION = local
RETRONOS_TG5050_UI_SITE = /zyperos
RETRONOS_TG5050_UI_SITE_METHOD = local
RETRONOS_TG5050_UI_DEPENDENCIES = sdl2 sdl2_image sdl2_ttf sqlite alsa-lib zlib xz ffmpeg mali-tg5050 libcurl openssl
RETRONOS_TG5050_UI_LICENSE = GPL-3.0-only
RETRONOS_TG5050_UI_REDISTRIBUTE = NO
RETRONOS_TG5050_UI_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS = \
	--filter=:-_.gitignore --exclude=/.claude --exclude=/AUDIOBOOKS --exclude=/plastron

RETRONOS_TG5050_UI_BUILD_DIR = build-tg5050-ui
RETRONOS_TG5050_VER = $(shell tr -d '[:space:]' < $(@D)/config/tg5050-version 2>/dev/null || echo 1.0.1)

define RETRONOS_TG5050_UI_BUILD_CMDS
	mkdir -p $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)
	printf '/* empty dev creds */\n#define SS_DEVID   ""\n#define SS_DEVPASS ""\n' \
		> $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/ss_creds.h
	printf '#include "device/profile.h"\nextern const device_profile device_profile_tg5050;\n' \
		> $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/tg5050_decl.h
	(cd $(@D) && python3 tools/i18n.py)
	$(TARGET_MAKE_ENV) $(TARGET_CC) \
		-DZYPEROS_VERSION='"$(RETRONOS_TG5050_VER)"' \
		-DZYPEROS_PROFILE=device_profile_tg5050 \
		-DZYPEROS_DEVICE_ID='"tg5050"' \
		-O2 -mcpu=cortex-a55 -Wall -Wextra -Wno-unused-parameter -std=gnu11 -D_GNU_SOURCE \
		-I$(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR) -I$(@D)/src -I$(STAGING_DIR)/usr/include/SDL2 \
		-include $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/tg5050_decl.h \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$(@D)/src/i18n_tables.c \
		$$(find $(@D)/src -maxdepth 1 -name '*.c' ! -name 'i18n_tables.c' | sort) \
		$$(find $(@D)/src/ds -maxdepth 1 -name '*.c' | sort) \
		$(@D)/src/device/tg5050.c \
		$(@D)/src/device/tg5050_profile.c \
		$(@D)/src/device/td_model.c \
		$(@D)/src/device/smartpro_model.c \
		$(@D)/src/device/pixel2_coreopts.c \
		$(@D)/src/device/tg5050_coreopts.c \
		-o $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/zyperos.elf \
		-lSDL2 -lSDL2_image -lSDL2_ttf -lsqlite3 -lz -llzma -lasound -lpthread -lm
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a55 -Wall -Wextra -Wno-unused-parameter \
		-std=gnu11 -D_GNU_SOURCE -I$(STAGING_DIR)/usr/include -I$(@D)/src \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$$(find $(@D)/src/mp4d -maxdepth 1 -name '*.c' | sort) \
		-o $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/mp4d \
		-lavformat -lavcodec -lavfilter -lswscale -lswresample -lavutil -lasound -lpthread -lm
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a55 -Wall -Wextra -Werror \
		-std=gnu11 -D_GNU_SOURCE $(@D)/tools/tg5050-fand.c \
		-o $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/tg5050-fand
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a55 -Wall -Wextra -Werror \
		-std=gnu11 -D_GNU_SOURCE -I$(STAGING_DIR)/usr/include \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$(@D)/tools/tg5050-update.c \
		-o $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/zyperos-update \
		-lcurl -lcrypto
	$(TARGET_MAKE_ENV) $(TARGET_CC) -O2 -mcpu=cortex-a55 -Wall -Wextra -Wno-unused-parameter \
		-std=gnu11 -D_GNU_SOURCE -I$(STAGING_DIR)/usr/include -I$(@D)/src \
		-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib \
		$$(find $(@D)/src/p2d -maxdepth 1 -name '*.c' | sort) \
		$(@D)/src/httpd.c $(@D)/src/captive.c \
		-o $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/p2d -lz
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/diatom PORT=tg5050 CC="$(TARGET_CC) -mcpu=cortex-a55"
endef

define RETRONOS_TG5050_UI_INSTALL_TARGET_CMDS
	P=$(TARGET_DIR)/usr/share/retronos/ZyperOS; \
	mkdir -p "$$P/system-icons" "$$P/cores" "$$P/res/loading" "$$P/res/bgm" "$$P/res/tour" "$$P/res/shaderdemo/1280x720" "$$P/res/web"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/zyperos.elf "$$P/zyperos.elf"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/mp4d "$$P/mp4d"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/zyperos-update "$$P/zyperos-update"; \
	$(INSTALL) -m 0755 $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/p2d "$$P/p2d"; \
	printf '%s\n' "$(RETRONOS_TG5050_VER)" > "$$P/VERSION"; \
	mkdir -p "$(TARGET_DIR)/etc/zyperos"; \
	printf 'version %s\nupdate %s\ndevice tg5050\nhas hostapd\n' "$(RETRONOS_TG5050_VER)" "$(RETRONOS_TG5050_VER)" > "$(TARGET_DIR)/etc/zyperos/system"; \
	$(INSTALL) -D -m 0755 $(@D)/$(RETRONOS_TG5050_UI_BUILD_DIR)/tg5050-fand "$(TARGET_DIR)/usr/sbin/tg5050-fand"; \
	$(INSTALL) -m 0755 $(@D)/diatom/build/tg5050/diatom "$$P/diatom"; \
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
	cp $(@D)/res/singles.png $(@D)/res/zyper.png $(@D)/res/ssl/cacert.pem "$$P/"; \
	for v in $(@D)/res/sounds/*/; do \
		bn=$$(basename "$$v"); \
		mkdir -p "$$P/res/sounds/$$bn"; \
		cp "$$v"*.wav "$$P/res/sounds/$$bn/"; \
	done; \
	cp $(@D)/res/loading/zyper-*.png "$$P/res/loading/"; \
	cp $(@D)/res/bgm/*.mp3 "$$P/res/bgm/"; \
	cp $(@D)/res/tour/*.png "$$P/res/tour/"; \
	cp $(@D)/res/shaderdemo/1280x720/*.png "$$P/res/shaderdemo/1280x720/"; \
	mkdir -p "$$P/res/shaders" && cp $(@D)/res/shaders/*.glsl "$$P/res/shaders/" || exit 1; \
	cp -R $(@D)/res/web/* "$$P/res/web/"
endef

$(eval $(generic-package))
