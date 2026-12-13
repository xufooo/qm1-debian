#!/usr/bin/env bash
# Integration test only: uses real dpkg + DKMS in a disposable Actions
# container. Do not run on a board or a development host.
set -euo pipefail
export LC_ALL=C DEBIAN_FRONTEND=noninteractive
[[ ${GITHUB_ACTIONS:-} == true && -e /.dockerenv && $EUID == 0 ]] || exit 2
[[ ! -e /sys/module/rtw88_qm1 && ! -e /var/lib/dpkg/info/qm1-rtw88-8723bs.list ]] || exit 2
cd "$(dirname "$0")/../.."
a=${1:?primary ABI}
[[ $a =~ ^6\.12\.[0-9]+\+deb13-amd64$ ]]
name=qm1-rtw88-8723bs
out=build/rtw88-abi
in=build/rtw88-module
mkdir -p "$out"
# Release lock for #43. Hashing the ordered sha256sum list pins both the
# filenames and their contents; the original build script pins the manifest.
sha256sum -c - <<'LOCK'
772d99ca0f7d968ea1dd0647c74056be840ff87ee20a626b15516bc76eb26571  scripts/build-rtw88-8723bs-module.sh
2ee62db6e37b89838003e3d6923d8bcb462eaf766d47b86ee7531ef465320c92  scripts/fetch-rtw8723b-firmware.sh
cc7fd87051738cc145da21cd62884197b257972e10817b1773ba6dce2cc9683c  scripts/lib/patch-tree.sh
LOCK
sha256sum -- patches/rtw88-upstream/*.patch > build/abi-patches.sha256
echo '5e8c0a4f2d2169640f46eb7262b9367f7ece5d1c8c4f835eaed73cbc687f907f  build/abi-patches.sha256' | sha256sum -c -
echo "PASS #43: 33 ordered patches, upstream-full build, patch walker and firmware fetch unchanged"
bash packaging/rtw88/package.sh "$a" "$in" "$out"
# Check the real #43 header, then deliberately break disposable copies.
# Use the same separate bash and conditional function call as the builder.
source packaging/rtw88/tx-timeout.sh
header="$in/rtw88-build/module-upstream-full/tx.h"
probe() {
    bash -c 'check() { assert_tx_probe_timeout "$1"; :; }; check "$1" || exit 2' _ "$1"
}
probe "$header"
for variant in short absent duplicate; do
    bad="build/tx-$variant.h"
    case "$variant" in
        short) sed 's/msecs_to_jiffies(2500)/msecs_to_jiffies(500)/' "$header" > "$bad" ;;
        absent) sed '/RTW_TX_PROBE_TIMEOUT_LONG/d' "$header" > "$bad" ;;
        duplicate) cat "$header" "$header" > "$bad" ;;
    esac
    if probe "$bad" > build/abi-negative.log 2>&1; then exit 1; fi
    grep -Fq 'Invalid RTW_TX_PROBE_TIMEOUT_LONG' build/abi-negative.log
    echo "PASS rejected $variant timeout header"
done
# Use a distinct Debian ABI with both signed image and matching headers;
# a copied or renamed .ko is not a two-kernel test.
b=
while read -r abi; do
    [[ $abi != "$a" ]] || continue
    if apt-cache show "linux-image-$abi" >/dev/null 2>&1; then
        b=$abi
        break
    fi
done < <(apt-cache pkgnames linux-headers- | sed -nE 's/^linux-headers-(6\.12\.[0-9]+\+deb13-amd64)$/\1/p' | sort -Vru)
[[ -n $b ]] || { echo 'A second real Debian 13 kernel ABI is required' >&2; exit 1; }
echo "Testing two kernel ABIs: $a $b"
apt-get install -y -qq --no-install-recommends "linux-image-$a" "linux-image-$b" \
    "linux-headers-$b" dkms openssl
for k in "$a" "$b"; do
    test "$(dpkg-query -W -f='${Version}' "linux-image-$k")" = \
         "$(dpkg-query -W -f='${Version}' "linux-headers-$k")"
done
bash scripts/build-rtw88-8723bs-module.sh --source upstream-full --kver "$b" \
    --upstream-tree "$in/rtw88-build/linux-upstream" \
    --firmware-dir "$in/rtw88-build/firmware" \
    --out-dir build/rtw88-secondary
bash packaging/rtw88/package.sh "$b" build/rtw88-secondary build/rtw88-secondary-abi
# Check the DKMS inputs are byte-identical despite separate kernel builds.
for d in "$out" build/rtw88-secondary-abi; do
    dpkg-deb -x "$d/${name}-dkms_"*.deb "$d-check"
done
diff -qr "$out-check/usr/src" build/rtw88-secondary-abi-check/usr/src
cp build/rtw88-secondary-abi/"$name-modules-$b"_*.deb "$out/"
(cd "$out" && sha256sum -- ./*.deb > SHA256SUMS && sha256sum -c SHA256SUMS)

legacy="$in/${name}_${a}_amd64.deb"
common=("$out/${name}-common_"*.deb)
optional=("$out/${name}-dkms_"*.deb)
prebuilt() { dpkg -i "$out/$name-modules-$1"_*.deb; }
module_path() { modinfo -k "$1" -n rtw88_qm1; }
hash() { sha256sum "$(module_path "$1")" | cut -d' ' -f1; }
check() {
    local k=$1 path
    path=$(module_path "$k")
    [[ -f $path && $(modinfo -F vermagic "$path") == "$k "* ]]
    [[ $(find "/lib/modules/$k" -name 'rtw88_qm1.ko*' | wc -l) == 1 ]]
    modprobe -S "$k" -b --show-depends sdio:c00v024CdB723 | grep -F 'rtw88_qm1.ko' >/dev/null
    echo "PASS ABI $k -> $path"
}
reject() {
    local expected=$1 status=0
    shift
    "$@" > build/abi-rejection.log 2>&1 || status=$?
    cat build/abi-rejection.log
    [[ $status -ne 0 ]]
    grep -Fq "$expected" build/abi-rejection.log
}
# Only the extracted test copy is altered, never the package or build tree.
(
    cd "$out-check/usr/src/$name-43.1"
    printf '\n/* test only */\n' >> tx.h
    if ./build-dkms "$a" > negative.log 2>&1; then exit 1; fi
    grep -Fq '#43 source mismatch; refusing DKMS build' negative.log
    test ! -e rtw88_qm1.ko
    echo "PASS DKMS refused changed #43 source before make"
)
# Migration: no upgrade, eviction or silent shadowing of the v1 owner.
dpkg -i "$legacy"
old=$(hash "$a")
prebuilt "$b"
reject 'Keep the installed v1 package' dpkg -i "${common[0]}"
reject 'refusing to overwrite' prebuilt "$a"
check "$a"; check "$b"
[[ $(hash "$a") == "$old" ]]
dpkg-query -L "$name" | grep -F 'rtw88_qm1.ko'
echo 'PASS legacy owner and original hash retained'
# Fresh path, no legacy dependency. Exercise reverse order and reinstall.
dpkg --purge "$name-modules-$b" "$name"
dpkg -i "${common[0]}"
prebuilt "$b"; prebuilt "$a"; prebuilt "$a"
check "$b"; check "$a"
[[ $(hash "$a") == "$old" ]]
bh=$(hash "$b")
dpkg -i "${optional[0]}"
dkms autoinstall -k "$a"
check "$a"; check "$b"
[[ $(hash "$a") == "$old" && $(hash "$b") == "$bh" ]]
echo 'PASS two prebuilt providers, DKMS installed last'
# DKMS was built, but a package arrived before its install. PRE_INSTALL
# must reject this even when DKMS has no need to run make again.
dpkg --purge "$name-modules-$b"
dkms build -m "$name" -v 43.1 -k "$b"
prebuilt "$b"
reject 'pre_install failed' dkms install -m "$name" -v 43.1 -k "$b"
check "$b"; [[ $(hash "$b") == "$bh" ]]
echo 'PASS late collision rejected before original-module archival'
dpkg --purge "$name-modules-$b"
dkms autoinstall -k "$b"
check "$b"
[[ $(module_path "$b") == */updates/dkms/* ]]
dh=$(hash "$b")
reject 'refusing to overwrite' prebuilt "$b"
check "$b"; check "$a"
[[ $(hash "$b") == "$dh" && $(hash "$a") == "$old" ]]
echo 'PASS DKMS first, conflicting prebuilt rejected'
dpkg --purge "$name-dkms"
check "$a"
[[ $(hash "$a") == "$old" ]]
if module_path "$b" >/dev/null 2>&1; then exit 1; fi
prebuilt "$b"
check "$b"
[[ $(hash "$b") == "$bh" ]]
test -z "$(dpkg --audit)"
echo "PASS verified $a + $b, legacy migration, both orders, conflict rejection and removal"
