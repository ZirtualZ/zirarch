# Camera research: SM-G550T

Research date: 2026-11-30. Only read-only repository and live SSH probes were
performed. No firmware was installed, no V4L2 capture was started, no image or
partition was written, and `on5-android-blobs/` was not modified.

## 2026-11-30, prompt A item 1: stock HAL and firmware-path trace

The newly supplied `stock-full/lib` confirms the old
`SecCameraHardware`/SOC-sensor implementation:

- `camera.exynos3.so` constructs `SecCameraHardware` and resolves the main
  camera implementation from `libexynoscameraexternal.so`.
- `libexynoscameraexternal.so` contains the `FLiteV4l2` path, including
  `S_INPUT`, `VIDIOC_S_FMT`, `REQBUFS`, queue/dequeue, stream controls, AF,
  snapshot, and NV21 conversion.
- `libexynosv4l2.so` is the generic V4L2 wrapper; it opens
  `/dev/video%d` and dispatches the standard ioctls.
- `libexynosutils.so` and `libseccameracore.so` contain the format conversion
  and YUV/JPEG helpers. The supported string table includes NV21, NV12, YV12,
  YUYV, and JPEG, while the camera path explicitly selects YUV420SP/NV21 for
  Android preview and raw YUV snapshot buffers.

### Nodes and selection

The disassembled HAL initialization picks:

| Camera | Device | Sensor sysfs | Live sensor ID | `S_INPUT` value |
|---|---|---|---:|---:|
| rear | `/dev/video101` | `/sys/class/camera/rear/rear_sensorid` | 57 (`0x39`) | `0x20000039` |
| front | `/dev/video102` | `/sys/class/camera/front/front_sensorid` | 302 (`0x12e`) | `0x2000012e` |

The HAL ORs the live sensor ID with `0x20000000` before
`VIDIOC_S_INPUT`. The high bit is a FIMC-IS convention consumed by the
downstream driver; it must not be replaced with plain input 0.

### Stream and capture order

The static sequence in `FLiteV4l2` is:

1. Open the selected `/dev/video101` or `/dev/video102`.
2. Read the live rear/front sensor ID from camera sysfs and issue
   `VIDIOC_S_INPUT` with `0x20000000 | sensor_id`.
3. Set `V4L2_CID_CAPTURE` (`0x009a092e`) to 0 for preview or 1 for capture.
4. Set a 204-byte single-plane `v4l2_format`: width/height, buffer type
   `V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE` (9), planes, and the selected FourCC.
5. For preview, issue `VIDIOC_S_PARM` with a `V4L2_BUF_TYPE_VIDEO_CAPTURE`
   time-per-frame derived from the requested frame rate.
6. Issue `VIDIOC_REQBUFS` with `V4L2_MEMORY_DMABUF` (2) for the HAL's
   ion/gralloc-backed plane buffers.
7. Allocate/query/export buffers, queue every buffer, then call the wrapper's
   stream function.
8. Stream-on sets `V4L2_CID_IS_S_STREAM` (`0x009a100e`) to 1 before
   `VIDIOC_STREAMON`; stream-off reverses that with 0 and `VIDIOC_STREAMOFF`.
9. Preview dequeues a frame and either converts/scales it through the Exynos
   CSC helper or posts it to the Android native window. Snapshot keeps a YUV
   buffer for JPEG conversion.

Other recovered Samsung controls include:

```text
0x009a093f  V4L2_CID_CAM_SINGLE_AUTO_FOCUS
0x009a0943  V4L2_CID_CAMERA_TRANSFER
0x009a3022  V4L2_CID_CAMERA_POSTVIEW_TRANSFER
0x080000d1  V4L2_CID_CAMERA_SET_DUAL_CAPTURE
0x08000076  V4L2_CID_CAMERA_CANCEL_AUTO_FOCUS
```

`V4L2_CID_IS_LOAD_FW`, `V4L2_CID_IS_INIT_PARAM`, and the large
`V4L2_CID_IS_*` command family are available in the downstream UAPI, but the
old SoC HAL's preview entry path above does not explicitly issue the firmware
control: firmware loading occurs implicitly during the kernel power/open
sequence.

### Formats and sizes

`camera-feature-v5.xml` identifies the tested/advertised path:

