#!/usr/bin/env python3
"""Flash a compiled STM32MP1 Yocto image onto an SD card.

Locates the .wic image produced by bitbake under the deploy/images/<machine>
directory and writes it to a block device, using bmaptool when a .bmap file
is available (falls back to dd otherwise).
"""

import argparse
import glob
import json
import os
import re
import subprocess
import sys

DEFAULT_MACHINE = "stm32mp15-disco-oss"
DEFAULT_IMAGE_NAME = "core-image-base"


def find_repo_root():
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def find_deploy_dir(build_dir, machine):
    deploy_dir = os.path.join(build_dir, "tmp-glibc", "deploy", "images", machine)
    if not os.path.isdir(deploy_dir):
        sys.exit(f"error: deploy directory not found: {deploy_dir}\n"
                  "Has the image been built with bitbake yet?")
    return deploy_dir


def find_wic_image(deploy_dir, image_name):
    # Prefer the stable, non-timestamped symlink bitbake maintains.
    stable = os.path.join(deploy_dir, f"{image_name}-{os.path.basename(deploy_dir)}.rootfs.wic")
    if os.path.exists(stable):
        return os.path.realpath(stable)

    candidates = sorted(
        glob.glob(os.path.join(deploy_dir, f"{image_name}*.rootfs*.wic")),
        key=os.path.getmtime,
        reverse=True,
    )
    if not candidates:
        sys.exit(f"error: no .wic image found for '{image_name}' in {deploy_dir}")
    return candidates[0]


def find_bmap_file(wic_path):
    bmap_path = wic_path + ".bmap"
    return bmap_path if os.path.exists(bmap_path) else None


def get_root_device():
    """Return the underlying whole-disk device backing '/', to guard against flashing it."""
    try:
        root_source = subprocess.check_output(["findmnt", "-n", "-o", "SOURCE", "/"], text=True).strip()
        pkname = subprocess.check_output(["lsblk", "-ndo", "PKNAME", root_source], text=True).strip()
    except (subprocess.CalledProcessError, FileNotFoundError):
        return None
    if pkname:
        return f"/dev/{pkname}"
    # root_source is already a whole disk (no partition), e.g. a partitionless setup.
    return root_source or None


def list_disks(exclude_device=None):
    """Return whole-disk block devices as dicts with name/size/model/tran, excluding the system disk."""
    try:
        out = subprocess.check_output(
            ["lsblk", "-J", "-b", "-o", "NAME,SIZE,MODEL,TRAN,RM,TYPE"], text=True
        )
    except (subprocess.CalledProcessError, FileNotFoundError) as exc:
        sys.exit(f"error: could not list block devices: {exc}")

    root_device = get_root_device()
    disks = []
    for entry in json.loads(out).get("blockdevices", []):
        if entry.get("type") != "disk":
            continue
        name = f"/dev/{entry['name']}"
        if root_device and os.path.realpath(name) == os.path.realpath(root_device):
            continue
        disks.append(entry)
    return disks


def format_size(num_bytes):
    try:
        num_bytes = float(num_bytes)
    except (TypeError, ValueError):
        return "?"
    for unit in ("B", "KB", "MB", "GB", "TB"):
        if num_bytes < 1024:
            return f"{num_bytes:.1f}{unit}"
        num_bytes /= 1024
    return f"{num_bytes:.1f}PB"


def choose_device():
    disks = list_disks()
    if not disks:
        sys.exit("error: no candidate disks found (system disk excluded)")

    print("Available disks:")
    for i, d in enumerate(disks):
        name = f"/dev/{d['name']}"
        size = format_size(d.get("size"))
        model = d.get("model") or ""
        tran = d.get("tran") or ""
        removable = "removable" if d.get("rm") else ""
        tags = ", ".join(t for t in (tran, removable) if t)
        print(f"  [{i}] {name:<14} {size:>10}  {model} ({tags})".rstrip())

    while True:
        reply = input("Select disk number to flash (or 'q' to quit): ").strip()
        if reply.lower() in ("q", "quit"):
            sys.exit("Aborted.")
        if reply.isdigit() and 0 <= int(reply) < len(disks):
            return f"/dev/{disks[int(reply)]['name']}"
        print("Invalid selection.")


