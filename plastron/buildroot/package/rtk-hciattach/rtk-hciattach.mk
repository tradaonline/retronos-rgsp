################################################################################
#
# rtk-hciattach: Realtek RTL8821CS UART H5 attach tool (native target build)
#
################################################################################

RTK_HCIATTACH_VERSION = 1.0
RTK_HCIATTACH_SITE = $(BR2_EXTERNAL_PX2_PATH)/package/rtk-hciattach/src
RTK_HCIATTACH_SITE_METHOD = local
RTK_HCIATTACH_LICENSE = GPL-2.0+

define RTK_HCIATTACH_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -std=gnu11 -D_GNU_SOURCE \
		-o $(@D)/rtk_hciattach $(@D)/hciattach.c $(@D)/hciattach_rtk.c
endef

define RTK_HCIATTACH_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/rtk_hciattach $(TARGET_DIR)/usr/bin/rtk_hciattach
endef

$(eval $(generic-package))
