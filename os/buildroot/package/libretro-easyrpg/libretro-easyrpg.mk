################################################################################
#
# libretro-easyrpg: the RPG Maker 2000/2003 core RG DS Play loads (EasyRPG Player)
#
################################################################################

# 0.8.1.1 "Stun - Patch 1"; git for the libretro-common submodule (builds/libretro), which release tarballs lack
LIBRETRO_EASYRPG_VERSION = 78328fa29f465315291e161130e6682f69410370
LIBRETRO_EASYRPG_SITE = https://github.com/EasyRPG/Player.git
LIBRETRO_EASYRPG_SITE_METHOD = git
LIBRETRO_EASYRPG_GIT_SUBMODULES = YES
LIBRETRO_EASYRPG_LICENSE = GPL-3.0+
LIBRETRO_EASYRPG_LICENSE_FILES = COPYING
LIBRETRO_EASYRPG_SUPPORTS_IN_SOURCE_BUILD = NO
LIBRETRO_EASYRPG_DEPENDENCIES = liblcf fmt pixman libpng zlib freetype harfbuzz mpg123 libvorbis speexdsp

# MIDI through EasyRPG's own FmMidi synth (no soundfont yet: docs/PLAY_CORES.md#easyrpg); MP3, Ogg Vorbis and WAV (its
# own decoder) cover the games' other music and sounds. Opus, MOD, lzh archives and JSON (Maniac Patch's string tools)
# are rare and left out for now.
LIBRETRO_EASYRPG_CONF_OPTS = -DPLAYER_TARGET_PLATFORM=libretro -DBUILD_SHARED_LIBS=ON \
	-DPLAYER_WITH_MPG123=ON -DPLAYER_WITH_OGGVORBIS=ON -DPLAYER_WITH_SPEEXDSP=ON \
	-DPLAYER_WITH_LIBSNDFILE=OFF -DPLAYER_WITH_OPUS=OFF -DPLAYER_WITH_WILDMIDI=OFF -DPLAYER_WITH_FLUIDSYNTH=OFF \
	-DPLAYER_WITH_FLUIDLITE=OFF -DPLAYER_WITH_XMP=OFF -DPLAYER_WITH_SAMPLERATE=OFF -DPLAYER_WITH_LHASA=OFF \
	-DPLAYER_WITH_NLOHMANN_JSON=OFF -DPLAYER_ENABLE_TESTS=OFF \
	-DCMAKE_C_FLAGS="$(TARGET_CFLAGS) -mcpu=cortex-a55" -DCMAKE_CXX_FLAGS="$(TARGET_CXXFLAGS) -mcpu=cortex-a55"

define LIBRETRO_EASYRPG_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/buildroot-build/easyrpg_libretro.so \
		$(TARGET_DIR)/usr/lib/libretro/easyrpg_libretro.so
endef

$(eval $(cmake-package))
