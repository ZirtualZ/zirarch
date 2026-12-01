# GPU research: Mali-T720 on SM-G550T

Research date: 2026-11-30. No blob files, image files, partition contents, or
kernel code were modified. No application was built and no firmware was
installed.

## Verdict

**Partially feasible on the downstream 3.10 kernel, but not a small integration.**
The Mali hardware and vendor kernel driver are present and healthy. The Android
6 GLES blob's r7p0/UK 10.0 ABI has the same major as the active r15p0/UK 10.6
kernel, which negotiates the common minor version. ABI major compatibility is
therefore plausible, but it has not been exercised by a GLES process. A working
libhybris path would still require a complete Android 6
bionic/HAL image, patched Android runtime services, the Exynos gralloc/ion
stack, and a new display architecture. The current X11/fbdev display cannot
consume libhybris as an ordinary per-window GL driver.

The open-source Panfrost alternative supports the Mali-T720, but it cannot be
used with the existing 3.10 vendor GPU driver or Xorg `fbdev` display stack. It
requires an actual mainline SoC port, a mainline DRM/KMS display, and the
upstream Panfrost DRM driver.

## Kernel and live hardware

The built kernel selects:

```text
CONFIG_MALI_T7XX=y
CONFIG_MALI_R15P0=y
CONFIG_MALI_MIDGARD=y
CONFIG_MALI_PLATFORM_THIRDPARTY=y
CONFIG_MALI_PLATFORM_THIRDPARTY_NAME="exynos"
CONFIG_MALI_DVFS=y
CONFIG_MALI_RT_PM=y
```

See `kernel/.config`. The active source is selected by
`kernel/drivers/gpu/arm/Kbuild` from
`kernel/drivers/gpu/arm/t7xx/r15p0`; its build metadata says
`MALI_RELEASE_NAME = "r15p0-00rel0"` and its user/kernel ABI is
`BASE_UK_VERSION_MAJOR=10`, `MINOR=6`. The compiled `vmlinux` contains:

```text
K:r15p0-00rel0(GPL)
r15p0-00rel0 (UK version 10.6)
```

The `t72x/r5p0` and `t72x/r7p0` trees in the source tree are not the selected
driver for this `.config`.

The Exynos3475 DT declares the GPU at `0x11400000`, size `0x5000`, with JOB,
MMU, and GPU interrupts, seven clocks, and the `pd_g3d` Samsung power domain:
`kernel/arch/arm/boot/dts/exynos3475.dtsi`, node `mali@0x11400000`.

Read-only live checks on kernel `3.10.108-zirarch` showed:

```text
/dev/mali0                         char 10,60
/sys/class/misc/mali0              DRIVER=mali
OF_COMPATIBLE                     arm,mali
gpuinfo                           Mali-T72x MP1 r1p1 0x0720
power/runtime_status              suspended
power/control                     auto
power_state                       0
clock                             0
dvfs                              1
dvfs_table                        667 533 350 266 160
core mask                         0x1
reset/MMU-fault/data-invalid       0
```

The driver therefore probes, is bound through DT, can power down, and reports no
recorded reset or MMU-fault counts. The current `dmesg` ring contained no Mali
lines; that is a log-retention observation, not evidence that initialization
failed. `fieldm-session` exports `GSK_RENDERER=cairo`, so no test application is
opening `/dev/mali0` or exercising the UK ABI at present.

## Stock blob and compatibility

Both checked copies of the EGL blob are byte-identical:
`on5-android-blobs/system/vendor/lib/egl/libGLES_mali.so` and
`on5-android-blobs/stock-full/vendor/lib/egl/libGLES_mali.so`.

`libGLES_mali.so` is a 32-bit ARM Android 23 ELF with interpreter
`/system/bin/linker`. Embedded strings identify:

```text
U:r7p0-03rel0
1.4 Midgard-"r7p0-03rel0"
OpenGL ES 3.1 v1.r7p0-03rel0...
OpenCL 1.1 v1.r7p0-03rel0...
```

Thus the user blob identifies as r7p0. The checked r7p0 kbase header in the
repository (`kernel/drivers/gpu/arm/t72x/r7p0`) declares UK 10.0. The active
r15p0 kernel is UK 10.6. Its `kbase_api_handshake` explicitly negotiates the
lowest common minor for matching major 10, so r7p0/10.0 userspace passes the
major handshake as 10.0 rather than being rejected for an 8.x/10.x mismatch.
This compatibility does not make r7p0 and r15p0 identical at every API or
vendor integration layer, but it removes the initial ABI-major blocker. The
first approved probe should still be a handshake-only `/dev/mali0` load before
allocating a GPU context.

The blob's direct `DT_NEEDED` libraries are:

```text
libz.so libdl.so libhardware.so libui.so libutils.so libcutils.so
libbinder.so liblog.so libc++.so libion.so libc.so libm.so
```

The checked `on5-android-blobs` extraction contains
`libhardware.so`, `libutils.so`, `libcutils.so`, and `libsync.so`, but not the
bionic linker/runtime, `libc`, `libm`, `libdl`, `libz`, `libui`, `libbinder`,
`liblog`, `libc++`, or `libion`. This is an inventory of the repository
extraction, not proof that stock firmware omitted those files. A complete
Android 6 system/vendor image is a prerequisite.

