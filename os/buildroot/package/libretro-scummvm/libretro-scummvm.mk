################################################################################
#
# The pinned libretro Makefile fetches dependencies with git, so unset Buildroot's GIT_DIR.
#
################################################################################

LIBRETRO_SCUMMVM_VERSION = e0ddc60bfabb1efdf1e135006c8914ca59d0596c
LIBRETRO_SCUMMVM_SITE = $(call github,libretro,scummvm,$(LIBRETRO_SCUMMVM_VERSION))
LIBRETRO_SCUMMVM_LICENSE = GPL-3.0+
LIBRETRO_SCUMMVM_LICENSE_FILES = COPYING
LIBRETRO_SCUMMVM_DIR_LIBRETRO = $(@D)/backends/platform/libretro
LIBRETRO_SCUMMVM_MAKE_OPTS = platform=unix LITE=0 NO_WIP=1 HAVE_OPENGL=0 HAVE_OPENGLES2=0 \
	USE_CLOUD=0 USE_MT32EMU=0 DEBUG_ALLOW_DIRTY_SUBMODULES=0

define LIBRETRO_SCUMMVM_BUILD_CMDS
	$(TARGET_MAKE_ENV) env -u GIT_DIR $(MAKE) -C $(LIBRETRO_SCUMMVM_DIR_LIBRETRO) $(LIBRETRO_SCUMMVM_MAKE_OPTS) \
		CC="$(TARGET_CC)" CXX="$(TARGET_CXX)" AR="$(TARGET_AR) cru" RANLIB="$(TARGET_RANLIB)"
	$(TARGET_MAKE_ENV) env -u GIT_DIR $(MAKE) -C $(LIBRETRO_SCUMMVM_DIR_LIBRETRO) datafiles $(LIBRETRO_SCUMMVM_MAKE_OPTS)
endef

define LIBRETRO_SCUMMVM_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(LIBRETRO_SCUMMVM_DIR_LIBRETRO)/scummvm_libretro.so $(TARGET_DIR)/usr/lib/libretro/scummvm_libretro.so
	mkdir -p $(TARGET_DIR)/usr/share/libretro
	unzip -qo $(LIBRETRO_SCUMMVM_DIR_LIBRETRO)/scummvm.zip -d $(TARGET_DIR)/usr/share/libretro
endef

$(eval $(generic-package))
