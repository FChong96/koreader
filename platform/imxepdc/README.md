# KOReader on the i.MX8ULP EVK EPDC

The native Linux backend uses the `imx-epdc` DRM driver, two linear R8 GEM buffers, atomic damage clips and KMS out-fences. KOReader paints an 8-bit luminance surface. Each flip copies the current damage plus the previous flip's damage to keep both buffers coherent. Full and flashing refreshes use GC16_FULL. Normal partial updates use Auto. Fast updates request DU when both the displayed region and its replacement contain only black and white. Transitions involving gray use Auto. The next submission waits for the previous fence before reusing a buffer. Screen rotation and viewport damage are translated into physical coordinates.

The touchscreen is the Elan controller in the VB3300-FOC assembly on the IMXEBOOKDC5. The port discovers its evdev node by name and scales both multitouch axes from their kernel-reported ranges before KOReader applies its rotation. No fixed event number is required.

## Build and package

Use a Linux AArch64 environment with libdrm development headers, a C compiler and pkg-config. For cross compilation, set CC and PKG_CONFIG to target-aware tools. Run these commands from the KOReader checkout.

```sh
make -C platform/imxepdc BUILD_DIR=/tmp/imxepdc-build
python3 platform/imxepdc/package.py /path/to/native/koreader \
    /tmp/imxepdc-build/libimxepdc.so koreader-imxepdc-arm64.tar.gz
```

For the native LuaJIT, document engines and evdev library, use an unpacked upstream `remarkable-aarch64` tar.xz with its published SHA-256 verified, or build that target from this checkout with KOReader's normal toolchain. The packaging command verifies that the runtime revision and this checkout reference the same koreader-base, fonts and translation commits. Fetch the runtime's upstream revision if using a shallow checkout. It installs this checkout's frontend, the DRM backend and the EVK launcher. Upstream tablet launchers and services are omitted.

## Run on the EVK

Boot the EPDC DRM kernel and the EVK EPDC device tree with the Elan touchscreen enabled. Extract the archive into a new directory. The account running KOReader needs DRM master on the EPDC card and read access to the Elan input node. On the NXP image you can run from a root serial console.

```sh
systemctl stop weston.socket weston.service
/path/to/koreader/koreader.sh /path/to/book.epub
systemctl start weston.socket weston.service
```

KOReader stores settings in the user's XDG configuration directory. To check the physical touch orientation, tap near each corner, turn a page in both directions, then rotate the screen in KOReader and repeat. For raw input diagnostics, find the device named `vb3300-foc-touch` under `/sys/class/input/event*/device/name` and run evtest on the corresponding event node.
