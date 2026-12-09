PONTE_VERSION = 1.0
PONTE_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/ponte/src
PONTE_SITE_METHOD = local
PONTE_LICENSE = GPL-3.0+
PONTE_DEPENDENCIES = xlib_libX11 cairo
define PONTE_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/ponte $(@D)/ponte.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo cairo-xlib x11) -lm $(TARGET_LDFLAGS)
endef
define PONTE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/ponte $(TARGET_DIR)/usr/bin/ponte
endef
$(eval $(generic-package))
