#!/usr/bin/env bash
# Builds the Linux sandbox's distro image (issue #810): unkernel's Alpine
# image with tmux and htop added, plus our GL (gl/build.sh: Mesa with
# virgl, and moshi-gl), repacked as a zstd erofs labelled kwroot. Needs
# Docker (any arch: apk installs the aarch64 packages without running
# them; the GL build runs aarch64, emulated on an Intel Mac).
# Output: web/sandbox/image/out/
#
#   web/sandbox/image/build.sh            # build (or: bun run build:image)
#   SANDBOX_PACKAGES="tmux htop python3" build.sh   # more packages (python3: ~23 MB instead of ~5)
#
# The kernel and SDK are not built here: they come from the pinned unkernel
# release (UNKERNEL_VERSION, the same version as the npm package in
# web/sandbox/package.json), see web/sandbox/scripts/build.ts.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
. "$here/pins.sh"
out="$here/out"
dl="$here/.cache/$UNKERNEL_VERSION"
mkdir -p "$out" "$dl"

fetch() { # fetch NAME SHA256
	local f="$dl/$1"
	if [ ! -f "$f" ]; then
		echo "downloading $1"
		curl -fsSL -o "$f.tmp" "$UNKERNEL_RELEASE_URL/$1"
		mv "$f.tmp" "$f"
	fi
	echo "$2  $f" | shasum -a 256 -c - >/dev/null || { echo "sha256 mismatch: $1" >&2; exit 1; }
}
fetch alpine.erofs "$ALPINE_EROFS_SHA256"

# The GL overlay, built once per Mesa version and GL source (a Mesa build
# takes minutes): .cache/gl-<key>/ holds /opt/moshi-gl and moshi-gl.
mesa="$here/.cache/mesa-$MESA_VERSION.tar.xz"
if [ ! -f "$mesa" ]; then
	echo "downloading mesa $MESA_VERSION"
	curl -fsSL -o "$mesa.tmp" "https://archive.mesa3d.org/mesa-$MESA_VERSION.tar.xz"
	mv "$mesa.tmp" "$mesa"
fi
echo "$MESA_SHA256  $mesa" | shasum -a 256 -c - >/dev/null || { echo "sha256 mismatch: mesa-$MESA_VERSION.tar.xz" >&2; exit 1; }
gl_key=$(cat "$here/gl/build.sh" "$here/gl/moshi-gl.c" | shasum -a 256 | cut -c1-12)
gl="$here/.cache/gl-$MESA_VERSION-$GL_BUILDER_ALPINE-$gl_key"
if [ ! -x "$gl/usr/local/bin/moshi-gl" ]; then
	echo "building mesa $MESA_VERSION and moshi-gl (a few minutes)"
	rm -rf "$gl.tmp"; mkdir -p "$gl.tmp"
	docker run --rm --platform linux/arm64 -v "$mesa:/src/mesa.tar.xz:ro" -v "$here/gl:/gl:ro" -v "$gl.tmp:/out" \
		"alpine:$GL_BUILDER_ALPINE" sh /gl/build.sh
	rm -rf "$gl"; mv "$gl.tmp" "$gl"
fi

# Two containers share one volume (not a host bind mount, which would lose
# the tree's owners): Debian's erofs-utils has zstd (Alpine's has not) for
# extracting the release image and writing ours; Alpine's apk adds the
# packages to the tree.
vol="moshi-sandbox-build-$$"
docker volume create "$vol" >/dev/null
trap 'docker volume rm -f "$vol" >/dev/null' EXIT
erofs() { docker run --rm --platform linux/arm64 -v "$vol:/w" -v "$dl:/in:ro" -v "$out:/out" debian:trixie sh -euc \
	"apt-get update -qq >/dev/null; apt-get install -y -qq erofs-utils >/dev/null 2>&1; $1"; }

erofs 'rm -rf /w/root; fsck.erofs --extract=/w/root /in/alpine.erofs >/dev/null'
docker run --rm --platform linux/arm64 -v "$vol:/w" -v "$here/rootfs:/overlay:ro" -v "$gl:/gl:ro" \
	-e PACKAGES="${SANDBOX_PACKAGES:-$DEFAULT_PACKAGES}" "alpine:$BUILDER_ALPINE" sh -euc '
	r=/w/root
	# The image keeps only main enabled (community is added lazily by the
	# kw shims); the demo packages are all in main.
	apk --root $r --arch aarch64 --keys-dir $r/etc/apk/keys \
		--repositories-file $r/etc/apk/repositories --no-cache -q add $PACKAGES
	# Our tour, banner, cat and README, at their installed paths, and our GL.
	cp -a /overlay/. $r/
	cp -a /gl/. $r/
	chown -R 0:0 $r/opt/moshi-gl $r/usr/local/bin/moshi-gl
	chown -R 0:0 $r/etc/profile.d/moshi-sandbox.sh $r/usr/local/bin/moshi-tour $r/usr/local/bin/moshi-web $r/usr/share/moshi
	chmod 0644 $r/etc/profile.d/moshi-sandbox.sh
	find $r/usr/share/moshi -type d -exec chmod 0755 {} +
	find $r/usr/share/moshi -type f -exec chmod 0644 {} +
	# The page of moshi-web runs this one as CGI.
	chmod 0755 $r/usr/share/moshi/web/cgi-bin/info
	chmod 0755 $r/usr/local/bin/moshi-tour $r/usr/local/bin/moshi-web
	# Our README replaces the unkernel one, owned by the guest user. The copy
	# above also set the home folder to our checkout (root, 755): give it
	# back to the user (1000, 700, as the release image has it), or nothing
	# can be saved in ~.
	chown 1000:1000 $r/home/user $r/home/user/README
	chmod 0700 $r/home/user
	chmod 0644 $r/home/user/README
	echo "moshi-sandbox-$(date -u +%Y%m%d)" > $r/usr/lib/kw-image
	# Every package in the image, with its version: what the GPL source offer covers.
	# (read from the database file, so nothing is written into the image)
	awk -F: "/^P:/ { p = \$2 } /^V:/ { print p \"-\" \$2 }" $r/lib/apk/db/installed | sort > /w/packages.txt
'
# zstd only: on this kernel lz4 reads fail (unkernel guest/lib/image.sh).
erofs 'rm -f /out/moshi-sandbox.erofs
	mkfs.erofs --quiet -L kwroot -zzstd,level=15 -C131072 /out/moshi-sandbox.erofs /w/root
	fsck.erofs /out/moshi-sandbox.erofs >/dev/null
	ls -l /out/moshi-sandbox.erofs
	cp /w/packages.txt /out/packages.txt'
shasum -a 256 "$out/moshi-sandbox.erofs" | tee "$out/moshi-sandbox.erofs.sha256"
