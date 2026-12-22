#!/bin/sh
# run.sh GAME [ARGS]: Tanuki3DS on KMSDRM with the bundled Mesa (Panfrost) answering desktop GL 3.3 core.
H=$(cd "$(dirname "$0")" && pwd)
export LD_LIBRARY_PATH=$H/lib __EGL_VENDOR_LIBRARY_DIRS=$H/egl GBM_BACKENDS_PATH=$H/lib/gbm
export MESA_GL_VERSION_OVERRIDE=${MESA_GL_VERSION_OVERRIDE:-3.3} MESA_GLSL_VERSION_OVERRIDE=${MESA_GLSL_VERSION_OVERRIDE:-330}
# lib2 is our Mesa build (Panfrost buffer cache without ioctls per reuse, glthread allowed); MESA_STOCK=1
# runs the Ubuntu one in lib. lib3 alone never loaded: the EGL library asks for the gallium file by its
# own name, so the folder must carry the matching libEGL_mesa too.
[ -z "$MESA_STOCK" ] && export LD_LIBRARY_PATH=$H/${MESA_DIR:-lib2}:$H/lib GBM_BACKENDS_PATH=$H/${MESA_DIR:-lib2}/gbm
# At 2x, Donkey Kong's mono renderer leaves less work for Mesa. On the
# original RG DS the extra driver thread costs more than it saves.
case "${1##*/}" in
    *"Donkey Kong Country Returns 3D"*)
        if [ "$RGDS_3DS_SCALE" = 2 ] && [ -z "$RGDS_KEEP_RIGHT_EYE" ] &&
           [ -z "$MESA_STOCK" ] && [ -r /proc/device-tree/model ] &&
           [ "$(tr -d '\000' </proc/device-tree/model)" = "Anbernic RG DS" ]; then
            : "${NO_GLTHREAD:=1}"
        fi ;;
esac
[ -z "$NO_GLTHREAD" ] && export mesa_glthread=true
export SDL_AUDIO_DEVICE_SAMPLE_FRAMES=512
export SDL_VIDEO_DRIVER=kmsdrm MESA_SHADER_CACHE_DIR=/data/rgds/cache/mesa-spike
export SPIKE_SKIP=3
export SPIKE_PANEL_EXCHANGE=1 SPIKE_STENCIL_ONLY=1 SPIKE_SAMPLE_COLOR=1 SPIKE_SIMPLE_STATE=1
# Smash: the ahead-of-time JIT list crashed it and garbled fighters (2026-11-15); compile while playing
case "$1" in *"Super Smash Bros"*) export SPIKE_NOJITLIST=1 ;; esac
# Scribblenauts: its cinematics' video planes are rewritten by the CPU with no cache flush, so the
# textures are compared byte for byte at each command list (2026-12-03)
case "$1" in *[Ss]cribblenauts*) export SPIKE_HASHTEX=1 ;; esac
exec "$H/ctremu" "$@"
