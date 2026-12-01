# FieldM known work

1. Boot-mode, x11-refresh, and fieldm-keys use supervise-daemon; 3/3 cold boots passed after user screen/button confirmation.
2. Session restart now clears stale component supervisors, restarts x11-refresh/keys, starts IMD, and keeps fieldm-kbd running hidden until a keyboard lease exists.
3. Xorg logs to `/var/log/fieldm/Xorg.0.log`; duplicate `/dev/input/event1` keyboard X config was removed.
4. Suspend implementation is present and USB `CONFIGURED` blocks entry; 10x Power/Home/charger/RTC wake, 30-minute drain, touch/Wi-Fi/audio after wake, music/download blocking remain untested until USB is disconnected.
5. Camera launcher/helper remain removed; Hardware Test only checks camera node presence.
6. FIMC-IS kernel patch is live in kernel #20. Front app preview was not confirmed; helper bytesused/nonzero remained zero and the screen stayed dark. Rear and photo save/view remain untested; no camera PNG/PPM/binary is committed.
7. RTC alarm is not a tested suspend wake source; no alarm may be programmed without approval.
8. Lock, blank timers, recents events, browser download notifications, GTK4 lock, touch feedback, quick volume, Clock cleanup, and tap logging are implemented from the prior pass.
9. `/var/log/fieldm` is RAM-backed with symlinks; Xorg and component logs are available for recovery.
10. Unrelated dirty build/screenshots and generated binaries in the repository are intentionally not committed.
11. Zirarch Gate source, docs, and OpenRC/FieldM integration are implemented for simultaneous Wi-Fi client/AP mode without `ipset`. Live AP/STA firmware switching, hostapd, dnsmasq, portal behavior, and hotspot client testing remain untested. The Gate app, upstream scan, laptop hotspot connect, captive portal, per-device unlock/remove, normal Wi-Fi restoration, and USB SSH restoration remain unconfirmed.
12. Gate is installed and pinned to the live FieldM homescreen catalog. The live app opens, the shell reports upstream Wi-Fi, and `gate.desktop` resolves to `fieldm-gate`; desktop tap/scan/start testing remains unconfirmed.
13. Gate now defaults to hotspot `Zirtualz-ON5` with password `Zirtualz` and shows a plain validation error for passwords under eight characters. Live Start successfully created AP `Zirtualz-ON5` on channel 1 while `Hands Wifi` remained connected; live laptop hotspot, portal, DNS, unlock/remove, and Stop restoration remain unconfirmed.
