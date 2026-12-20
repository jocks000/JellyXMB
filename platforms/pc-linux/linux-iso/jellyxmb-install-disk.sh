#!/bin/bash
set -euo pipefail

DEV="${1:-}"
if [ -z "$DEV" ] || [ ! -b "$DEV" ]; then
    echo "ERROR: Invalid target block device: $DEV"
    exit 1
fi

SRC=""
for cand in /run/live/medium /lib/live/mount/medium /cdrom; do
    if [ -f "$cand/live/filesystem.squashfs" ]; then
        SRC="$cand"
        break
    fi
done
if [ -z "$SRC" ]; then
    echo "ERROR: Live medium (/live/filesystem.squashfs) not found."
    exit 1
fi

SIZE_BYTES=$(blockdev --getsize64 "$DEV")
MIN_BYTES=$((5600 * 1024 * 1024))
if [ "$SIZE_BYTES" -lt "$MIN_BYTES" ]; then
    echo "ERROR: Target disk must be at least 5.6 GB (5 Go OS + user data partition)."
    exit 1
fi

echo "PROGRESS:5:Unmounting existing partitions on $DEV..."
for p in $(lsblk -ln -o PATH "$DEV" | tail -n +2); do
    umount -f "$p" 2>/dev/null || true
done
swapoff -a 2>/dev/null || true

echo "PROGRESS:12:Creating GPT table (1 Go EFI + 4 Go OS + User Data partition)..."
wipefs -a "$DEV" >/dev/null 2>&1 || true
parted -s "$DEV" mklabel gpt
parted -s -a optimal "$DEV" mkpart JELLYXMB_EFI fat32 1MiB 1025MiB
parted -s "$DEV" set 1 esp on
parted -s "$DEV" set 1 boot on
parted -s -a optimal "$DEV" mkpart JELLYXMB_OS ext4 1025MiB 5121MiB
parted -s -a optimal "$DEV" mkpart JELLYXMB_USER ext4 5121MiB 100%
partprobe "$DEV" 2>/dev/null || true
udevadm settle 2>/dev/null || sleep 2

case "$DEV" in
    *nvme*|*mmcblk*|*loop*)
        P1="${DEV}p1"
        P2="${DEV}p2"
        P3="${DEV}p3"
        ;;
    *)
        P1="${DEV}1"
        P2="${DEV}2"
        P3="${DEV}3"
        ;;
esac

for i in 1 2 3 4 5; do
    [ -b "$P1" ] && [ -b "$P2" ] && [ -b "$P3" ] && break
    sleep 1
done
if [ ! -b "$P1" ] || [ ! -b "$P2" ] || [ ! -b "$P3" ]; then
    echo "ERROR: Partitions $P1 / $P2 / $P3 did not appear."
    exit 1
fi

echo "PROGRESS:22:Formatting 1 Go EFI (FAT32), 4 Go OS (ext4), and User Data (ext4 persistence)..."
mkfs.vfat -F 32 -n JELLYXMB_EFI "$P1" >/dev/null
mkfs.ext4 -F -m 0 -L JELLYXMB_OS "$P2" >/dev/null
mkfs.ext4 -F -m 0 -L persistence "$P3" >/dev/null

MNT_EFI="/tmp/jellyxmb_inst_efi"
MNT_OS="/tmp/jellyxmb_inst_os"
MNT_USR="/tmp/jellyxmb_inst_usr"
MNT_IMG="/tmp/jellyxmb_inst_efiimg"
mkdir -p "$MNT_EFI" "$MNT_OS" "$MNT_USR" "$MNT_IMG"

cleanup() {
    umount "$MNT_IMG" 2>/dev/null || true
    umount "$MNT_EFI" 2>/dev/null || true
    umount "$MNT_OS" 2>/dev/null || true
    umount "$MNT_USR" 2>/dev/null || true
    rmdir "$MNT_IMG" "$MNT_EFI" "$MNT_OS" "$MNT_USR" 2>/dev/null || true
}
trap cleanup EXIT

mount "$P1" "$MNT_EFI"
mount "$P2" "$MNT_OS"
mount "$P3" "$MNT_USR"

