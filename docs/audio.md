# Audio routes and policy

## Root cause

The Zirarch 3.10 kernel exposes the legacy 32-bit ALSA PCM ABI. Debian trixie
armhf uses 64-bit `time_t`, so its normal alsa-lib client builds
`struct snd_pcm_sync_ptr` with a 64-bit `snd_timespec`. That causes alsa-lib to
issue the 64-bit `SNDRV_PCM_IOCTL_SYNC_PTR` value (the `/usr/include` 0x41
direction/group with command 0x23, size 0x88). The phone kernel rejects that
ioctl with `ENOTTY` ("Inappropriate ioctl for device"). Direct `aplay` and
other normal alsa-lib applications fail at PCM open for the same reason.

Tinyalsa is built from a pinned source revision in
`prepare-on5-debian-rootfs.sh` with:

```sh
CFLAGS="-O2 -D_TIME_BITS=32 -D_FILE_OFFSET_BITS=32 -I/usr/src/zirarch/tinyalsa/include"
```

The 32-bit layouts produce the old 0x84-byte sync-pointer call accepted by the
kernel. The image installs `tinyplay`, `tinymix`, `tinycap`, `tinypcminfo`, and
`libtinyalsa` under `/usr/local`; no `LD_LIBRARY_PATH` is required.

The stock XML does not select a user loudness for the output path, and the stock
speaker setting is 3 out of 15. Routing with the old `zirarch-audio` script
therefore left playback nearly silent even after PCM worked. The current script
uses tinyalsa directly and restores a saved raw control value after every route.

## Output controls and routes

The live card is `Universal3475-I2S`. The output controls are:

| Route | Tinyalsa control | Range |
|---|---|---:|
| speaker | `Speaker Volume` | 0-15 |
| headphones | `Headphone Volume` | 0-63 |
| earpiece | `Earphone Volume` | 0-15 |

`zirarch-audio` persists one value per output in
`/var/lib/zirarch/volume`, then restores the applicable value after expanding a
stock XML route. The volume keys adjust the active control by one raw step, and
zero mutes that output. The existing FieldM notification overlay reports the
result.

```sh
zirarch-audio route speaker
zirarch-audio up
zirarch-audio down
zirarch-audio status

tinymix -D 0 get 'Speaker Volume'
tinymix -D 0 set 'Speaker Volume' 15
tinymix -D 0 contents
```

Aliases `headset`/`headphones` and `handset`/`earpiece` select the corresponding
output. `zirarch-audio jack` chooses speaker or headphones from the h2w switch.

## Playback

The codec driver resets `Speaker Volume` to 3 when a PCM stream closes.
`/usr/local/bin/tinyplay` is a wrapper around the real tinyalsa utility at
`/usr/local/libexec/zirarch-tinyplay`; it reapplies the saved active-output
volume after every successful or failed playback. Two back-to-back complete
stream tests leave the full `tinymix contents` output unchanged.

Working direct playback commands:

```sh
zirarch-audio route speaker
tinymix -D 0 set 'Speaker Volume' 15
tinyplay file.wav -D 0 -d 0
```

The audio file must use a supported 16-bit PCM format; 48000 Hz stereo is the
tested media profile. The normal music player cannot use mpv's alsa output.
Instead, `zirarch-mpv` asks mpv for a 48000 Hz stereo WAV stream on standard
output and pipes it to tinyplay:

```sh
zirarch-mpv --really-quiet file.mp3
zirarch-music list
zirarch-music play /root/Music/file.mp3
```

FieldM's music UI launches `zirarch-mpv` with its IPC socket, so pause, seek,
next, and previous remain mpv operations while PCM output bypasses alsa-lib.

WebKit is linked to both GStreamer and the system `libasound`; browser audio
still reaches the incompatible 64-bit-time alsa-lib path. It is therefore not
available through this music-only bridge. Browser playback would require a
separate alsa-lib build with `_TIME_BITS=32`, plus a runtime configuration for
WebKit/GStreamer's ALSA sink.

## Microphone

The stock main-mic route is `dev-main-mic` (MIC1L/MIC1R). Capture and playback
are tested at 48000 Hz, stereo, S16_LE:

```sh
zirarch-audio route main-mic
tinycap /tmp/mic.wav -D 0 -d 0 -c 2 -r 48000 -b 16 -t 3
zirarch-audio route speaker
tinyplay /tmp/mic.wav -D 0 -d 0
```

The live test recorded 147456 frames (3.072 seconds) and played the WAV back
without ioctl errors. Use the `dev-2nd-mic` stock path with
`zirarch-audio route sub-mic` for the rear microphone.

## Stock mixer policy

The stock reset clears the output switches (`HP HP On`, `EP EP On`,
`SPK SPK On`) and the MIC1/MIC2/MIC3 switches before each expanded route.
`route-ap` enables the application mixer path:

- `media-speaker`: `route-ap` plus `dev-speaker`
- `media-handset`: `route-ap` plus `dev-handset`
- `media-headset`: `route-ap` plus `dev-headset`
- `media-headphone`: `media-headset`
- `media-speaker-headset`: `route-ap` plus `dev-speaker-headset`

Input paths:

- `dev-main-mic`: MIC1L/MIC1R
- `dev-2nd-mic`: MIC3L/MIC3R
- `dev-dual-mic`: MIC1L and MIC3R
- `dev-headset-mic`: MIC2L/MIC2R

EarSmart firmware files are installed from the stock blobs under
`/lib/firmware`; live firmware loading is hardware/driver controlled.
