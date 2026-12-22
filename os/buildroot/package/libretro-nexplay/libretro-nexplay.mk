################################################################################
#
# libretro-nexplay
#
################################################################################

LIBRETRO_NEXPLAY_VERSION = fbdfdf1a35bf732ad4aac0cbbf6e6d86aa861777
LIBRETRO_NEXPLAY_SITE = $(call github,doohan-a,nexplay,$(LIBRETRO_NEXPLAY_VERSION))
LIBRETRO_NEXPLAY_LICENSE = GPL-3.0
LIBRETRO_NEXPLAY_LICENSE_FILES = LICENSE

define LIBRETRO_NEXPLAY_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -fPIC -shared -I$(@D)/src \
		-I$(BR2_EXTERNAL_RGDS_PATH)/../../play/src/core/libretro \
		$(LIBRETRO_NEXPLAY_PKGDIR)/nexplay_libretro.c $(@D)/src/nextcore.c $(@D)/src/vfat.c \
		$(TARGET_LDFLAGS) -Wl,--no-undefined -lm -o $(@D)/nexplay_libretro.so
endef

define LIBRETRO_NEXPLAY_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/nexplay_libretro.so $(TARGET_DIR)/usr/lib/libretro/nexplay_libretro.so
endef

$(eval $(generic-package))
