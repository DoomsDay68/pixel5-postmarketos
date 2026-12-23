#!/bin/sh
# Copy the packages into a pmaports checkout and build the two archives that are
# not in this repository: Google firmware (from YOUR copy of the factory image)
# and the GUI sources. Nothing is written to a phone.
#
#   tools/prepare.sh <pmaports dir> <factory image: the .zip or its unpacked folder>
#   The image must be redfin-up1a.231105.001.b2 from
#   https://developers.google.com/android/images
set -eu
[ $# = 2 ] || { sed -n '2,9p' "$0"; exit 2; }
here=$(cd "$(dirname "$0")/.." && pwd)
dest=$1/device/testing
[ -d "$dest" ] || { echo "$dest: not a pmaports checkout" >&2; exit 1; }
for c in unzip debugfs tar sha256sum; do
	command -v $c >/dev/null || { echo "please install $c" >&2; exit 1; }
done
tmp=$(mktemp -d "${TMPDIR:-/var/tmp}/redfin.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

echo "Reading firmware (needs about 3.5 GB in $tmp)..."
if [ -d "$2" ]; then
	unzip -qj "$2"/image-redfin-*.zip vendor.img -d "$tmp"
else
	unzip -qj "$2" '*/image-redfin-*.zip' -d "$tmp"
	unzip -qj "$tmp"/image-redfin-*.zip vendor.img -d "$tmp"
	rm "$tmp"/image-redfin-*.zip
fi
mkdir -p "$tmp"/fw/wlan/qca_cld
while read -r sum f; do
	debugfs -R "dump /firmware/$f $tmp/fw/$f" "$tmp"/vendor.img 2>/dev/null
	echo "$sum  $tmp/fw/$f" | sha256sum -c --quiet - || {
		echo "$f differs: is this the up1a.231105.001.b2 image?" >&2; exit 1; }
done < "$here"/tools/firmware.sha256

mkdir -p "$dest"
cp -r "$here"/pmaports/device/testing/* "$dest"/
pack() { # reproducible archive: <out> <dir> <files...>
	out=$1; dir=$2; shift 2
	(cd "$dir" && tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner \
		--mode=u=rwX,go=rX -cf - "$@") | gzip -9n > "$out"
}
pack "$dest"/firmware-google-redfin/redfin-vendor-firmware.tar.gz "$tmp"/fw .
pack "$dest"/redfin-gui/redfin-gui-files.tar.gz "$here"/src/redfin-gui .
echo "Done. If pmbootstrap reports a checksum mismatch for these two archives, run:"
echo "  pmbootstrap checksum firmware-google-redfin"
echo "  pmbootstrap checksum redfin-gui"
