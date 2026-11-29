# Moshi sandbox

The Linux sandbox in [Moshi](https://getmoshi.app)'s iOS app: a real Linux
kernel, compiled to WebAssembly by [unkernel](https://github.com/pithings/unkernel),
booted on the phone with an Alpine Linux userland. The app loads
`v1/index.html` from this site in a WebView and draws the shell in its
own terminal; nothing here runs on a server.

## What's served

`v1/`: unkernel's uniprocessor kernel (`kernel-*.wasm`, from unkernel
v0.2.0-261128-df6d726, sha256 `cd0ae1e06319c3fb14752743a7414572886c693584fba01f55fb996b41eb8b16`) and the distro image
(`image-*.erofs`); in each build folder, the page with unkernel's web SDK
(`sandbox.js`) and unkernel's GPU renderers for guest programs: GL on
WebGL2 (`virgl.mjs`, `virgl.wasm`: virglrenderer) and Vulkan on WebGPU
(`kwvk-naga.wasm`: naga).

## Corresponding source

The kernel and much of the image are free software under the GPL and other
licenses. Their source:

- **Kernel** (Linux with unkernel's patches) **and unkernel's base system**:
  unkernel's release [v0.2.0-261128-df6d726](https://github.com/pithings/unkernel/releases/tag/v0.2.0-261128-df6d726)
  and its source at that tag, <https://github.com/pithings/unkernel/tree/v0.2.0-261128-df6d726>.
  Licenses and notices: [licenses/](licenses/).
- **The distro image**: unkernel's Alpine image from that release
  (sha256 `9d6c94d4bede21d514c1648d82a148b9033445de5e9cf2016ac1ba272b8ce961`), plus the packages listed in
  [packages.txt](packages.txt), built by [source/image/](source/image/)
  (`build.sh`; our files are in `rootfs/`). Each package's source is
  Alpine's [aports](https://gitlab.alpinelinux.org/alpine/aports) at that
  version, with the upstream sources its `APKBUILD` names.

To get any of this source from us directly, open an issue in this repository.

## Packages in the image

- alpine-baselayout-3.7.2-r1
- alpine-baselayout-data-3.7.2-r1
- alpine-keys-2.6-r0
- alpine-release-3.24.4-r0
- apk-tools-3.0.9-r0
- busybox-1.37.0-r31
- busybox-binsh-1.37.0-r31
- ca-certificates-bundle-20261020-r0
- doas-6.8.2-r8
- doas-sudo-shim-0.2.0-r0
- htop-3.5.3-r0
- libapk-3.0.9-r0
- libbsd-0.12.2-r0
- libcrypto3-3.5.9-r0
- libevent-2.1.13-r0
- libffi-3.8.2-r0
- libgcc-15.2.0-r5
- libmd-1.2.0-r0
- libncursesw-6.6_p20260516-r0
- libssl3-3.5.9-r0
- libstdc++-15.2.0-r5
- libx11-1.8.14-r0
- libxau-1.0.12-r0
- libxcb-1.17.0-r2
- libxdmcp-1.1.5-r1
- lsof-4.99.6-r0
- musl-1.2.6-r3
- musl-utils-1.2.6-r3
- ncurses-terminfo-base-6.6_p20260516-r0
- scanelf-1.3.9-r1
- ssl_client-1.37.0-r31
- tmux-3.7c-r0
- vulkan-loader-1.4.347-r0
- vulkan-tools-1.4.347-r0
- wayland-libs-client-1.25.0-r0
- zlib-1.3.2-r1
