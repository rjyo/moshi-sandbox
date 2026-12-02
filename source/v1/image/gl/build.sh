#!/bin/sh
# Builds the sandbox's GL (issue #810) inside an aarch64 Alpine container of
# the image's release (image/build.sh runs it): Mesa with only the virgl and
# softpipe drivers and no LLVM, installed under /opt/moshi-gl, and moshi-gl
# linked against it. Alpine's own Mesa has no virgl on aarch64 (and pulls in
# ~80 MB of LLVM); this one is what lets GL reach unkernel's vtest bridge.
#
#   in:  /src/mesa.tar.xz, /gl (this folder)   out: /out (a rootfs overlay)
set -eu
apk add -q build-base meson samurai pkgconf bison flex python3 py3-mako py3-yaml py3-packaging \
	libdrm-dev expat-dev zlib-dev >/dev/null

mkdir -p /tmp/mesa
tar xJf /src/mesa.tar.xz -C /tmp/mesa --strip-components=1
cd /tmp/mesa
# virpipe (virgl over vtest) is the GPU; softpipe the CPU fallback. Surfaceless
# EGL only (no platforms), GLES 2/3 only.
meson setup build --prefix=/opt/moshi-gl --libdir=lib --buildtype=release -Db_ndebug=true -Dstrip=true \
	-Dgallium-drivers=virgl,softpipe -Dvulkan-drivers= -Dplatforms= -Degl=enabled -Dgles1=disabled -Dgles2=enabled \
	-Dopengl=true -Dglx=disabled -Dgbm=disabled -Dllvm=disabled -Dshared-llvm=disabled -Dzstd=disabled \
	-Dvalgrind=disabled -Dlibunwind=disabled -Dlmsensors=disabled -Dgallium-va=disabled \
	-Dgallium-extra-hud=false -Dtools= -Dbuild-tests=false -Dmicrosoft-clc=disabled -Dexpat=enabled >/dev/null
ninja -C build install >/dev/null

gcc -O2 -Wall -Wextra -o /tmp/moshi-gl /gl/moshi-gl.c -I/opt/moshi-gl/include -L/opt/moshi-gl/lib \
	-Wl,-rpath,/opt/moshi-gl/lib -lEGL -lGLESv2 -lz -lm
strip /tmp/moshi-gl

# The overlay: the libraries and Mesa's defaults, not the headers.
rm -rf /out/opt /out/usr
mkdir -p /out/opt/moshi-gl/share /out/usr/local/bin
cp -a /opt/moshi-gl/lib /out/opt/moshi-gl/
rm -rf /out/opt/moshi-gl/lib/pkgconfig
cp -a /opt/moshi-gl/share/drirc.d /out/opt/moshi-gl/share/
install -m 0755 /tmp/moshi-gl /out/usr/local/bin/moshi-gl
