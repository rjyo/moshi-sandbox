#!/usr/bin/env bash
# Builds the Linux sandbox's distro image (issue #810): unkernel's Alpine
# image with tmux and htop added, repacked as a zstd erofs labelled
# kwroot. Needs Docker (any arch: the packages are aarch64, apk installs
# them without running them). Output: web/sandbox/image/out/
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
docker run --rm --platform linux/arm64 -v "$vol:/w" -v "$here/rootfs:/overlay:ro" \
	-e PACKAGES="${SANDBOX_PACKAGES:-$DEFAULT_PACKAGES}" "alpine:$BUILDER_ALPINE" sh -euc '
	r=/w/root
	# The image keeps only main enabled (community is added lazily by the
	# kw shims); the demo packages are all in main.
	apk --root $r --arch aarch64 --keys-dir $r/etc/apk/keys \
		--repositories-file $r/etc/apk/repositories --no-cache -q add $PACKAGES
	# Our tour, banner and cat, at their installed paths.
	cp -a /overlay/. $r/
	chown -R 0:0 $r/etc/profile.d/moshi-sandbox.sh $r/usr/local/bin/moshi-tour $r/usr/share/moshi
	chmod 0644 $r/etc/profile.d/moshi-sandbox.sh $r/usr/share/moshi/cat.txt
	chmod 0755 $r/usr/share/moshi
	chmod 0755 $r/usr/local/bin/moshi-tour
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