def confirm_device(device, assume_yes):
    if not os.path.exists(device):
        sys.exit(f"error: device {device} does not exist")

    if not re.match(r"^/dev/(sd[a-z]|mmcblk\d|nvme\d+n\d+)$", device):
        sys.exit(f"error: '{device}' does not look like a whole-disk device "
                  "(expected e.g. /dev/sdb or /dev/mmcblk0, not a partition)")

    root_device = get_root_device()
    if root_device and os.path.realpath(device) == os.path.realpath(root_device):
        sys.exit(f"error: refusing to flash {device} — it appears to be your system disk")

    print("--- lsblk ---")
    subprocess.run(["lsblk", device], check=False)
    print("-------------")

    if assume_yes:
        return

    reply = input(f"This will ERASE ALL DATA on {device}. Type 'yes' to continue: ")
    if reply.strip().lower() != "yes":
        sys.exit("Aborted.")


def unmount_partitions(device):
    try:
        out = subprocess.check_output(
            ["lsblk", "-ln", "-o", "NAME,MOUNTPOINT", device], text=True
        )
    except subprocess.CalledProcessError:
        return
    for line in out.splitlines():
        parts = line.split(None, 1)
        if len(parts) == 2:
            name, mountpoint = parts
            part_dev = f"/dev/{name}"
            print(f"Unmounting {part_dev} ({mountpoint})")
            subprocess.run(["sudo", "umount", part_dev], check=False)


def flash_with_bmaptool(wic_path, bmap_path, device):
    print(f"Flashing with bmaptool: {wic_path} -> {device}")
    cmd = ["sudo", "bmaptool", "copy", f"--bmap={bmap_path}", wic_path, device]
    subprocess.run(cmd, check=True)


def flash_with_dd(wic_path, device):
    print(f"Flashing with dd: {wic_path} -> {device}")
    cmd = ["sudo", "dd", f"if={wic_path}", f"of={device}", "bs=4M", "conv=fdatasync", "status=progress"]
    subprocess.run(cmd, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("device", nargs="?",
                         help="Target SD card block device, e.g. /dev/sdb. "
                              "If omitted, lists available disks to choose from interactively.")
    parser.add_argument("--machine", default=DEFAULT_MACHINE,
                         help=f"Yocto MACHINE name (default: {DEFAULT_MACHINE})")
    parser.add_argument("--image-name", default=DEFAULT_IMAGE_NAME,
                         help=f"Image recipe name (default: {DEFAULT_IMAGE_NAME})")
    parser.add_argument("--build-dir", default=os.path.join(find_repo_root(), "build"),
                         help="Path to the Yocto build directory (default: <repo>/build)")
    parser.add_argument("--image", help="Explicit path to a .wic image (skips auto-detection)")
    parser.add_argument("--no-bmaptool", action="store_true",
                         help="Force plain dd even if a .bmap file is available")
    parser.add_argument("-y", "--yes", action="store_true",
                         help="Do not prompt for confirmation before flashing")
    args = parser.parse_args()

    if os.geteuid() == 0:
        sys.exit("error: run this script as your normal user, not root (it will sudo when needed)")

    if args.image:
        wic_path = args.image
        if not os.path.exists(wic_path):
            sys.exit(f"error: image not found: {wic_path}")
    else:
        deploy_dir = find_deploy_dir(args.build_dir, args.machine)
        wic_path = find_wic_image(deploy_dir, args.image_name)

    print(f"Image: {wic_path}")

    device = args.device or choose_device()

    confirm_device(device, args.yes)
    unmount_partitions(device)

    bmap_path = None if args.no_bmaptool else find_bmap_file(wic_path)
    try:
        if bmap_path:
            flash_with_bmaptool(wic_path, bmap_path, device)
        else:
            flash_with_dd(wic_path, device)
    except subprocess.CalledProcessError as exc:
        sys.exit(f"error: flashing failed: {exc}")

    subprocess.run(["sync"], check=False)
    print(f"Done. You can safely remove {device} now.")


if __name__ == "__main__":
    main()
