# Pinned inputs of the sandbox image and assets (issue #810). Bump together
# with web/sandbox/package.json's `unkernel`; scripts/build.ts refuses a mismatch.
UNKERNEL_VERSION=0.2.0-261128-df6d726
UNKERNEL_RELEASE_URL="https://github.com/pithings/unkernel/releases/download/v$UNKERNEL_VERSION"
# distros.json of that release
ALPINE_EROFS_SHA256=9d6c94d4bede21d514c1648d82a148b9033445de5e9cf2016ac1ba272b8ce961
# page.json of that release: the uniprocessor kernel bundle (the sandbox boots one CPU)
KERNEL_UP_SHA256=cd0ae1e06319c3fb14752743a7414572886c693584fba01f55fb996b41eb8b16
BUILDER_ALPINE=latest
# vulkan-loader/-tools: a guest Vulkan program finds unkernel's driver (on WebGPU); vulkaninfo shows it.
# libdrm expat zlib libstdc++: what the sandbox's Mesa (gl/build.sh) links.
# busybox-extras: httpd, which moshi-web serves its page with.
DEFAULT_PACKAGES="tmux htop vulkan-loader vulkan-tools libdrm expat zlib libstdc++ busybox-extras"
# The sandbox's GL (gl/build.sh): Mesa with virgl + softpipe, built on the
# image's Alpine release so it links the image's musl and libdrm.
MESA_VERSION=26.1.6
MESA_SHA256=5296b88a0f1e012e2cb9ada150a2bbadf728ca81e5a4fb2ab43c83a4d2158606
GL_BUILDER_ALPINE=3.24