```text
rear still:       2576x1932 default, 2560x1440, 2048x1536, 1280x720...
front still:      1600x1200 default
rear preview:     1280x720, 960x720, 720x720
front video:      640x480 or 320x240
```

The test-pattern byte counts are consistent with 8-bit 4:2:0 semiplanar YUV:

```text
460800 = 640 * 480 * 3/2  (rear, NV21/NV12 layout)
259200 = 480 * 360 * 3/2  (front, not 640x480)
```

The size proves the storage requirement, not the chroma plane byte order;
`libexynoscameraexternal.so` explicitly names NV21/YUV420SP in its live
allocation and conversion paths.

### SOC sensor path versus the optional full FIMC-IS chain

This build does **not** use `CONFIG_USE_DIRECT_IS_CONTROL`. In
`include/fimc-is-config.h`, that means it defines `ENABLE_IS_CORE`. The
full FIMC-IS chain power/open path therefore:

1. calls `fimc_is_sec_run_fw_sel(...)`;
2. calls `fimc_is_ischain_loadfirm(...)`;
3. loads `/data/media/0/fimc_is_fw2.bin` if present, otherwise
   `request_firmware(sysfs_finfo->load_fw_name)`;
4. later calls `fimc_is_itf_setfile(module->setfile_name)`; the S5K4EC module
   names `setfile_4ec.bin`.

The SOC sensor's internal ISP supplies YUV through the separate
`exynos-fimc-is-ss0` (`/dev/video101`) or `ss1` (`/dev/video102`) path.
`libexynoscameraexternal.so` uses that sensor/flite path for its raw preview
and YUV snapshot. Opening and initializing those sensor nodes does **not**
reach `fimc_is_ischain_loadfirm` or `fimc_is_itf_setfile`; those are full
ischain paths reached through the later 3AA/ISP/SCP nodes.

Thus the missing `fimc_is_fw2.bin`/setfile files are real blockers for the
full chain, but they are not the first blocker for a raw SOC-sensor frame.
Item 3 below verifies the sensor-only path live and isolates that first
blocker.

## 2026-11-30, prompt A item 2: live V4L2 inventory

`v4l-utils` is installed live (`1.30.1-1`); `/usr/bin/media-ctl` and
`/usr/bin/v4l2-ctl` are present.

The bounded command:

```sh
timeout 10 media-ctl -d /dev/media0 -p
```

returned 0. It showed no camera topology. `/dev/media0` belongs to
`mdev_output.50` and exposes only:

```text
exynos-decon0 -> exynos-mipi-dsi0-subdev
```

with `/dev/v4l-subdev0` bound to the display controller. The FIMC-IS driver
does not publish its sensors on this media-controller device; its nodes are
separate V4L2 devices.

The requested `--all` attempt on the rear sensor:

```sh
timeout 10 v4l2-ctl -d /dev/video101 --all
```

did not return a timeout error. It caused an undefined-instruction panic and
software reboot. `/proc/last_kmsg` identified:

```text
do_undefinstr
fimc_is_sensor_g_ctrl
fimc_is_ssx_video_g_ctrl
v4l_g_ctrl
__video_do_ioctl
```

while reading Samsung control `0x00980927`. The source for
`fimc_is_sensor_g_ctrl` calls the sensor subdevice's core `g_ctrl` operation
without `S_INPUT` having initialized the selected sensor module. The
downstream 3.10 driver does not return `ENOTTY`/`EINVAL`; it executes an
invalid operation and resets the phone.

A second, smaller query was attempted to avoid control enumeration:

```sh
timeout 10 v4l2-ctl -d /dev/video101 --info
timeout 10 v4l2-ctl -d /dev/video101 --list-formats-ext
```

It also rebooted in the same `fimc_is_sensor_g_ctrl` path before either output
file was complete. No front-node (`/dev/video102`) retry was made because the
same driver path would incur another hard reset. Consequently there is no
safe live `--all` or format listing for the sensor nodes with the present
uninitialized FIMC-IS state. The static formats and advertised sizes from the
HAL remain documented in item 1.

No media link can be configured from `/dev/media0` for the camera because the
camera does not participate in that graph. A useful V4L2 query requires the
HAL sequence to select the encoded rear/front input before querying controls.

## 2026-11-30, prompt A item 3: bounded rear/front frame attempts

