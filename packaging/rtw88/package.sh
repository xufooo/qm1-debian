#!/usr/bin/env bash
# Split a verified upstream-full build into independent, offline packages.
set -euo pipefail
export LC_ALL=C
dir=$(cd "$(dirname "$0")" && pwd)
k=${1:?kernel ABI}; in=${2:?legacy build directory}; out=${3:?output directory}
[[ $k =~ ^6\.12\.[0-9]+\+deb13-amd64$ ]] || { echo "Unsupported ABI: $k" >&2; exit 2; }
name=qm1-rtw88-8723bs
version=43.1-1
src="$in/rtw88-build/module-upstream-full"
legacy="$in/${name}_${k}_amd64.deb"
manifest="$in/$name.manifest"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"
[[ $(dpkg-deb -f "$legacy" Package) == "$name" ]]
for line in "kernel=$k" 'source=upstream-full' 'modules=rtw88_qm1.ko' \
    'upstream_ref=05441d697f7f9a927264f4058cbbc6a03dfcac9d'; do
    grep -Fxq "$line" "$manifest"
done
dpkg-deb -x "$legacy" "$work/v1"
relative="lib/modules/$k/extra/rtw88/rtw88_qm1.ko"
ko="$work/v1/$relative"
cmp "$ko" "$src/rtw88_qm1.ko"
echo "PASS $k: module identical to original upstream-full build"
sha256sum "$ko"
[[ $(modinfo -F vermagic "$ko") == "$k "* ]]
modinfo -F parm "$ko" | grep '^scan_pm_guard:' >/dev/null
modinfo -F alias "$ko" | grep -i 'v024cdB723' >/dev/null

# Freeze exactly the patched source that went into this module. Never ship
# generated .mod.c, objects, build paths, credentials, or a git checkout.
tree="$work/dkms/usr/src/$name-43.1"
mkdir -p "$tree"
for f in "$src"/*.[ch]; do
    [[ $f == *.mod.c ]] || install -m 0644 "$f" "$tree/"
done
(
    cd "$tree"
    sha256sum -- *.[ch] > sources.sha256
    sha256sum sources.sha256
    echo '71b9f306699683e137144abb73ffcb0381305684908cc198331c4f21194ebb07  sources.sha256' | sha256sum -c -
)
install -m 0644 "$src/Kbuild" "$dir/dkms.conf" "$dir/../../scripts/lib/modversions-crc.sh" "$tree/"
install -m 0755 "$dir/build-dkms" "$dir/available" "$tree/"
install -D -m 0644 "$dir/../../LICENSE" "$work/dkms/usr/share/doc/$name-dkms/copyright"

# Common owns only the firmware and policy for a clean install. Never make
# apt replace the single-ABI legacy package to satisfy an upgrade.
for f in lib/firmware/rtw88/rtw8723b_fw.bin etc/modprobe.d/{qm1-rtl8723bs-fallback,qm1-rtw88-8723bs}.conf; do
    install -D -m 0644 "$work/v1/$f" "$work/common/$f"
done
(cd "$work/common" && echo '9ed919e9a6977b3d0cb05e7bbf5e8b1bd8edb20db6d4bc1b279273aa333ab9e4  lib/firmware/rtw88/rtw8723b_fw.bin' | sha256sum -c -)
install -D -m 0644 "$ko" "$work/modules/$relative"

make_pkg() {
    local root="$work/$1" pkg="$2" deps="$3" summary="$4"
    mkdir -p "$root/DEBIAN"
    cat > "$root/DEBIAN/control" <<EOF
Package: $pkg
Version: $version
Section: kernel
Priority: optional
Architecture: amd64
Maintainer: QM1 Debian Maintainers
Depends: $deps
Description: $summary
EOF
    (cd "$root" && find . -type f ! -path './DEBIAN/*' -printf '%P\0' | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
    dpkg-deb --root-owner-group -Zxz -z3 --build "$root" "$out/${pkg}_${version}_amd64.deb"
}

mkdir -p "$work"/{common,modules,dkms}/DEBIAN
install -m 0755 "$dir/common.preinst" "$work/common/DEBIAN/preinst"
printf '%s\n' /etc/modprobe.d/{qm1-rtl8723bs-fallback,qm1-rtw88-8723bs}.conf > "$work/common/DEBIAN/conffiles"
for step in preinst postinst postrm; do
    sed "s/@ABI@/$k/g" "$dir/modules.$step" > "$work/modules/DEBIAN/$step"
    chmod 0755 "$work/modules/DEBIAN/$step"
done
for step in postinst prerm; do
    install -m 0755 "$dir/dkms.$step" "$work/dkms/DEBIAN/$step"
done
base="$name-common (= $version) | $name"
make_pkg common "$name-common" 'kmod' 'QM1 RTL8723BS firmware and modprobe policy (fresh installs)'
make_pkg modules "$name-modules-$k" "$base, kmod, linux-image-$k | linux-image-$k-unsigned" "QM1 RTL8723BS prebuilt driver for $k only"
make_pkg dkms "$name-dkms" "$base, kmod, dkms (>= 3.2.2), gcc-14, make, binutils" 'QM1 RTL8723BS optional DKMS provider for Debian 13 amd64'
(
    cd "$out"
    sha256sum -- ./*.deb > SHA256SUMS
)
