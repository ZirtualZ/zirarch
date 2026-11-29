# Audio routes and policy

## Stock policy

The primary output profile is 48000 Hz, stereo, 16-bit/24-bit PCM on
`AUDIO_DEVICE_OUT_EARPIECE|AUDIO_DEVICE_OUT_SPEAKER|AUDIO_DEVICE_OUT_ALL_SCO|AUDIO_DEVICE_OUT_WIRED_HEADSET|AUDIO_DEVICE_OUT_WIRED_HEADPHONE`.
The fast output profile is 48000 Hz stereo 16-bit PCM.

Inputs include 8000/11025/16000/22050/24000/32000/44100/48000 Hz,
mono/stereo 16-bit PCM. The policy exposes:

- builtin mic
- wired headset mic
- back mic
- third mic
- voice call
- Bluetooth SCO
- remote submix/playback

## Stock mixer paths

The stock reset sets:

| Control | Reset |
|---|---|
| HP HP On | 0 |
| EP EP On | 0 |
| SPK SPK On | 0 |
| MIC1 MIC1 On | 0 |
| MIC2 MIC2 On | 0 |
| MIC3 MIC3 On | 0 |
| ADCL/ADCR MIC switches | 0 |

Output routes:

- `media-speaker`: `route-ap` plus `dev-speaker`
- `media-handset`: `route-ap` plus `dev-handset`
- `media-headset`: `route-ap` plus `dev-headset`
- `media-headphone`: `media-headset`
- `media-speaker-headset`: `route-ap` plus `dev-speaker-headset`

Input routes:

- `dev-main-mic`: MIC1L/MIC1R
- `dev-2nd-mic`: MIC3L/MIC3R
- `dev-dual-mic`: MIC1L and MIC3R
- `dev-headset-mic`: MIC2L/MIC2R

## Live controls

Live card: `Universal3475-I2S`.

Playback controls:

- `Speaker` (0-15, live 3)
- `Headphone` (0-63, live 57)
- `Earphone` (0-15)
- `DAC Gain` (0-151)
- `SPK SPK On`, `EP EP On`, `HP HP On`
- `AudioMixer CH1/CH2/CH3` selectors and route controls

Live `amixer -c0 contents` exposes these controls. XML control names
corresponding to the speaker/earpiece/headset output switches are present.
The default playback command `speaker-test -D plughw:0,0 -c1 -t sine -l1`
returns inappropriate ioctl for the card. `plughw:0,1/0,2/0,3/default` and
44100/48000 WAV aplay tests also return inappropriate ioctl. Speaker tone:
NOT HEARD.

## EarSmart

Live earSmart sysfs exists under `/sys/devices/virtual/earsmart/control`.
The firmware candidates were copied to:

- `/lib/firmware/audience-es804-fw.bin`
- `/lib/firmware/audience-es804-data.bin`
- `/lib/firmware/es305_fw.bin`
- `/lib/firmware/es305_fw_bypass.bin`

No live dmesg `request_firmware` name or loaded firmware version was
confirmed. Status: earSmart firmware not proven loaded.

## Mic test

The stock main-mic route is `dev-main-mic`. Live `arecord` returned
inappropriate ioctl, so mic playback: untested.

Playback controls and routes are implemented in
`/usr/bin/zirarch-audio` with stock XML expansion. PCM playback is still
blocked by inappropriate ioctl on the live kernel codec.