A temporary C probe reproduced the stock HAL's sensor path with the stock
Samsung controls and an ION DMABUF. It was compiled on the phone with:

```sh
cc -I/tmp -O2 -Wall -Wextra -std=c11 \
  -D_TIME_BITS=32 -D_FILE_OFFSET_BITS=32 \
  -o /tmp/camera-probe /tmp/camera-probe.c
```

The 32-bit ABI flags are mandatory. Debian's default armhf V4L2 header makes
`struct v4l2_buffer` 80 bytes because `timeval.tv_sec` is 64-bit, while the
stock Android HAL and live kernel ioctl table use the 68-byte 3.10 layout.
The stock Android binary issues `VIDIOC_QBUF` as `0xc044560f`, not Debian's
`0xc050560f`; the same shift explains the earlier `ENOTTY`.

The rear command was:

```sh
timeout 10 /tmp/camera-probe /dev/video101 0x39 /tmp/camera-rear.nv21
```

Observed sequence:

```text
S_INPUT 0x20000039
S_CTRL V4L2_CID_CAPTURE (0x009a092e) = 1
S_FMT NM21 640x480
REQBUFS count=1
```

Kernel evidence:

```text
sensor PID 0x4EC0, revision 0x0011, vendor 0x0A08
sensor_4ec_init
fimc_is_sensor_s_input(57, 2):0
sensor_4ec_s_capture_mode: 1
sensor_4ec_s_format: VGA Capture, 640x480
```

With one queue descriptor the kernel returned:

```text
Allocated 1 buffers, 3 plane(s) each
Incorrect planes array length, expected 3, got 1
```

The probe was corrected to queue three DMABUF plane descriptors. That `QBUF`
then passed the initial stock ABI/plane checks. The next HAL-required
operation:

```text
S_CTRL V4L2_CID_IS_S_STREAM (0x009a100e) = 1
```

caused an undefined-instruction kernel panic and software reboot from the
FIMC sensor control path before `VIDIOC_STREAMON`. The panic record names
`camera-probe`, carries control ID `0x009a100e` in the exception registers,
and ends in `sec_reboot (0, sw reset)`. Return code is therefore not available
after the reboot, and `/tmp/camera-rear.nv21` does not exist (output size 0).

The front command was:

```sh
timeout 10 /tmp/camera-probe /dev/video102 0x12e /tmp/camera-front.nv21
```

It reached:

```text
S_INPUT 0x2000012e
S_CTRL V4L2_CID_CAPTURE = 1
S_FMT NM21 640x480
REQBUFS count=1
```

The SR200 log confirms:

```text
sensor_sr200_init
fimc_is_sensor_s_input(302, 2):0
V4L2_CID_CAPTURE : 1
Capture Res Set: 640x480, index 0
```

The first one-plane stock-time probe returned rc 1 at `QBUF` because the
driver requires three planes. It produced no frame. A front retry through the
known-crashing stream-control stage was intentionally not made after the rear
reboot.

No `request_firmware`, `fimc_is_fw2.bin`, or setfile error occurred during
either sensor-only sequence. The first live blockers are:

1. a 32/64-bit `v4l2_buffer.timeval` userspace UAPI mismatch on modern Debian;
2. the SOC sensor reports one NV21 format plane at `S_FMT` but its
   VideoBuf2 queue requires three QBUF plane descriptors;
3. after correcting both, the driver panics on the stock HAL's
   `V4L2_CID_IS_S_STREAM` operation.

Without a frame there is no PNG to convert and no meaningful `shasum`.

## 2026-11-30, prompt A items 4-5: stop verdict

### Item 4: FieldM Camera app

Skipped. A preview stream cannot reach `VIDIOC_STREAMON`, so there is no
low-fps frame source to place in GTK4 and no screenshot to ask the user to
approve.

### Item 5: final failure

**Verdict: raw SOC-sensor frames are blocked by the downstream camera
userspace/kernel ABI and a kernel stream-control crash.** The tested path does
not require proprietary FIMC ISP firmware or the Android camera HAL to power
and configure either SOC sensor. It requires:

- a 32-bit `timeval` in `v4l2_buffer` on Debian (the stock 68-byte/Android
  ioctl ABI);
- three queued DMABUF plane descriptors for a queue that advertised a
  semiplanar NM21 format;
