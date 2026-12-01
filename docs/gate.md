# Zirarch Gate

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
