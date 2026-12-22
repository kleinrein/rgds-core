################################################################################
#
# libretro-play: Play! (experimental PS2)
#
################################################################################

LIBRETRO_PLAY_VERSION = fcca0c4ad8dc6cbc4f182194a067247a9c564f7c
LIBRETRO_PLAY_SITE = https://github.com/jpd002/Play-.git
LIBRETRO_PLAY_SITE_METHOD = git
LIBRETRO_PLAY_GIT_SUBMODULES = YES
LIBRETRO_PLAY_LICENSE = BSD-2-Clause
LIBRETRO_PLAY_LICENSE_FILES = License.txt
LIBRETRO_PLAY_DEPENDENCIES = mesa3d-panfrost bzip2 icu openssl sqlite zlib
LIBRETRO_PLAY_SUPPORTS_IN_SOURCE_BUILD = NO
LIBRETRO_PLAY_CONF_OPTS = -DBUILD_PLAY=OFF -DBUILD_TESTS=OFF -DBUILD_LIBRETRO_CORE=ON \
	-DUSE_GLES=ON -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
	-DCMAKE_SHARED_LINKER_FLAGS=-Wl,-Bsymbolic-functions -DCMAKE_BUILD_TYPE=Release

# Upstream checks these files in with CRLF. Keep our patches LF like the other packages.
define LIBRETRO_PLAY_NORMALIZE_IOP
	$(SED) 's/\r$$//' $(@D)/Source/iop/Iop_SubSystem.cpp \
		$(@D)/Source/iop/Iop_SpuBase.h $(@D)/Source/iop/Iop_Spu2_Core.cpp
endef
LIBRETRO_PLAY_PRE_PATCH_HOOKS += LIBRETRO_PLAY_NORMALIZE_IOP

define LIBRETRO_PLAY_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/buildroot-build/Source/ui_libretro/play_libretro.so \
		$(TARGET_DIR)/usr/lib/libretro/play_libretro.so
	$(INSTALL) -D -m 0644 $(@D)/License.txt $(TARGET_DIR)/usr/share/licenses/libretro-play/License.txt
endef

$(eval $(cmake-package))