- and a kernel that does not execute an undefined instruction when the stock
  HAL sets `V4L2_CID_IS_S_STREAM=1`.

The exact first safe modernization target is the sensor-node ioctl/control
path in `fimc-is2`, not `libhybris`, firmware installation, or a FieldM UI.
Before another frame attempt, the kernel must:

1. accept modern userspace V4L2 QBUF/DQBUF ABI sizes or provide an explicit
   64-bit-time compatibility wrapper;
2. expose a consistent plane count at `S_FMT`/`QUERYBUF`;
3. return `EINVAL`/`ENOTTY` for `V4L2_CID_IS_S_STREAM` unless the relevant
   module operation exists, instead of calling an invalid instruction.

Do not install guessed FIMC files, run the Android HAL by brute force, or retry
the control after the documented reboot. Stop.

## 2026-11-30, prompt 2a-2b: panic symbolization

The stock-HAL retry added `VIDIOC_S_PARM` at 30 fps before `REQBUFS`; the
rear SOC sensor still panic-rebooted on
`V4L2_CID_IS_S_STREAM (0x009a100e)`.

`/proc/last_kmsg` and `arm-eabi-addr2line -e kernel/vmlinux` resolved:

```text
csi_s_stream +0           fimc-is-device-csi.c:557
exception/LR at +0x16c     get_vci_channel ...csi.c:101
fimc_is_sensor_front_start fimc-is-device-sensor.c:2073
```

The actual failing call chain is:

```text
fimc_is_ssx_video_s_ctrl
  -> fimc_is_sensor_front_start
     -> v4l2_subdev_call(csi, video, s_stream)
        -> csi_s_stream
           -> csi_stream_on
              -> get_vci_channel
```

The SOC module's VCI table contains `V4L2_PIX_FMT_YUYV` (and JPEG for 4EC).
The probe's `NM21` memory format reached CSI as
`csi->image.format.pixelformat`; no VCI entry matched, so
`get_vci_channel()` called `BUG()`. The undefined instruction was therefore a
driver error path, not a missing FIMC ISP firmware operation. The stock
application normally gives the SOC sensor/CSI bus side YUYV and converts to
NV21 afterward; the raw probe conflated destination memory format with sensor
bus format.

The earlier `g_ctrl`-before-`S_INPUT` panic is a separate null-state error:
`fimc_is_sensor_g_ctrl()` calls `BUG_ON(!device->subdev_module)` and
`BUG_ON(!device->subdev_csi)`. `s_ctrl` has the same assumptions. The
sensor-close path also BUGs if a prior open failed before module selection.

## Prepared camera kernel fix

Patch prepared in the kernel (not flashed):

- `get_vci_channel()` now returns `-EINVAL` for no matching VCI instead of
  executing `BUG()`;
- `csi_stream_on()` propagates that error before indexing VCI/config data;
- `fimc_is_sensor_g_ctrl()`/`s_ctrl()` return `-EINVAL` or `-ENOIOCTLCMD`
  when the sensor is not selected or the operation is absent;
- failed/partial sensor close returns an error and clears open state instead
  of panicking on a null module/context.

After flash, the one-frame helper must use the sensor bus format `YUYV` for
the SOC CSI node while performing NV21 conversion in userspace/helper space.
No further camera attempt was made in this no-flash pass.

Build result:

```text
./build.sh: success
kernel release: 3.10.108-zirarch
zirarch-boot.img: 6869009 bytes
sha256: cfd4667b5757b30d790de4b8d2b52fc9a8dd7f6803fa96483a1f32520cffd2ec
```

No image or partition was flashed. The required next gate is user flash,
then a bounded post-flash rear capture.

## Verdict

**A production camera pipeline needs the proprietary Exynos camera HAL, or a
substantial userspace reimplementation.** The downstream kernel contains and
probes the FIMC-IS pipeline and all three configured sensor drivers, and it
creates the expected video/media nodes. The checked stock extraction does not
contain the FIMC-IS ISP/setfile firmware or the complete HAL dependency set,
so the open V4L2 capture path cannot yet be verified. Installing only the
listed vendor/firmware files would not be enough: those are audio/MFC/Bluetooth
files, not camera firmware.

