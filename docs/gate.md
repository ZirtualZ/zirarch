# Zirarch Gate

## Runtime test report

- Runtime APSTA swap was tested once over USB SSH. DHD loaded
  `bcmdhd_apsta.live.bin` and dmesg confirmed:
  `Firmware up: op_mode=0x0002` and
  `Firmware version = ... (A1 SoftAP)`.
- The test disconnected the upstream link during the firmware down/up swap.
  The channel could not be detected afterward, so the test stopped with
  `Hotspot can't share channel: upstream channel not detected`.
- No phone reboot occurred. `zirarch-gate stop` restored
  `bcmdhd_sta.bin`, reconnected `Hands Wifi`, and returned `wlan0` as managed
  with the expected channel/frequency.
- The earlier STA/P2P firmware hostapd run produced
  `Failed to set channel (freq=2412): -16 (Device or resource busy)` while
  `wlan0` remained connected. That state is now rejected by status.
- APSTA and STA firmware blobs must remain in `/vendor/etc/wifi` on SYSTEM,
  never in the BOOT initramfs. APSTA loading at boot caused a boot loop and
  was reverted.
- Hostapd status is considered enabled only when `hostapd_cli` reports
  `state=ENABLED` and `iw` shows `ap0` as AP.
- The random hotspot password is generated on first Start and stored mode 600
  in `/etc/zirarch-gate/gate.conf`. It is not a source-controlled secret.

**Untested / morning checks**
- Whether the S20 FE sees `Zirtualz-ON5`.
- The S20 FE can associate using the generated password.
- Captive portal pop-up and per-device unlock behavior.
- Hostapd channel EBUSY fallback, if it occurs after a complete APSTA start.
- Normal Stop restoration after a successful hotspot start.

Zirarch Gate joins an upstream Wi-Fi network on `wlan0` and, where supported,
creates a Wi-Fi hotspot on `ap0`. The hotspot must use the upstream channel.

## Setup

Open **Gate** in FieldM or edit `/etc/zirarch-gate/gate.conf` directly:

```text
upstream_ssid=MyNetwork
upstream_password=MyPassword
hotspot_ssid=ZirarchGate
hotspot_password=AtLeastEightCharacters
unlock_duration=30
```

The configuration file is mode `600`. It is not committed to source control.
Valid default unlock durations are `15`, `30`, `60`, and `forever`.

## Operation

```sh
zirarch-gate start
zirarch-gate status
zirarch-gate stop
```

The hotspot uses `10.42.0.1/24`. DHCP is provided by `dnsmasq` with DNS
disabled; Gate's own DNS proxy listens on UDP and TCP port 53.

The portal is served on port 80 at `10.42.0.1`. Visit the portal while
connected to `ZirarchGate`, enter a domain and unlock duration, and the
device will be allowed to resolve that domain and its parent domains for the
selected time.

## Limits

- A device with randomized MAC addresses appears as a new device whenever its
  MAC changes. Disable MAC randomization per network on each client.
- HTTPS sites typed directly into the browser can show certificate warnings.
- DNS filtering is best-effort. DNS-over-HTTPS and DNS-over-TLS can bypass the
  portal filtering. DNS-on-853 is blocked.
- Per-device IP allowlisting with `ipset` is not enabled. This build does not
  add the kernel IP set options or userspace package.
- Gate blocks known public DoH resolver destinations but cannot block every
  possible DoH endpoint.
- If AP/STA firmware switching is not available, option (c) or USB RNDIS
  downstream mode may be required.
