# Boot-mode and FieldM session supervision

Investigation date: 2026-12-01.

## Prior boot ramdisk comparison

Three boot images were inspected:

```text
backups/boot-20261128-035201.img
backups/boot-20261130-225551.img
backups/live-boot-2026-11-28.img
```

The two Zirarch boot backups named `boot-*` have usable gzip/cpio ramdisks.
Their file sets contain only `init`, BusyBox/initfb, splash, firmware, and
Wi-Fi blobs. There are no OpenRC scripts or FieldM helpers in either ramdisk.
The `live-boot-2026-11-28.img` ramdisk is not the same gzip/cpio format used by
the current Zirarch boot builder.

`boot-20261130-225551.img` and the freshly built `builds/zirarch-boot.img`
ramdisks are byte-for-byte identical at the meaningful file level:

```text
init              241651a338e4562298bdf25becec614b02ad7b889965638b3547d32c50fdb9e7
bin/busybox       cd04052b8b6885f75f50b2a280bfcbf849d8710c8e61d369c533acf307eda064
bin/initfb        69d340285dd6b5343324bc29234ce79436837ea2f0d3382aaa7617c98d983b5d
boot-splash.bgra  a0aa9619b7c1f24ab086168cd793e06186d93ef20aa471f2c7bdf8bd1003470a
```

The older `boot-20261128-035201.img` differs only in `init`: the later images
add probing for a microSD partition labelled `zirarch-root` before mounting
`mmcblk0p19`. No session/init helper was moved into the ramdisk by that
difference.

## Overlay versus live SYSTEM at first inspection

The live helper files were on the SYSTEM rootfs, not in the boot ramdisk.
The initial #20 live filesystem was older than the repository overlays:

| Helper | Initial live difference |
|---|---|
| `/etc/init.d/zirarch-boot-mode` | old `command_background=true`; no stop cleanup; did not require `fieldm-logs`; no supervised PID |
| `/usr/bin/zirarch-boot-mode` | identical to overlay |
| `/usr/bin/fieldm-session` | live started `fieldm-imd` inside `.xinitrc`; overlay starts IMD from desktop launcher |
| `/usr/bin/fieldm-desktop-launch` | live lacked warm keyboard start and IMD launch |
| `/etc/init.d/fieldm-keys` | identical to old overlay |
| `/etc/init.d/fieldm-imd` | identical |
| `/etc/init.d/zirarch-x11-refresh` | only the explanatory comment differed |
| `/etc/init.d/zirarch-suspend` | identical |
| `/usr/bin/zirarch-suspend` | identical after the live suspend update |
| `/etc/init.d/zirarch-haveged` | identical |
| `/etc/init.d/fieldm-logs` | live had duplicate `before` entries, clock-log symlink, and no Xorg symlink |

This explains why flashing a BOOT image changed the kernel but did not replace
all helper scripts in `/usr/bin` and `/etc/init.d`: those files live in the
SYSTEM filesystem.

## Root cause

OpenRC used:

```text
command=/usr/bin/zirarch-boot-mode
command_background=true
pidfile=/run/zirarch-boot-mode.pid
```

The command immediately executes `/usr/bin/fieldm-session`, which executes
`startx`. PID 5029 therefore became `/bin/sh /bin/startx`, while OpenRC retained
metadata expecting the original `/usr/bin/zirarch-boot-mode` executable.
OpenRC stopped owning the session and reported `stopped/crashed`; start saw the
still-live PID and answered "already running". The live process tree was:

```text
PID 5029  startx
  xinit
    Xorg
    dbus-run-session
      matchbox-window-manager
      simple-desktop
```

The `fieldm-keys` and `zirarch-x11-refresh` PID files contained dead child
PIDs. Their OpenRC started state remained while status reported crashed.
Since `fieldm-keys` started before X was available, it stayed running but its
button actions logged `X display unavailable` until restarted.

## Fix

`zirarch-boot-mode`, `fieldm-keys`, and `zirarch-x11-refresh` now use
`supervisor=supervise-daemon`. The PID file names the real supervisor process,
which remains stable while the child execs `startx`. Respawn delay is one
second.

Before a session starts:

1. stop and remove old key/refresh supervisors and children;
2. terminate stale `fieldm-kbd` and `fieldm-imd` processes;
3. start `zirarch-x11-refresh`;
4. start Xorg with `-logfile /var/log/fieldm/Xorg.0.log`;
5. start matchbox/DBus/AT-SPI;
6. start or reuse one supervised `fieldm-keys`;
7. start one `fieldm-imd`;
8. warm one `fieldm-kbd`, then keep it unmapped when no keyboard lease exists.

The component order is now:

```text
haveged -> fieldm-logs -> x11-refresh -> Xorg
        -> matchbox -> desktop -> fieldm-keys -> fieldm-imd/fieldm-kbd
```

`supervise-daemon` was verified by killing the `fieldm-keys` and
`zirarch-x11-refresh` children; each supervisor created a new child without
changing its own PID.

Stop/start/restart was verified live. A boot-mode restart produced exactly one
supervisor and one child for each service, rather than orphaning a previous
supervisor.

## Xorg log and duplicate keyboard input

The Xorg log now has a real directory and explicit path:

```text
/var/log/fieldm/Xorg.0.log
```

`fieldm-logs` creates the directory/symlink at boot, and `fieldm-session`
passes `-logfile`.

The old X config created two devices on the same `/dev/input/event1`:

```text
On5 touchscreen
On5 keyboard 1
```

`event1` is `sec_touchscreen`, not a keyboard. The second evdev PreInit was
rejected as a duplicate (`PreInit returned 8`). It did not explain dead gpio
hardware buttons: those are handled by `/dev/input/event5` in
`fieldm-keys`, not by Xorg's keyboard input. The duplicate section was removed
from the live config and the Debian rootfs generation already used the
correct single-device config.

## Cold boot evidence

Three cold boots were completed. For each:

- `zirarch-boot-mode` reported started;
- `/run/zirarch-boot-mode.pid` was a live `supervise-daemon`;
- Xorg, matchbox, `simple-desktop`, x11-refresh, fieldm-keys, and IMD ran;
- no `On5 keyboard`/`PreInit returned 8` error appeared;
- the user confirmed the screen and Power/Home/Back/Volume buttons.

Cold boot 2 required a physical USB replug for RNDIS re-enumeration. Cold
boot 3 used a physical power cycle because the `reboot` command returned
without cycling the device. Those transport details did not affect session
startup after SSH/RNDIS returned.
