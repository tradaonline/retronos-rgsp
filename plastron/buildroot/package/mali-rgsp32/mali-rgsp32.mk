################################################################################
#
# mali-rgsp32: 32-bit armhf Mali-G31 MP2 (Bifrost r20p0-01rel0, fbdev/EGL/GLES2)
#
################################################################################

MALI_RGSP32_VERSION = r20p0-01rel0
MALI_RGSP32_SITE = /rgsp-blobs
MALI_RGSP32_SITE_METHOD = local
MALI_RGSP32_LICENSE = PROPRIETARY
MALI_RGSP32_REDISTRIBUTE = NO
MALI_RGSP32_INSTALL_STAGING = YES
MALI_RGSP32_PROVIDES = libegl libgles

define MALI_RGSP32_INSTALL_LIBS
	$(INSTALL) -D -m 0755 $(@D)/lib32/libmali.so $(1)/usr/lib/libmali.so
	ln -sf libmali.so $(1)/usr/lib/libmali.so.0
	ln -sf libmali.so $(1)/usr/lib/libmali.so.1
	ln -sf libmali.so $(1)/usr/lib/libEGL.so.1
	ln -sf libmali.so $(1)/usr/lib/libEGL.so
	ln -sf libmali.so $(1)/usr/lib/libGLESv2.so.2
	ln -sf libmali.so $(1)/usr/lib/libGLESv2.so
	ln -sf libmali.so $(1)/usr/lib/libGLESv1_CM.so.1
	ln -sf libmali.so $(1)/usr/lib/libGLESv1_CM.so
endef

define MALI_RGSP32_INSTALL_STAGING_CMDS
	$(call MALI_RGSP32_INSTALL_LIBS,$(STAGING_DIR))
	mkdir -p $(STAGING_DIR)/usr/include
	cp -a $(@D)/include/EGL $(@D)/include/GLES2 $(@D)/include/GLES3 \
		$(@D)/include/KHR $(STAGING_DIR)/usr/include/
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PX2_PATH)/package/mali-rgsp/egl.pc \
		$(STAGING_DIR)/usr/lib/pkgconfig/egl.pc
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PX2_PATH)/package/mali-rgsp/glesv1_cm.pc \
		$(STAGING_DIR)/usr/lib/pkgconfig/glesv1_cm.pc
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PX2_PATH)/package/mali-rgsp/glesv2.pc \
		$(STAGING_DIR)/usr/lib/pkgconfig/glesv2.pc
endef

define MALI_RGSP32_INSTALL_TARGET_CMDS
	$(call MALI_RGSP32_INSTALL_LIBS,$(TARGET_DIR))
endef

$(eval $(generic-package))