With the currently available artifacts, useful still/preview capture is
therefore expected to require the Android proprietary camera/HAL stack (via a
libhybris-style adaptation), not a stock `v4l2-ctl` command alone. A raw sensor
or FIMC frame through custom open tools remains unproven and is the subject of
the deferred bounded test in the final section.

## Stock file inventory

`stock-full/cameradata` contains:

```text
camera-feature-v5.xml                         6,092 bytes
datapattern_420sp.yuv                       460,800 bytes
datapattern_front_420sp.yuv                 259,200 bytes
ThemeShot/MaskInfo_v3_download.conf           14,569 bytes
secvision/golfShot/golf_shot_icon.png          23,414 bytes
secvision/soundshot/sound_shot_icon.png         6,433 bytes
```

`stock-full/vendor/firmware` contains:

```text
bcm43438A1_V0048.0215.hcd       Bluetooth
es305_fw.bin                    audio DSP
es305_fw_bypass.bin             audio DSP bypass
mfc_fw.bin                      MFC video codec
```

There is no `fimc_is_fw2*`, `fimc_is_lib_isp.bin`, `setfile_*`,
`companion_fw_*`, or sensor camera firmware in the checked stock extraction.
The same is true of `system/vendor/firmware`.

## Proprietary camera HAL

The available HAL is `on5-android-blobs/system/lib/hw/camera.exynos3.so`, a
stripped 32-bit ARM Android 23 ELF. It exports the Samsung hardware module and
camera-device wrappers, including:

```text
android::SecCameraHardware
HAL_camera_device_get_parameters
HAL_ext_camera_device_open_wrapper
HMI
```

Its direct dependencies are:

```text
libutils.so
libcutils.so
libbinder.so
liblog.so
libcamera_client.so
libhardware.so
libexynosutils.so
libhwjpeg.so
libexynosv4l2.so
libcsc.so
libion.so
libexynoscameraexternal.so
libc++.so
libdl.so
libc.so
libm.so
```

The checked extraction contains the HAL plus only a subset of these Android
libraries; it does not contain the Exynos camera/V4L2/CSC/JPEG implementations.
`camera.exynos3.so` therefore does not reveal firmware paths, sensor IDs, or
low-level ioctl strings by `strings`: it delegates those details to the
missing Exynos implementation libraries. In particular, no FIMC firmware
filename or Samsung private V4L2 ioctl name is embedded in this HAL wrapper.

This matters because a libhybris camera adapter is not enough by itself: the
same missing bionic runtime, Exynos camera implementation, ion allocator,
sensor HAL parameters, and service dependencies must be staged from a complete
stock image.

## Kernel pipeline and firmware names

For Exynos3475, the kernel makefile selects
`drivers/media/platform/exynos/fimc-is2/`, not the older `fimc-is/` tree.
The built configuration has:

```text
CONFIG_MEDIA_CONTROLLER=y
CONFIG_VIDEO_EXYNOS_FIMC_IS=y
CONFIG_FIMC_IS_V3_10_0=y
CONFIG_CAMERA_SENSOR_4EC_OBJ=y
CONFIG_CAMERA_SENSOR_SR200_OBJ=y
CONFIG_CAMERA_SENSOR_DB8221A_OBJ=y
```

This is the Samsung FIMC-IS 3.10.0 hardware path on kernel 3.10, with the
On5-specific S5K4EC rear sensor and SR200/DB8221A front candidates.

Relevant firmware loader definitions in
`kernel/drivers/media/platform/exynos/fimc-is2` are:

```text
FIMC_IS_FW_PATH       "/system/vendor/firmware/"
FIMC_IS_FW            "fimc_is_fw2.bin"
FIMC_IS_SETFILE       sensor-specific "setfile_<sensor>.bin"
FIMC_IS_FW_4H5        "fimc_is_lib_isp.bin"
```

The generic loader calls `request_firmware()` for `fimc_is_fw2.bin` or the
selected `sysfs_finfo->load_fw_name`. The 4EC module names
`setfile_4ec.bin`. Source logic also has optional companion/OIS firmware
names, but the On5 DT marks both cameras `companion=0`, `ois=0`, and SOC ISP.
The driver includes Android-era compatibility code that may directly open
`/system/vendor/firmware/...` or a `/data` dump, then fall back to the kernel
firmware lookup name. Linux firmware for a `request_firmware()` call is
normally served from `/lib/firmware`.

