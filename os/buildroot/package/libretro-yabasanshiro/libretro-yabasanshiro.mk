################################################################################
#
# libretro-yabasanshiro: the Saturn core RG DS Play loads
#
################################################################################

# The yabasanshiro branch of libretro/yabause (its master is Yabause, with no ARM64 recompiler)
LIBRETRO_YABASANSHIRO_VERSION = 848ad362e946dee15ff6f9fa66a61366913eda8e
LIBRETRO_YABASANSHIRO_SITE = $(call github,libretro,yabause,$(LIBRETRO_YABASANSHIRO_VERSION))
LIBRETRO_YABASANSHIRO_LICENSE = GPL-2.0+
LIBRETRO_YABASANSHIRO_LICENSE_FILES = LICENSE
LIBRETRO_YABASANSHIRO_DEPENDENCIES = mesa3d-panfrost

# platform=odroid-c4 is upstream's Cortex-A55 build: GLES 3 and the ARM64 SH-2 recompiler
define LIBRETRO_YABASANSHIRO_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/yabause/src/libretro platform=odroid-c4 \
		CC="$(TARGET_CC)" CXX="$(TARGET_CXX)" CC_AS="$(TARGET_CC)"
endef

define LIBRETRO_YABASANSHIRO_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/yabause/src/libretro/yabasanshiro_libretro.so \
		$(TARGET_DIR)/usr/lib/libretro/yabasanshiro_libretro.so
endef

$(eval $(generic-package))
