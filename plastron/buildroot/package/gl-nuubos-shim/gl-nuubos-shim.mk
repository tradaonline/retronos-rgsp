################################################################################
#
# gl-nuubos-shim
#
################################################################################

# Desktop GL -> GLES thin shim for PortMaster ports, ported from nuubOS
# (https://github.com/nuubos/nuubOS, beacon branch, PR #57 by buffgwen).
GL_NUUBOS_SHIM_VERSION = 0.1.1
GL_NUUBOS_SHIM_SITE = $(BR2_EXTERNAL_PX2_PATH)/package/gl-nuubos-shim/src
GL_NUUBOS_SHIM_SITE_METHOD = local
GL_NUUBOS_SHIM_LICENSE = GPL-3.0-or-later
GL_NUUBOS_SHIM_LICENSE_FILES = LICENSE
GL_NUUBOS_SHIM_DEPENDENCIES = libegl libgles

define GL_NUUBOS_SHIM_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -shared -fPIC \
		-std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Wno-unused-parameter \
		-fvisibility=hidden $(@D)/nuubos_gl_shim.c \
		-o $(@D)/libgl_nuubos_shim.so -ldl -lpthread -lm
	printf '/* libGL wrapper: dependencies only */\n' > $(@D)/libgl_wrap.c
	for so in libGL.so.1 libGLX.so.0 libOpenGL.so.0; do \
		$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -shared -fPIC \
			$(@D)/libgl_wrap.c -o $(@D)/$$so -Wl,-soname,$$so \
			-Wl,--no-as-needed -L$(@D) -l:libgl_nuubos_shim.so -lGLESv2 -lEGL \
			|| exit 1; \
	done
endef

define GL_NUUBOS_SHIM_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/libgl_nuubos_shim.so \
		$(TARGET_DIR)/usr/lib/libgl_nuubos_shim.so
	for so in libGL.so.1 libGLX.so.0 libOpenGL.so.0; do \
		rm -f $(TARGET_DIR)/usr/lib/$$so; \
		$(INSTALL) -D -m 0755 $(@D)/$$so $(TARGET_DIR)/usr/lib/$$so || exit 1; \
	done
endef

$(eval $(generic-package))