The exact ISP firmware used for this rear/front combination cannot be selected
from the available stock extraction because the binaries are absent. That is
not a reason to copy a similarly named file from another Samsung device.

## DT and live binding

`kernel/arch/arm/boot/dts/exynos3475-on5_common.dtsi` declares:

| Device | I2C | Sensor | DTS position/ID |
|---|---:|---|---|
| Rear S5K4EC | 3-0056 | `samsung,exynos5-fimc-is-sensor-4ec` | position 0, sensor ID 57 |
| Front SR200 | 4-0020 | `samsung,exynos5-fimc-is-sensor-sr200-soc` | position 1, candidate ID 302 |
| Front DB8221A | 4-0045 | `samsung,exynos5-fimc-is-sensor-db8221a-soc` | position 1, candidate ID 303 |

The DTS selects a single front candidate by module check, while it still
instantiates both compatible drivers. The On5 board node advertises two
cameras, rear ID 57 and front candidate ID 303, but the live phone identified
the actual front as SR200.

Read-only sysfs confirmed all three I2C drivers are bound:

```text
3-0056  DRIVER=S5K4EC
4-0020  DRIVER=sr200_soc
4-0045  DRIVER=db8221a_soc
```

The virtual camera attributes report:

```text
rear_sensorid=57
rear_camtype=SLSI_S5K4EC_FIMC_IS
rear_camfw=S5K4EC N
front_sensorid=302
front_camtype=SF_SR200PC20M_FIMC_IS
front_camfw=SR200PC20M N
```

The `N` fields and absent firmware files are why successful probe binding
must not be interpreted as successful ISP firmware loading.

The kernel also created:

```text
/dev/media0
/dev/video101  exynos-fimc-is-ss0
/dev/video102  exynos-fimc-is-ss1
/dev/video110  exynos-fimc-is-30s
/dev/video111  exynos-fimc-is-30c
/dev/video112  exynos-fimc-is-30p
/dev/video130  exynos-fimc-is-i0s
/dev/video131  exynos-fimc-is-i0c
/dev/video132  exynos-fimc-is-i0p
/dev/video150  exynos-fimc-is-dis
/dev/video152  exynos-fimc-is-scp
/dev/v4l-subdev0
```

The MFC scaler/codec nodes are separate and are not camera sensors. The live
FIMC-IS and sensor platform devices are suspended by runtime PM until use.
No `dmesg` camera/firmware entries were retained in the current ring.

## Open capture versus proprietary HAL

FIMC-IS is exposed through V4L2/media-controller nodes, but it is a
Samsung-private, firmware-assisted image pipeline. A stock Linux `v4l2-ctl`
capture normally needs:

- the matching ISP firmware and per-sensor setfile;
- clocks, regulators, MCLK, reset/standby GPIOs and sensor module selection;
- the correct media-controller links and streaming format setup;
- sensor/ISP private controls and configuration that the Android HAL normally
  supplies;
- ion/dma-buf buffers compatible with FIMC-IS and the downstream UAPI.

The node inventory is encouraging for a raw-probe experiment, but it is not
evidence that direct open V4L2 capture will produce valid pixels. The complete
stock HAL is the known-good configuration source.

The proprietary path would need the same libhybris/Android 6 runtime described
in `docs/gpu.md`: bionic libraries, Android services, ion/sync, HWC or buffer
conversion, and all Exynos camera libraries. Camera buffers could then be
adapted to Linux apps, but that is an additional custom API/service bridge.

## Deferred test after explicit approval

The required camera files are not in this extraction. Do not guess or borrow
them. Once an exact SM-G550T stock source is supplied and approved:

1. verify each ISP/setfile filename and SHA-256;
2. install only the requested file names at `/lib/firmware` and, if the
   downstream direct-open code still requires it, bind or copy the exact
   `/system/vendor/firmware` path;
3. install `v4l-utils`;
4. run `media-ctl -p` and save the media graph;
5. make one bounded `timeout 10` capture attempt per confirmed sensor/output
   node, with device/format/link settings determined from the graph;
6. record exact command, return code, stderr, firmware messages, and output
   size/hash;
7. do not continue to another reboot, package install, or firmware change
   without a separate approval.

Until that approval and complete firmware set exist: **stop**.

