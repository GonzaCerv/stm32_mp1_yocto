# STM32MP1 Yocto "Hello World" Demo

## About

This project builds a **minimal** OpenEmbedded/Yocto Linux image for the STM32MP157F‑DK2 Discovery board, adds a tiny custom `helloworld` console application, and flashes the result to an SD card.

It exists as a lean end-to-end reference for the STM32MP15 BSP: instead of ST's full "OpenSTLinux Weston" distro (which pulls in Wayland, Qt, and other heavy components), it builds `core-image-base` — the smallest image actually validated for this board/layer combination — and demonstrates how to add your own application on top of it via a custom layer and recipe.

The demo app is a single C program that prints `Hello, World!` to the console, optionally started automatically at boot via a sysvinit init script. Everything is done on Ubuntu (20.04/22.04/24.04).

Layers used:
- **poky** (Yocto core, branch `scarthgap` = Yocto 5.0 LTS)
- **meta-openembedded** (`meta-oe`, `meta-python`, `meta-perl` — dependencies)
- **meta-st-stm32mp-oss** — ST's *open-source-only* BSP layer (no proprietary/EULA blobs), which supports the DK2 board as machine `stm32mp15-disco-oss`
- **meta-helloworld** — this project's own application layer, containing the `helloworld` recipe

---

## How to build

### 1. Prerequisites (Ubuntu)

```bash
sudo apt update
sudo apt install -y gawk wget git diffstat unzip texinfo gcc build-essential \
  chrpath socat cpio python3 python3-pip python3-pexpect xz-utils debianutils \
  iputils-ping python3-git python3-jinja2 python3-subunit zstd liblz4-tool \
  file locales libacl1 libncurses5-dev pylint xterm python3-distutils \
  minicom picocom bmap-tools
sudo locale-gen en_US.UTF-8
```

- You need **~100 GB free disk space** and ideally **8+ GB RAM** — the build compiles a toolchain, kernel, U-Boot, TF-A, and OP-TEE from source.
- `minicom`/`picocom` are for the serial console; `bmap-tools` is used by the flashing script.
- Do **not** build as root.

### 2. Set up the build environment

The layers already live under [layers/](../layers/) in this repo (`poky`, `meta-openembedded`, `meta-st-stm32mp-oss`, `meta-helloworld`). From the repo root:

```bash
cd layers
source poky/oe-init-build-env ../build
```

This drops you into `build/` with `conf/local.conf` and `conf/bblayers.conf` already generated for this project. Verify the layers are registered:

```bash
bitbake-layers show-layers
```

Expected list: `meta` (poky), `meta-poky`, `meta-yocto-bsp`, `meta-oe`, `meta-python`, `meta-perl`, `meta-st-stm32mp-oss`, `meta-helloworld`.

Key settings already present in [build/conf/local.conf](../build/conf/local.conf):

```
MACHINE = "stm32mp15-disco-oss"
DISTRO = "nodistro"
PACKAGE_CLASSES = "package_ipk"
```

`stm32mp15-disco-oss` covers both STM32MP157C‑DK2 and STM32MP157F‑DK2 boards.

### 3. Build the image

On Ubuntu 24.04, BitBake needs unprivileged user namespaces, which AppArmor restricts by default. Enable them first (resets on reboot — see Troubleshooting for a permanent fix):

```bash
sudo sysctl kernel.apparmor_restrict_unprivileged_userns=0
```

Build the `hello_world` image — an alias image recipe (`layers/meta-helloworld/recipes-images/images/hello_world_1.0.bb`) that just `require`s `core-image-base.bb` and appends the `helloworld` app, so you get a base image with the sample already installed without hand-editing `local.conf` (not `core-image-minimal` — see Troubleshooting for why):

```bash
bitbake hello_world
```