echo "PROGRESS:28:Configuring writable user persistence partition (Movies, TVShows, Music, Apps)..."
printf "/ union\n" > "$MNT_USR/persistence.conf"

echo "PROGRESS:34:Installing UEFI GRUB bootloader on 1 Go EFI partition..."
mkdir -p "$MNT_EFI/EFI/BOOT" "$MNT_EFI/EFI/debian" "$MNT_EFI/boot/grub" "$MNT_EFI/live"
if [ -f "$SRC/boot/grub/efi.img" ]; then
    mount -o loop,ro "$SRC/boot/grub/efi.img" "$MNT_IMG" 2>/dev/null || true
    if [ -d "$MNT_IMG/EFI" ]; then
        cp -r "$MNT_IMG/EFI/"* "$MNT_EFI/EFI/" 2>/dev/null || true
    fi
    umount "$MNT_IMG" 2>/dev/null || true
fi
if [ -d "$SRC/EFI" ]; then
    cp -r "$SRC/EFI/"* "$MNT_EFI/EFI/" 2>/dev/null || true
fi
if [ -d "$SRC/boot/grub" ]; then
    cp -r "$SRC/boot/grub/"* "$MNT_EFI/boot/grub/" 2>/dev/null || true
    rm -f "$MNT_EFI/boot/grub/efi.img"
fi

if [ -f "$MNT_EFI/EFI/boot/bootx64.efi" ] && [ ! -f "$MNT_EFI/EFI/BOOT/BOOTX64.EFI" ]; then
    cp "$MNT_EFI/EFI/boot/bootx64.efi" "$MNT_EFI/EFI/BOOT/BOOTX64.EFI"
fi
if [ -f "$MNT_EFI/EFI/boot/grubx64.efi" ] && [ ! -f "$MNT_EFI/EFI/BOOT/grubx64.efi" ]; then
    cp "$MNT_EFI/EFI/boot/grubx64.efi" "$MNT_EFI/EFI/BOOT/grubx64.efi"
fi

echo "PROGRESS:42:Copying Linux kernel and initrd to 1 Go EFI partition..."
cp "$SRC/live/vmlinuz" "$MNT_EFI/live/vmlinuz"
cp "$SRC/live/initrd.img" "$MNT_EFI/live/initrd.img"

cat > "$MNT_EFI/boot/grub/grub.cfg" << 'EOF'
set timeout=3
set default=0

menuentry "JellyXMBOS 1080p (KDE Plasma + JellyXMB + Persistent User Data)" {
    search --no-floppy --label --set=root JELLYXMB_EFI
    linux /live/vmlinuz boot=live components persistence quiet splash
    initrd /live/initrd.img
}

menuentry "JellyXMBOS 1080p (Safe Graphics)" {
    search --no-floppy --label --set=root JELLYXMB_EFI
    linux /live/vmlinuz boot=live components persistence nomodeset
    initrd /live/initrd.img
}
EOF
cp "$MNT_EFI/boot/grub/grub.cfg" "$MNT_EFI/EFI/BOOT/grub.cfg"
cp "$MNT_EFI/boot/grub/grub.cfg" "$MNT_EFI/EFI/debian/grub.cfg"

echo "PROGRESS:50:Copying JellyXMBOS system image to 4 Go partition..."
mkdir -p "$MNT_OS/live"
cp "$SRC/live/filesystem.squashfs" "$MNT_OS/live/filesystem.squashfs"

echo "PROGRESS:88:Copying JellyXMB 1080p KDE overlay..."
if [ -f "$SRC/live/99-jellyxmb.squashfs" ]; then
    cp "$SRC/live/99-jellyxmb.squashfs" "$MNT_OS/live/99-jellyxmb.squashfs"
fi

echo "PROGRESS:94:Flushing buffers and registering UEFI boot entry..."
sync
if command -v efibootmgr >/dev/null 2>&1 && [ -d /sys/firmware/efi ]; then
    efibootmgr -c -d "$DEV" -p 1 -L "JellyXMBOS 1080p" -l '\EFI\BOOT\BOOTX64.EFI' >/dev/null 2>&1 || true
fi

echo "PROGRESS:100:Done! Installed on $DEV (1 Go EFI + 4 Go OS + User Data partition)."