## 2026-12-01 live FieldM Camera/Photos test

`tools/fieldm-camd.c` owns the V4L2 sequence and streams RGB24 frames behind
a header. It uses 32-bit-time flags, MMAP buffers, a lock file, skip-count
handling, a 60-second idle exit, and cleanup on stream/signal failure.

Live front helper result:

```text
fieldm-camd --cam front --size 640x480 --skip 2
bytesused=0
nonzero=0/0
lock clean after timeout
no reboot
```

The GTK4 Camera app launched and was visible, but the live front preview was
reported as not visible: the screen remained dark. The app was closed and
`fieldm-camd` was confirmed absent. Therefore:

- Front helper streaming: not live-preview verified.
- Photos app saving/opening: untested.
- Three photos: untested.
- Rear switch/frame: untested.
- Close-time camera release: helper lock/pgrep check passed after closing.

No camera PNG or PPM is committed. The earlier front PPM/PNG evidence remains
excluded.

## 2026-12-01 live rear/front grab after kernel #20

The kernel safety patch from `builds/zirarch-boot.img` is live as
`3.10.108-zirarch #20`. A new 32-bit-time tool was compiled on the phone:

```text
tools/cam-grab.c
cc -D_TIME_BITS=32 -D_FILE_OFFSET_BITS=32 -O2 -Wall -Wextra
```

The helper prints each ioctl before calling it, uses `VIDIOC_S_PARM`,
four MMAP buffers, `V4L2_CID_IS_STREAM`, and always stream-offs/unmaps/closes
on every exit path.

Rear result:

```text
device=/dev/video101 sensor=57
S_INPUT=0x20000039
S_FMT YUYV 640x480 = 0
REQBUFS MMAP count=4 = 0
QUERYBUF/QBUF 0-3 = 0
S_STREAM=1 = 0
STREAMON = 0
DQBUF = 0
STREAMOFF = 0
PPM bytes=921615
```

The first rear PPM was visually unusable because the lens was covered. After
user confirmation, the rear retry was started once after the final cold-boot
cycle. The phone lost battery power and went offline before SSH could preserve
a retry log; no second retry was made.

Front result:

```text
device=/dev/video102 sensor=302
S_INPUT=0x2000012e
S_FMT YUYV 640x480 = 0
REQBUFS MMAP count=4 = 0
QUERYBUF/QBUF 0-3 = 0
S_STREAM=1 = 0
STREAMON = 0
DQBUF = 0
PPM bytes=921615
STREAMOFF = 0
```

The final front PPM has 18,754 distinct RGB values and converted to
`screenshots/camera-test-front.png`. The user confirmed it looks like a real
front-camera frame.

The final rear retry PNG had only two RGB values and remained unusable.
No rear PNG is claimed as verified. No ISP/SETFILE was requested during either
clean front/rear run, and the kernel stayed alive after the clean front stream
cycle.

## 2026-12-01 FieldM Camera and Photos source

`tools/fieldm-camd.c` is a 32-bit-time single-instance streaming helper.
It accepts `--cam front|rear`, `--size WxH`, and `--skip N`, uses MMAP
buffers, prints a `W H RGB_SIZE` header followed by RGB24 frames, and reports
`bytesused/nonzero` on stderr. It holds `/run/fieldm-camd.lock`, stream-offs
and unmaps all buffers in cleanup, and exits after 60 seconds idle.

`FieldM/src/camera.c` is a GTK4/Cairo preview and shutter app. It defaults to
front, labels rear as experimental, starts/stops `fieldm-camd`, saves JPEG
photos under `/root/Pictures`, and opens `fieldm-photos`.

`FieldM/src/photos.c` is a GTK4 thumbnail viewer with newest-first JPEG
listing, disk thumbnails under `/root/.cache/fieldm-photos`, full-screen
view, swipe navigation, and delete.

Live testing status:

```text
fieldm-camd front streamed and produced 26.7 MB of stdout total, but
VIDIOC_DQBUF reported bytesused=0 and no live preview was visible.
fieldm-camera showed a dark/blank preview.
The user confirmed the front preview was not live.
No shutter/photo test was performed.
Rear preview and photo save/view tests remain untested.
fieldm-camd and fieldm-camera were terminated; no live helper or lock remains.
```