Building bare `core-image-base` still works too (it just won't include `helloworld`):

```bash
bitbake core-image-base
```

The first build takes a long time (1–4+ hours) since it compiles the cross toolchain, U-Boot, TF-A, the Linux kernel, and the whole root filesystem. Output images land in:

```
build/tmp-glibc/deploy/images/stm32mp15-disco-oss/
```

(This BSP layer uses a custom `TMPDIR` of `tmp-glibc/` instead of the default `tmp/`.) The file to flash is the `.wic` image, e.g. `hello_world-stm32mp15-disco-oss.rootfs.wic`.

---

## How to flash

Use the [scripts/flash_sd.py](../scripts/flash_sd.py) helper from the repo root — it auto-locates the built `.wic` image and uses `bmaptool` when available, falling back to `dd`. Since you built the `hello_world` image (not `core-image-base`), pass its name explicitly:

```bash
python3 scripts/flash_sd.py --image-name hello_world
```

Run without a device argument to get an interactive list of block devices to pick from, or pass the target device explicitly (this is destructive — double-check the device):

```bash
python3 scripts/flash_sd.py --image-name hello_world /dev/sdX
```

Useful options:

```bash
python3 scripts/flash_sd.py --help
```

- `--machine` — Yocto MACHINE name (default: `stm32mp15-disco-oss`)
- `--image-name` — image recipe name (default: `core-image-base`)
- `--build-dir` — path to the build directory (default: `<repo>/build`)
- `--image` — explicit path to a `.wic` image, skipping auto-detection
- `--no-bmaptool` — force plain `dd` even if a `.bmap` file exists
- `-y`/`--yes` — skip the confirmation prompt

### Boot the board and open the serial console

1. Insert the SD card into the STM32MP157F‑DK2 (microSD slot on the daughter board).
2. Make sure the boot switches (SW1) are set to boot from SD, not eMMC.
3. Connect a micro‑USB cable from your PC to the **ST‑LINK/USART** connector (CN11) — this exposes a USB‑serial console.
4. Find the serial device (usually `/dev/ttyACM0`):

```bash
dmesg | grep tty
```

5. Open a terminal at 115200 baud:

```bash
sudo minicom -b 115200 -D /dev/ttyACM0
```

6. Power on (or reset) the board. You'll see TF‑A → U‑Boot → Linux kernel boot logs, ending in a login prompt (root, no password, auto‑login by default on `core-image-base`).

### Run the hello world program

At the console (serial, or `ssh root@<board-ip>` if networking is enabled):

```bash
helloworld
```

Expected output: `Hello, World!`

If the init script is enabled (it is, by default — see below), the message also prints automatically during boot, before the login prompt.

---

## Key files and their location

| Path | Purpose |
|---|---|
| [layers/meta-helloworld/](../layers/meta-helloworld/) | Custom application layer for this demo — never edit the BSP layers directly, add apps here |
| [layers/meta-helloworld/recipes-example/helloworld/helloworld_1.0.bb](../layers/meta-helloworld/recipes-example/helloworld/helloworld_1.0.bb) | BitBake recipe: compiles `helloworld.c`, installs the binary to `/usr/bin/helloworld`, and registers the sysvinit start-up script |
| [layers/meta-helloworld/recipes-example/helloworld/files/helloworld.c](../layers/meta-helloworld/recipes-example/helloworld/files/helloworld.c) | The C source — prints `Hello, World!` |
| [layers/meta-helloworld/recipes-example/helloworld/files/helloworld.sh](../layers/meta-helloworld/recipes-example/helloworld/files/helloworld.sh) | sysvinit init script (`inherit update-rc.d`) that runs `helloworld` automatically at boot |
| [layers/meta-helloworld/recipes-images/images/hello_world_1.0.bb](../layers/meta-helloworld/recipes-images/images/hello_world_1.0.bb) | Image alias recipe: `require`s `core-image-base.bb` and appends `helloworld`, so `bitbake hello_world` builds this demo directly |
| [layers/meta-st-stm32mp-oss/](../layers/meta-st-stm32mp-oss/) | ST's open-source BSP layer for the STM32MP15 family (machine `stm32mp15-disco-oss`) |
| [layers/poky/](../layers/poky/), [layers/meta-openembedded/](../layers/meta-openembedded/) | Yocto core and OE dependency layers (`meta-oe`, `meta-python`, `meta-perl`) |
| [build/conf/local.conf](../build/conf/local.conf) | Build configuration: `MACHINE`, `DISTRO`, `PACKAGE_CLASSES` |
| [build/conf/bblayers.conf](../build/conf/bblayers.conf) | List of layers included in the build |
| `build/tmp-glibc/deploy/images/stm32mp15-disco-oss/` | Build output — kernel, U-Boot, TF-A, and the flashable `.wic` image |
| [scripts/flash_sd.py](../scripts/flash_sd.py) | Locates the built `.wic` image and flashes it to an SD card (bmaptool or dd) |

---

## Optional: run automatically at boot

`core-image-base` uses **sysvinit** by default with this BSP layer (adding `systemd` to `DISTRO_FEATURES` conflicts with `eudev`/`udev` and breaks the build — see Troubleshooting). The recipe already installs and registers [helloworld.sh](../layers/meta-helloworld/recipes-example/helloworld/files/helloworld.sh) as a sysvinit script via `inherit update-rc.d`, so no extra steps are needed — it runs out of the box.

To change start/stop ordering or runlevels, edit `INITSCRIPT_PARAMS` in [helloworld_1.0.bb](../layers/meta-helloworld/recipes-example/helloworld/helloworld_1.0.bb) and rebuild:

```bash
bitbake hello_world
```

---

## Troubleshooting notes

- **`ERROR: User namespaces are not usable by BitBake, possibly due to AppArmor`** (common on Ubuntu 24.04): the temporary fix (`sudo sysctl kernel.apparmor_restrict_unprivileged_userns=0`) resets on reboot. For a permanent fix scoped only to bitbake:

  ```bash
  sudo tee /etc/apparmor.d/bitbake << 'EOF'
  abi <abi/4.0>,
  include <tunables/global>

  profile bitbake /usr/bin/bitbake flags=(unconfined) {
    userns,
  }
  EOF
  sudo systemctl restart apparmor.service
  ```

  Then rerun `bitbake hello_world` (or whichever image you're building).

- **`ERROR: ... do_image_stbootfs` fails with `ls: cannot access 'zImage*'` / `'stm32mp*.dtb'` etc.**: happens when building `core-image-minimal` with `meta-st-stm32mp-oss` — that image recipe's boot-partition packaging isn't wired up for this BSP. `core-image-minimal` simply isn't a supported combination here; `hello_world`/`graphics_demo`/`core-image-base` all work.

- **`ERROR: Nothing RPROVIDES 'udev'` after adding `systemd` to `DISTRO_FEATURES`**: this BSP layer keeps `sysvinit` in `DISTRO_FEATURES` by default. Adding `systemd` alongside it makes `eudev` refuse to build, while `systemd` itself won't provide `udev` unless `usrmerge` is also enabled. Don't add `systemd`/`VIRTUAL-RUNTIME_init_manager`; the sysvinit init-script approach above already works. If you already added those lines, remove them:

  ```bash
  sed -i '/DISTRO_FEATURES:append = " systemd"/d' build/conf/local.conf
  sed -i '/VIRTUAL-RUNTIME_init_manager = "systemd"/d' build/conf/local.conf
  ```

- **`repo` tool / EULA prompts**: not needed — `meta-st-stm32mp-oss` is fully open-source, unlike ST's official `oe-manifest` route (which needs `ACCEPT_EULA_stm32mp1 = "1"` for proprietary firmware).
- **Build fails on a specific recipe fetch**: usually a transient network/mirror issue — rerun the same `bitbake` command.
- **No `/dev/ttyACM0`**: check `dmesg` after plugging in the USB cable; you may need `sudo usermod -aG dialout $USER` (then log out/in) to access the serial port without `sudo`.
- **Board doesn't boot from SD**: verify the boot mode switches (SW1) — DK2 needs to be set to boot from the microSD slot, not eMMC.
