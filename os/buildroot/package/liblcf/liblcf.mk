################################################################################
#
# liblcf: RPG Maker 2000/2003 game data, for the EasyRPG core (libretro-easyrpg)
#
################################################################################

# 0.8.1, the release EasyRPG Player 0.8.1.1 builds against
LIBLCF_VERSION = 92c4450a1bc1acb58bd02bbb99b57e5036919cdf
LIBLCF_SITE = $(call github,EasyRPG,liblcf,$(LIBLCF_VERSION))
LIBLCF_LICENSE = MIT
LIBLCF_LICENSE_FILES = COPYING
LIBLCF_INSTALL_STAGING = YES
LIBLCF_INSTALL_TARGET = NO
# its CMakeLists refuses a build in the source folder
LIBLCF_SUPPORTS_IN_SOURCE_BUILD = NO
LIBLCF_DEPENDENCIES = expat icu inih
# Static, linked into the core. Without ICU only Windows-1252 text reads right (Japanese, Chinese, Korean and
# Russian games are most of the library), so ICU stays on.
LIBLCF_CONF_OPTS = -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DLIBLCF_WITH_ICU=ON \
	-DLIBLCF_WITH_XML=ON -DLIBLCF_ENABLE_TOOLS=OFF -DLIBLCF_ENABLE_TESTS=OFF -DLIBLCF_UPDATE_MIMEDB=OFF

$(eval $(cmake-package))
