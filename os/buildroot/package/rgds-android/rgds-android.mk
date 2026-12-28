################################################################################
#
# rgds-android: both panels while an Android app runs, from this repository's src/android, with the player's canvas and
# kit from play/src/ui. tools/own_os_build.py cleans this package before every image build: Buildroot copies a local
# package once and would keep an old program.
#
################################################################################

RGDS_ANDROID_VERSION = local
RGDS_ANDROID_SITE = $(BR2_EXTERNAL_RGDS_PATH)/../../src/android
RGDS_ANDROID_SITE_METHOD = local
RGDS_ANDROID_LICENSE = Proprietary
RGDS_ANDROID_DEPENDENCIES = alsa-lib libdrm
RGDS_ANDROID_REPO = $(BR2_EXTERNAL_RGDS_PATH)/../..
RGDS_ANDROID_UI = $(addprefix $(RGDS_ANDROID_REPO)/play/src/ui/,canvas.cpp kit.cpp look.cpp words.cpp)

define RGDS_ANDROID_BUILD_ONE
	mkdir -p $(@D)/out$(1)
	cd $(@D)/out$(1) && $(TARGET_CC) $(TARGET_CFLAGS) -O2 -Wall -Wextra $(2) -I$(STAGING_DIR)/usr/include/libdrm \
		-c ../view.c ../sound.c
	cd $(@D)/out$(1) && $(TARGET_CXX) $(TARGET_CXXFLAGS) -std=c++20 -O2 $(2) \
		-I$(RGDS_ANDROID_REPO)/play/src -I$(RGDS_ANDROID_REPO)/src -c ../screens.cpp $(RGDS_ANDROID_UI)
	$(TARGET_CXX) $(@D)/out$(1)/*.o -o $(@D)/rgds-android-view$(1) $(TARGET_LDFLAGS) -ldrm -lasound -lpthread -lm
endef

define RGDS_ANDROID_BUILD_CMDS
	$(call RGDS_ANDROID_BUILD_ONE,,)
	$(call RGDS_ANDROID_BUILD_ONE,-480,-DPANEL_480)
endef

define RGDS_ANDROID_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/rgds-android-view $(TARGET_DIR)/usr/bin/rgds-android-view
	$(INSTALL) -D -m 0755 $(@D)/rgds-android-view-480 $(TARGET_DIR)/usr/bin/rgds-android-view-480
endef

$(eval $(generic-package))
