#!/bin/sh
# Debian-Installer late_command: install board packages into /target. Account
# creation, partition confirmation and EFI installation stay with upstream d-i.
set -eu
TARGET=/target
MEDIA=/cdrom
grep -qs " $TARGET " /proc/mounts || { echo 'target root is not mounted' >&2; exit 1; }
test -f "$MEDIA/qm1/installer-version" || exit 1
mkdir -p "$TARGET/media/qm1-installer"
mount --bind "$MEDIA" "$TARGET/media/qm1-installer"
cleanup() {
    rm -f "$TARGET/etc/apt/sources.list.d/qm1-installer-local.list"
    umount "$TARGET/media/qm1-installer"
}
trap cleanup EXIT
printf 'deb [trusted=yes] file:/media/qm1-installer/qm1/packages ./\n' \
    > "$TARGET/etc/apt/sources.list.d/qm1-installer-local.list"
in-target --pass-stdout apt-get -o Dir::Etc::sourcelist=sources.list.d/qm1-installer-local.list \
    -o Dir::Etc::sourceparts=- update
# Installer-only default, not a board-package upgrade policy. Leave existing
# installations, local timing policies and alternate boot loaders alone.
install_menu_default() {
    defaults=$TARGET/etc/default
    dropins=$defaults/grub.d
    menu=$dropins/10-qm1-menu.cfg
    for existing in "$TARGET/etc/qm1-installation" \
        "$TARGET/var/lib/dpkg/info/qm1-board-support.list" "$menu"; do
        if [ -e "$existing" ] || [ -L "$existing" ]; then return 0; fi
    done
    [ -f "$defaults/grub" ] && [ ! -L "$defaults/grub" ] &&
        [ ! -L "$dropins" ] && [ -x "$TARGET/usr/sbin/update-grub" ] || return 0
    for cfg in "$dropins"/*.cfg; do
        if [ -L "$cfg" ]; then return 0; fi
        [ -f "$cfg" ] || continue
        if grep -Eq '^[[:space:]]*(export[[:space:]]+)?GRUB_(HIDDEN_)?TIMEOUT' "$cfg"; then return 0; fi
    done
    mkdir -p "$dropins"
    # The board postinst below already runs update-grub. Do not change the
    # selected kernel, Advanced menu, recovery entries or recordfail policy.
    ( set -C; cat > "$menu" <<'MENU'
# Only shorten Debian's uncustomized normal timeout. Later drop-ins win.
if [ "${GRUB_TIMEOUT-}" = 5 ] && [ -z "${GRUB_TIMEOUT_STYLE-}" ] &&
    [ -z "${GRUB_HIDDEN_TIMEOUT-}" ]; then
    GRUB_TIMEOUT_STYLE=menu
    GRUB_TIMEOUT=2
fi
MENU
    )
}
install_menu_default
in-target --pass-stdout env DEBIAN_FRONTEND=noninteractive apt-get -y --no-install-recommends \
    -o Dir::Etc::sourcelist=sources.list.d/qm1-installer-local.list \
    -o Dir::Etc::sourceparts=- install qm1-board-support
printf 'source=Debian-Installer\n' > "$TARGET/etc/qm1-installation"
echo 'QM1 board support installed through Debian-Installer'
