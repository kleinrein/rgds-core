PYTHON ?= python3
# the handheld on the USB cable when it answers there, else over Wi-Fi
DEVICE ?= $(shell $(PYTHON) tools/device_addr.py)
VERSION_NUMBER := $(shell cat VERSION)
THEME ?= themes/default/light.ini
# gcc-pgo: GCC 13.3 + upstream PGO in the Lima ARM64 VM (~8% less emulation time); zig: host cross build
ENGINE_COMPILER ?= gcc-pgo

.PHONY: ssh preview settings game-menu dev build-host build-device build-rgds-experimental build-rgds-vulkan build-samba package image push quick-push release test shot format format-check lint lint-baseline
build-host:
	$(PYTHON) tools/build.py host
	$(PYTHON) tools/build_runtime.py host
build-device:
	$(PYTHON) tools/build.py device
	$(PYTHON) tools/build_runtime.py device
build-rgds-experimental:
	$(PYTHON) tools/build_rgds_experimental.py --fetch --compiler $(ENGINE_COMPILER)
build-rgds-vulkan: build-rgds-experimental
	$(PYTHON) tools/build_rgds_vulkan.py --compiler $(ENGINE_COMPILER)
	$(PYTHON) tools/package_rgds_vulkan.py
impeccable:
	$(PYTHON) tools/build_impeccable.py
preview: build-host
	build/host/rgds-launcher --preview --watch-assets --theme "$(THEME)"
settings: build-host
	build/host/rgds-launcher --preview --settings --watch-assets --theme "$(THEME)"
game-menu: build-host
	build/host/rgds-launcher --preview --game-menu --game-core rgds-experimental --watch-assets --theme "$(THEME)"
dev:
	$(PYTHON) tools/dev.py --theme "$(THEME)"
build-samba:
	$(PYTHON) tools/build_samba.py --fetch
package: build-device build-rgds-vulkan build-samba
	$(PYTHON) tools/package.py
# RG DS OS: the card image (Buildroot in the Lima VM, docs/OS.md#build-and-push), a push of it to the handheld's other
# slot over SSH, and the release folder (card image, signed OTA package and feed; uploads nothing)
image: package
	$(PYTHON) tools/own_os_build.py
push:
	$(PYTHON) tools/own_os_push.py $(DEVICE) --reboot
# the quick device loop: launcher (skipped when unchanged) + the slot's root filesystem, no package or card images;
# the engines, RG DS Play and the emulators come from their last builds and dist/latest. make image before a release.
quick-push: build-device
	$(PYTHON) tools/own_os_build.py --slot-only
	$(PYTHON) tools/own_os_push.py $(DEVICE) --reboot
release:
	$(PYTHON) tools/own_os_release.py --version $(VERSION_NUMBER) $(if $(NOTES),--notes "$(NOTES)",)
# Pinned yapf + clang-format (requirements-format.txt); format-check changes nothing.
format:
	$(PYTHON) tools/format.py
format-check:
	$(PYTHON) tools/format.py --check
# clang-tidy (.clang-tidy) on our C/C++; fails only on warnings missing from tools/lint_baseline.tsv.
lint:
	$(PYTHON) tools/lint.py
lint-baseline:
	$(PYTHON) tools/lint.py --update-baseline
# Parallel, one process per test class (tools/test.py); TEST_ARGS="-j 4 music" narrows it.
test: build-host
	$(PYTHON) tools/test.py $(TEST_ARGS)
	build/host/rgds-launcher --self-test
	SDL_VIDEODRIVER=dummy build/host/rgds-launcher --preview --frames 2 --screenshot build/preview.bmp --theme themes/default/light.ini
ssh:
	ssh root@$(DEVICE)
shot:
	$(PYTHON) tools/device_shot.py --device "$(DEVICE)" $(SHOT_ARGS)
