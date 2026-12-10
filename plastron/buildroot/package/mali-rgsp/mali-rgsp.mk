################################################################################
#
# mali-rgsp: Mali-G31 MP2 (fbdev/EGL/GLES2) + kmods + RTL8821C firmware for RGSP
#
################################################################################

MALI_RGSP_VERSION = 0.20.0
MALI_RGSP_SITE = /rgsp-blobs
MALI_RGSP_SITE_METHOD = local
MALI_RGSP_LICENSE = PROPRIETARY
MALI_RGSP_REDISTRIBUTE = NO
MALI_RGSP_INSTALL_STAGING = YES
MALI_RGSP_PROVIDES = libegl libgles

define MALI_RGSP_INSTALL_LIBS
	$(INSTALL) -D -m 0755 $(@D)/lib/libmali.so.0.20.0 $(1)/usr/lib/libmali.so.0.20.0
	ln -sf libmali.so.0.20.0 $(1)/usr/lib/libmali.so.0
	ln -sf libmali.so.0.20.0 $(1)/usr/lib/libmali.so
	$(INSTALL) -D -m 0755 $(@D)/lib/libEGL.so.1.4.0 $(1)/usr/lib/libEGL.so.1.4.0
	ln -sf libEGL.so.1.4.0 $(1)/usr/lib/libEGL.so.1
	ln -sf libEGL.so.1.4.0 $(1)/usr/lib/libEGL.so
	$(INSTALL) -D -m 0755 $(@D)/lib/libGLESv2.so.2.1.0 $(1)/usr/lib/libGLESv2.so.2.1.0
	ln -sf libGLESv2.so.2.1.0 $(1)/usr/lib/libGLESv2.so.2
	ln -sf libGLESv2.so.2.1.0 $(1)/usr/lib/libGLESv2.so
	$(INSTALL) -D -m 0755 $(@D)/lib/libGLESv1_CM.so.1.1.0 $(1)/usr/lib/libGLESv1_CM.so.1.1.0
	ln -sf libGLESv1_CM.so.1.1.0 $(1)/usr/lib/libGLESv1_CM.so.1
	ln -sf libGLESv1_CM.so.1.1.0 $(1)/usr/lib/libGLESv1_CM.so
endef

define MALI_RGSP_INSTALL_STAGING_CMDS
	$(call MALI_RGSP_INSTALL_LIBS,$(STAGING_DIR))
	mkdir -p $(STAGING_DIR)/usr/include
	cp -a $(@D)/include/EGL $(@D)/include/GLES2 $(@D)/include/GLES3 \
		$(@D)/include/KHR $(STAGING_DIR)/usr/include/
	$(INSTALL) -D -m 0644 $(MALI_RGSP_PKGDIR)/egl.pc $(STAGING_DIR)/usr/lib/pkgconfig/egl.pc
	$(INSTALL) -D -m 0644 $(MALI_RGSP_PKGDIR)/glesv1_cm.pc $(STAGING_DIR)/usr/lib/pkgconfig/glesv1_cm.pc
	$(INSTALL) -D -m 0644 $(MALI_RGSP_PKGDIR)/glesv2.pc $(STAGING_DIR)/usr/lib/pkgconfig/glesv2.pc
endef

define MALI_RGSP_INSTALL_TARGET_CMDS
	$(call MALI_RGSP_INSTALL_LIBS,$(TARGET_DIR))
	mkdir -p $(TARGET_DIR)/lib/modules/4.9.170 $(TARGET_DIR)/lib/firmware/rtlbt
	cp -a $(@D)/modules/*.ko $(TARGET_DIR)/lib/modules/4.9.170/
	cp -a $(@D)/firmware/rtlbt/* $(TARGET_DIR)/lib/firmware/rtlbt/
endef

$(eval $(generic-package))
