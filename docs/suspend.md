# Suspend-to-RAM research

Research date: 2026-11-30. All initial checks were read-only over the live
USB/RNDIS SSH connection.

## Kernel interface

The live kernel `3.10.108-zirarch` exposes:

```text
/sys/power/state          freeze mem
/sys/power/autosleep      off
```

`mem` is available, while userspace currently uses no autosleep policy.
`/sys/power/wakeup_count` exists, but an unbounded read blocked in the live
system because `pm_get_wakeup_count(..., true)` waits while wakeup events are
active. The kernel source documents the race-free protocol:

1. read and save `wakeup_count`;
2. perform userspace preparation;
3. write the saved count back;
4. if that write fails, abort because a wake event occurred;
5. otherwise write `mem` to `/sys/power/state`.

The suspend helper must therefore bound the read as an active-event check:
if it cannot obtain a count, suspend is skipped rather than relying on a
blocking process or `state` alone.

`/sys/kernel/debug/wakeup_sources` is absent at runtime because debugfs is not
mounted/available through this interface. Device wakeup counters below were
read directly from sysfs instead.

## Wake-capable devices

The On5 device tree marks these gpio-key entries `gpio-key,wakeup`:

```text
KEY_POWER     code 116
KEY_HOMEPAGE  code 172
```

Live `/sys/devices/gpio_keys.22/power/wakeup` is `enabled`. Power/Home are
therefore the intended physical wake sources. Volume keys do not have the DT
wakeup property.

Wake-capable power devices observed live:

```text
s2m-rtc                       enabled
i2c 6-0048                    enabled
sm5703-fuelgauge              enabled
sm5703-charger                enabled
ac / battery / usb / ps /
wireless power_supply entries enabled
```

The charger and fuelgauge currently report one active/wakeup event each, and
the battery reports 32 wake events. These provide charger plug/unplug wake
events in addition to gpio keys.

The RTC is `s2m-rtc`, mounted as `/sys/class/rtc/rtc0`, with a writable
`wakealarm` interface. RTC wake is therefore available at kernel level.

## USB/RNDIS

The current live SSH connection is USB gadget RNDIS:

```text
/sys/class/android_usb/android0/state=CONFIGURED
rndis0=192.168.7.2/24
```

The existing address/presence check is insufficient: the RNDIS interface
retains its IP after cable disconnect/reconnect behavior, while
`android0/state` tracks the actual host configuration state. Suspend must be
blocked only while that state is exactly `CONFIGURED`; no other RNDIS state
is a reason to retain the wake/network link.

## Resume obligations

After suspend resume:

1. restore the saved power-mode profile with `zirarch-power`;
2. check `wpa_cli -i wlan0 status` and reconnect only when not `COMPLETED`;
3. restore display/backlight and launch the lock screen from the key daemon;
4. send a shell refresh so stopped status/battery timers restart;
5. leave audio untouched unless a post-wake device error is observed.

Suspend blockers are: disabled-by-user state, `android0/state=CONFIGURED`,
active `mpv`/`tinyplay`/download marker, or an unreadable/unstable
`wakeup_count`.

## Test limitations

The required real suspend sequence cannot be run while this research SSH
session remains attached because `android0/state=CONFIGURED` is a deliberate
blocker. Actual suspend/10x wake, charger wake, RTC wake, drain, touch, Wi-Fi,
and audio-after-resume tests require the USB host to be disconnected and
physical wake interaction. Those results must remain `untested` until that
condition is met.

## Implementation

`zirarch-suspend screen-off` now:

- waits the requested five-second grace period;
- aborts unless `/run/fieldm-screen-blanked` still exists;
- blocks only on the real Android gadget `CONFIGURED` state;
- blocks on `mpv`, `tinyplay`, `wget`, `curl`, or a WebKit download marker;
- reads `wakeup_count` with a two-second bound;
- writes the saved count before writing `mem`, aborting on a race;
- appends structured reasons/results to `/var/log/zirarch-suspend.log`.

The browser creates one `/run/fieldm-downloads/<pointer>` marker per active
download and removes it on finish/failure. The Power/Home key daemon calls
`zirarch-suspend wake` after restoring the framebuffer/backlight, before
showing the lock screen; the wake path restores the selected power mode,
checks `wpa_cli` and reconnects Wi-Fi only when state is not `COMPLETED`, and
the existing shell refresh starts stopped timers.

Suspend remains disabled unless the Settings toggle creates
`/var/lib/zirarch/suspend-enabled`. It must not default ON until ten of ten
real wake cycles pass.

Live validation with the USB host attached:

```text
screen-off grace=5
blocked reason=usb-configured
```

The command exited 0 and did not enter `/sys/power/state`, confirming the
RNDIS/IP-presence behavior was replaced by the real gadget state check.
