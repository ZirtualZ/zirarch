# FieldM known work

1. Lock raise now happens once on map, plus on focus/window-state loss; the GTK3 lock binary is ported to GTK4.
2. Status, battery, and lock refresh callbacks skip blanked screens; wake sends a shell refresh command.
3. Recents closes now use `_NET_CLOSE_WINDOW` plus a 2-second existence check, and `_NET_CLIENT_LIST` PropertyNotify refreshes the open view immediately.
4. Browser downloads use the destination/suggested filename and `fieldm-notify` argv; finish/fail notices are connected.
5. Settings/desktop split remains deferred: no behavior-changing page split was applied.
6. Clock app and RTC alarm helper/service removed; remaining desktop entries: Terminal, Files, Browser, Settings, Apps, Packages, Music, Camera (camera entry present); remaining Zirarch helpers include audio, battery, boot mode, browser, camera, clock sync, jack, memory guard, power, backup/restore, suspend, update, tinyplay, and RNDIS.
7. Touch targets use 48 px minimum; CSS `:active` feedback responds at 50 ms; CSS light/dark palettes remain mirrored.
8. Shell launch actions log tap-to-dispatch elapsed microseconds for Settings, Browser, Terminal, Music, Files, and Packages.
9. Quick settings includes brightness and volume scales; volume writes the active tinymix control.
10. Suspend 10x Power/Home/charger/RTC/drain/touch/Wi-Fi/music tests are untested until USB is physically disconnected. Camera kernel patch is built; it needs your flash before bounded rear/front capture. FieldM Camera remains removed.