## libhybris feasibility

`stock-full/build.prop` identifies the blobs as SM-G550T Android 6.0.1, SDK 23
(`ro.build.version.release=6.0.1`, `ro.build.version.sdk=23`), so an Android
6-compatible header extraction and hardware-adaptation patch set is required.
There is no device-specific Exynos3475 libhybris branch to select. The
practical base would be current libhybris `master`, configured with Android 6
headers and patched bionic services; a Sailfish/Halium-style droid HAL
container is the documented model.

libhybris itself supports loading Android bionic drivers from glibc processes,
but its own documentation explicitly requires a stripped/patched Android
system service for hardware adaptation:

- <https://github.com/libhybris/libhybris>

The stock Exynos pieces still needed beyond GLES include Android gralloc,
`libion`, sync/fence support, HWC bindings if used, Samsung display buffers,
and the bionic linker/service dependencies. This repository only provides a
partial set of those blobs.

### `fbdev` presentation

libhybris's `fbdev` platform is a single
`FbDevNativeWindow` backed by Android gralloc. `queueBuffer` calls
`hybris_gralloc_fbdev_post`, i.e. the Android framebuffer/gralloc post path.
It is not an X11 pixmap and not a normal client window:

- <https://raw.githubusercontent.com/libhybris/libhybris/master/hybris/egl/platforms/fbdev/eglplatform_fbdev.cpp>
- <https://raw.githubusercontent.com/libhybris/libhybris/master/hybris/egl/platforms/fbdev/fbdev_window.cpp>

That is incompatible with the current ownership model, where the Xorg
`fbdev` driver paints windows to the framebuffer and
`zirarch-x11-refresh` explicitly manages the Exynos DECON path. Even if GLES
initializes, a libhybris fbdev window would compete for the complete display
rather than accelerate an X11 child window.

libhybris's normal integration for multiple windows is a Wayland compositor
with an Android HWC/gralloc adaptation. GTK4 and WebKitGTK could then use the
Wayland client path, but this requires replacing the current X11 session and
porting the Android HWC/display ownership. Simply setting `GSK_RENDERER=gl`
cannot do it. GTK/X11 has historically used GLX and later platform EGL on X11;
neither exposes an Android `ANativeWindow` from the hybris `fbdev` backend:

- <https://blogs.gnome.org/gtk/2021/08/23/gtk-4-4/>

GTK4 itself could use a hybris-accelerated Wayland EGL compositor. WebKitGTK
would then inherit that accelerated window system, but this remains a
system-level compositor project, not a browser package switch.

## Panfrost and mainline

Panfrost supports Mali Midgard v4, including the T600/T620/T720, at Mesa
OpenGL ES 2.0 / OpenGL 2.1. It is a separate kernel+Mesa DRM stack and uses
KMSRO for pairing a 3D-only Mali GPU with a mainline display controller:

- <https://docs.mesa3d.org/drivers/panfrost.html>

No ready SM-G550T/Exynos3475 postmarketOS or upstream SoC port was found in the
current wiki/device searches. The only concrete Exynos3475 mainline experiment
found is an early Linux 6.10-rc7 bring-up for the related SM-G550FY. Its
documented scope is SoC identity, UART, and eMMC; it explicitly states that
display, touch, camera, Wi-Fi, TEE, and full phone boot are not implemented:

- <https://github.com/av1acp/exynos3475-g550fy-mainline-experiment>
- <https://wiki.postmarketos.org/wiki/Vendor_kernel_specific_package>

A useful mainline port would need, at minimum:

1. upstream Exynos3475 clock, reset, pinctrl, power-domain, regulators, SYSMMU,
   interrupt, UART, eMMC, USB, and board DT contracts;
2. a Mali DT/power/IOMMU binding for the upstream Panfrost driver;
3. a mainline DRM/KMS Exynos DECON binding for the SM-G550T controller/panel,
   including display bridge/DSI or command-mode panel initialization;
4. DRM dumb-buffer/GEM handling integrated with atomic KMS, replacing the
   stock `fbdev`/`zirarch-x11-refresh` route;
5. board-specific display, touch, storage, modem isolation, input, suspend,
   and bootloader integration;
6. only then, switch X11 to DRM/KMS (or replace it with Wayland) and enable
   Mesa Panfrost for GTK/WebKit.

This is a long-form SoC port rather than a GPU package install.

## If explicitly approved

The least risky probe is a controlled libhybris feasibility spike using a copy
of a **complete Android 6.0.1 system/vendor runtime**:

1. stage matching Android 6 headers, bionic linker/libs, gralloc/HWC, `libion`,
   and sync support without modifying partitions;
2. build libhybris for armhf against those headers;
3. run a `GET_VERSION`/handshake-only `/dev/mali0` probe through the stock GLES
   loader and record the negotiated UK version;
4. if the UK check passes, run an offscreen-only GLES context test before
   touching display ownership;
5. after an independent display decision, test either exclusive fbdev or a
   Wayland/HWC path, never concurrently with Xorg.

Estimated risk: high. The current evidence does not justify changing the
kernel driver, display stack, or image yet. Keep Cairo rendering and stop.
