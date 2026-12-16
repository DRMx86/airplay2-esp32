<p align="center">
  <b>Enjoying this project?</b> It is built and tested in my free time. A small
  donation helps buy test hardware and keeps the development going. Thank you! ❤️
  <br><br>
  <a href="https://www.paypal.com/donate/?business=VGY3ZM78NAL78&no_recurring=0&currency_code=EUR"><img src="https://img.shields.io/badge/Donate-PayPal-ff5e5b?style=for-the-badge&logo=paypal&logoColor=white" alt="Donate with PayPal"></a>
</p>

<p align="center">
  <a href="images/airplay-esp32.png"><img src="images/airplay-esp32.png" alt="ESP32 AirPlay 2 wireless audio receiver" width="100%"></a>
</p>

# ESP32 AirPlay 2

> [!NOTE]
> **This is a fork** ([`DRMx86/airplay2-esp32`](https://github.com/DRMx86/airplay2-esp32))
> of [Kristian8606/airplay-esp32](https://github.com/Kristian8606/airplay-esp32),
> set up for the **ESP32-S3 N8R2** (8 MB flash, 2 MB quad PSRAM). **This branch
> (`airplay-to-usb-uac-n8r2`) outputs to a USB DAC dongle** (USB Audio Class
> 1.0 / 2.0) on the S3's native USB port instead of an I2S DAC; the I2S version
> lives on the `n16r8-i2s-ci` branch, the N16R8 USB version on `airplay-to-usb-uac-n16r8`. **The 2 MB PSRAM is tight: the buffers are reduced (see below).** It has been run on hardware with a ZiShan Z1 and a Dell AC511 soundbar. A GitHub Actions workflow builds the
> firmware (see [Prebuilt firmware (GitHub Actions)](#prebuilt-firmware-github-actions)).
> The USB host code is derived from the `webradio-to-USB-Audio` branch of
> [DRMx86/AirPlay-to-USB-Audio](https://github.com/DRMx86/AirPlay-to-USB-Audio).

**A wireless AirPlay 2 speaker built from a low-cost ESP32-S3 board, a USB
DAC dongle and the speaker of your choice.**

The board shows up next to your HomePods in the AirPlay menu of an iPhone,
iPad, Mac or Apple TV. Play to it on its own or **group it with other
AirPlay 2 speakers**: every speaker in the group plays each sample at the same
moment, kept together by AirPlay 2's **PTP clock**. Build one for the kitchen,
one for the office and a stereo pair for the living room.

- 🏠 **Multiroom**: a real AirPlay 2 receiver, in sync with HomePods, Apple TV
  and other AirPlay 2 speakers.
- 🎵 **High-quality stereo**: lossless **ALAC 48 kHz / 24-bit** and
  44.1 kHz / 16-bit, **AAC 44.1 / 48 kHz** decoded with Fraunhofer FDK at
  32-bit output precision, followed by float DSP and USB audio output (up to 32-bit, whatever the DAC offers).
- 🏡 **Apple Home / HomeKit**: add the speaker to a room, see album artwork
  and track information, and control playback and volume from the Home app.
- 🔀 **Follows the source**: the USB DAC is switched between 44.1 and 48 kHz
  with the stream, so nothing is resampled.
- 🎛️ **Web interface**: 2 × 24-band parametric EQ / active crossover,
  loudness, stereo / mono / left / right routing, output latency with a wired
  measurement, Wi-Fi, firmware updates over Wi-Fi, live logs, and a status LED
  on the main page showing which USB DAC is connected (green with its name,
  red when none).
- 🔌 **Extras**: amplifier power switching, an RGB VU LED and optional
  hardware buttons (play/pause, next, previous, volume).

> [!NOTE]
> **The project is under active development.** Features, defaults and wiring
> may still change, and this README is updated with every change. See
> [Limitations](#limitations).

## Contents

- [Gallery](#gallery)
- [Apple Home / HomeKit](#apple-home--homekit)
- [How it works](#how-it-works)
- [What you need](#what-you-need)
- [Assembly and wiring](#assembly-and-wiring)
- [Installation](#installation)
- [First start](#first-start)
- [Settings](#settings)
- [Technical details](#technical-details)
- [Limitations](#limitations)
- [Troubleshooting and logs](#troubleshooting-and-logs)
- [Licenses and credits](#licenses-and-credits)

## Gallery

Click an image to open it full size.

<table>
  <tr>
    <td align="center" width="50%">
      <a href="images/wiring-max98357a.png"><img src="images/wiring-max98357a.png" alt="ESP32-S3 + MAX98357A I2S amplifier + speaker" width="100%"></a>
      <br><sub><b>I2S build (branch <code>n16r8-i2s-ci</code>):</b> ESP32-S3 + MAX98357A I2S amplifier + one speaker</sub>
    </td>
    <td align="center" width="50%">
      <a href="images/wiring-pcm5102a-2way.jpg"><img src="images/wiring-pcm5102a-2way.jpg" alt="ESP32-S3 + PCM5102A DAC + 2-channel amplifier, woofer and tweeter" width="100%"></a>
      <br><sub><b>Active 2-way build (I2S branch):</b> ESP32-S3 + PCM5102A DAC + 2-channel amplifier, woofer + tweeter</sub>
    </td>
  </tr>
</table>

## Apple Home / HomeKit

**Add the speaker to Apple Home** and assign it to a room. During AirPlay
playback, the Home app shows album artwork and track information, with
playback and volume controls.

<table>
  <tr>
    <td align="center" width="50%">
      <a href="images/IMG_1578.jpg"><img src="images/IMG_1578.jpg" alt="ESP32 AirPlay speaker in Apple Home showing album artwork, track information and playback controls" width="280"></a>
    </td>
    <td align="center" width="50%">
      <a href="images/IMG_1579.jpg"><img src="images/IMG_1579.jpg" alt="Another ESP32 AirPlay speaker in Apple Home showing current album artwork and volume controls" width="280"></a>
    </td>
  </tr>
</table>

HomeKit integration, album artwork support, manufacturer and model can be
configured under **AirPlay Receiver** in `idf.py menuconfig`.

## How it works

1. **The board announces itself as an AirPlay 2 speaker** on your network
   (mDNS), with the audio formats it can play.
2. **The sender picks a format** for each stream and sends the audio over
   Wi-Fi: ALAC or AAC, 44.1 or 48 kHz.
3. **The board plays every sample at the moment the sender asked for**, timed
   from the group's PTP clock, after EQ, loudness and volume.
4. **Speakers never talk to each other.** Timing comes from the sender, so
   adding a room is just ticking one more speaker in the AirPlay menu.

```
          iPhone / iPad / Mac / Apple TV   (AirPlay 2 over Wi-Fi, PTP clock)
                          │
       ┌──────────────┬───┴──────────┬──────────────┐
       ▼              ▼              ▼              ▼
     ESP32          ESP32          ESP32         HomePod
    Kitchen        Office      Living room L    (any other
       │              │        Living room R    AirPlay 2
  USB DAC dongle  USB DAC + amp  (two boards)    speaker)
       │              │              │
    speaker      woofer +        speakers
                  tweeter
```

## What you need

| Part | Notes |
|---|---|
| **ESP32-S3 board with 8 MB flash and 2 MB PSRAM** (**N8R2**), e.g. ESP32-S3-DevKitC-1 N8R2 | The N8R2 uses **quad** PSRAM (GPIO 35-37 stay free). 2 MB is enough only with the reduced buffers of this branch (set in `sdkconfig.defaults.esp32s3`, menu *PSRAM Buffer Sizes*). Boards with 8 MB octal PSRAM should use the N16R8 branch. |
| **Audio output**: a **USB DAC dongle** | Any USB Audio Class 1.0 or 2.0 DAC / headphone adapter / sound card with **stereo PCM output** that works at **full speed (12 Mbit/s)** and takes 44.1 and 48 kHz. The ESP32-S3 is the USB *host*, so it needs a USB-C OTG adapter (or an A-to-C cable) on the **native USB port** (GPIO 19/20), and **5 V on VBUS** for the dongle (see [Assembly and wiring](#assembly-and-wiring)). High-speed-only UAC 2.0 devices do not work. |
| **Analogue amplifier**, if the DAC has no amplifier | Any size: mini (PAM8403, 2 × 3 W), medium or powerful (TPA3110 / TPA3116, TDA7498…), one- or two-channel. A dongle with a headphone output can also drive powered speakers directly. |
| **Speaker(s)**, 4–8 Ω | One full-range driver, a stereo pair, or a woofer + tweeter pair (see [Option B](#option-b--dac--any-amplifier)). |
| **Power supply** | 5 V USB (≥ 1 A) for the ESP32-S3; a separate supply for a larger amplifier (e.g. 12 V ≥ 2 A, as your amplifier requires). |
| **Enclosure** | 3D-printed, wooden or an existing speaker box. |
| USB-C OTG adapter / cable | For the dongle on the native USB port. Flashing and the log use the **other** (UART) port. |

**Sender and network**

- Any Apple device with AirPlay 2: **iPhone, iPad, Mac or Apple TV**.
- A **2.4 GHz Wi-Fi** network with a good signal where the speaker stands (the
  ESP32-S3 has no 5 GHz radio).

## Assembly and wiring

### USB DAC dongle

The ESP32-S3 DevKitC-1 has two USB-C ports:

| Port | Use |
|---|---|
| **UART** (USB-to-serial bridge) | power, flashing and the log (`idf.py flash monitor`, console on UART0, GPIO 43/44) |
| **USB** (native, GPIO 19 D−, GPIO 20 D+) | **the DAC dongle**: the ESP32-S3 is the USB host here |

1. Plug the DAC into the native **USB** port through an OTG adapter.
2. Make sure the dongle gets **5 V on VBUS**: a powered OTG adapter / hub, the
   board's own OTG power option (see your board's schematic), or a load
   switch driven by a GPIO (**USB DAC Output → VBUS enable GPIO** in
   `menuconfig`, default −1 = none).
3. Power the board from the **UART** port and open the log. When the dongle is
   recognised you see `USB DAC: "<name>"` and
   `USB DAC streaming at 44100 Hz`.

The firmware picks the stereo PCM alt-setting with the most bits (up to 32,
else 24, else 16), sets the sample rate on the DAC (UAC 2.0 clock source or
UAC 1.0 endpoint) and pins the DAC's own volume at 0 dB: AirPlay volume is
applied in the DSP chain. Plug and unplug at any time: with no DAC the audio is
discarded at real-time speed so AirPlay keeps running.

> [!NOTE]
> The S3's USB host is full-speed only, so a UAC 2.0 device that only works at
> high speed is not supported, and 96 kHz and above are not offered by
> AirPlay anyway. Flash and monitor through the **UART** port: while the USB
> host is active the native port cannot be used for flashing or logging.

### USB DAC compatibility and sound quality

- **Hubs.** USB host hub support is enabled, so DACs that sit behind an internal
  hub (soundbars, some docks) enumerate. A device that exposes no audio
  interface (a phone or player in file-transfer mode) is skipped; the log lists
  each non-audio interface it finds.
- **Volume knob and buttons.** If the DAC also has HID media keys (the Dell
  AC511's rotary knob, play/pause, next, previous, mute), they are read and sent
  to the AirPlay sender as remote commands. The sender stays the volume master:
  a knob turn is one volume step on the iPhone / Mac. This works without any
  GPIO buttons and needs an AirPlay session to be connected.
- **DACs that do not take the stream's rate.** The firmware reads the sample
  rates the DAC lists (UAC 1.0 format descriptor, UAC 2.0 clock source). If the
  stream's rate (44.1 kHz for realtime ALAC) is not listed, the DAC is run at
  48 kHz and the audio is resampled with linear interpolation. The log shows the
  list (`rates: ...`) and `DAC does not list 44100 Hz: running it at 48000 Hz,
  resampling`. DACs that list the rate, and any DAC whose list cannot be read,
  are not resampled.
- **16-bit DACs.** When the output is rounded to 16 bits it is dithered (TPDF,
  ±1 LSB), which avoids the grainy sound of plain rounding at lower volumes.
  Samples that are already exact at 16 bits (silence, a 16-bit source at full
  volume) pass through unchanged.
- **Louder output on a quiet DAC.** The DAC's own volume is normally pinned at
  0 dB. **USB DAC Output → Run the DAC's own volume at its maximum for DACs with this name**
  (`menuconfig`, default empty = off) sets it to the DAC's maximum for DACs whose
  name contains the text; the defaults use `ZiShan`. This only helps if the
  DAC's volume range goes above 0 dB (the range is logged as
  `FU n volume range …`) and it can clip loud music at full sender volume.
- **Not supported.** The S3's USB host has a 1 KiB FIFO, so isochronous
  endpoints that declare more than about 596 bytes per packet cannot be opened.
  Some full-speed players that declare 1023-byte endpoints (for example a Sony
  Walkman in USB-audio mode) fail with `EP MPS (1023) exceeds supported limit`.
  Asynchronous DACs are streamed without their feedback endpoint, so a slow
  clock drift between the DAC and the stream is possible on those.

### Speaker wiring

The DAC has a **left and a right output**. Use **Speaker wiring** and
**This speaker plays** on the EQ page to route them.

| Setup | Connection | Setup on the EQ page |
|---|---|---|
| **Stereo speaker** (two drivers, left and right) | L OUT → CH1 → left speaker, R OUT → CH2 → right speaker | **Full range** · **Stereo** |
| **One speaker on a one-channel amplifier** | L OUT → amp input | **Full range** · **Mono** |
| **Active 2-way (woofer + tweeter)** | L OUT → CH1 → **woofer**, R OUT → CH2 → **tweeter** | **Bi-amp** · **Mono**, with **Tweeter on Amp R** |
| **Stereo pair from two boards** | each board drives its own speaker | **Left** on one board and **Right** on the other. Choose wiring on each board to match its speaker |
| **Powered speaker / active subwoofer** | L/R OUT → its line input | **Stereo**, or **Mono** with a low-pass for a subwoofer |

**Active 2-way crossover** (one example, adjust to your drivers):

1. Open `http://<board-ip>/eq` and choose **Bi-amp** and **Mono**.
2. Choose the crossover frequency and slope in **Crossover**, then set
   **Tweeter on** to the amplifier output that drives the tweeter.
3. Choose **Apply & Save** and confirm the wiring.
4. Tweeters are usually louder: lower the tweeter's **Level** in
   **Crossover** until both drivers sound balanced. Each driver's level
   comes after the crossover and works with EQ off too.
5. To EQ the whole speaker, enable EQ and adjust **Shared EQ**. The crossover
   sends the appropriate part of the corrected signal to each driver.

> [!WARNING]
> Always set the tweeter's high-pass **before** playing loud. Full-range
> bass destroys a tweeter in seconds. The per-output **Mute** buttons on the
> EQ page help while setting up.

**Power:** the ESP32-S3 runs from USB 5 V (UART port) and the dongle from VBUS;
a larger amplifier gets its own supply (e.g. 12 V ≥ 2 A). Connect the grounds of the DAC and the
amplifier (the signal ground).

### Optional extras

| Function | Default GPIO | Notes |
|---|---|---|
| Amplifier enable / standby | 21 | switches the amplifier on while AirPlay is connected and off 5 minutes after it disconnects; active high or low |
| WS2812 RGB VU LED | 38 | the on-board LED of many DevKitC boards; VU / colour music while playing |
| Buttons: play/pause, next, previous, volume − / + | disabled | any free GPIO, to GND |
| Wired latency measurement (ADC loopback) | 7 | DAC output → coupling capacitor + bias divider → ADC pin |

## Prebuilt firmware (GitHub Actions)

The workflow [`.github/workflows/drmx86-esp32s3-n8r2-usb-uac-build.yml`](.github/workflows/drmx86-esp32s3-n8r2-usb-uac-build.yml)
builds the firmware with ESP-IDF v6.1 for `esp32s3` (N8R2 settings, USB DAC
output) on every push to this branch and tag `usb-uac-v*`, and can be started
by hand from the **Actions** tab (**Run workflow**).

Each run uploads an artifact `airplay2-esp32-usb-uac-<version>-esp32s3-n8r2`:

| File | Use |
|---|---|
| `airplay2-esp32-usb-uac_<version>_esp32s3_n8r2_merged.bin` | complete image for a first flash at offset `0x0` (bootloader, partition table and app) |
| `airplay2-esp32-usb-uac_<version>_esp32s3_n8r2_app-ota.bin` | app only, for **Firmware Update** in the web interface; keeps the saved Wi-Fi, name and EQ |
| `bootloader.bin`, `partition-table.bin`, `ota_data_initial.bin`, `flasher_args.json` | separate parts, if you flash them yourself |
| `SHA256SUMS.txt` | checksums |

For a tag such as `usb-uac-v4.5.13` the files are also attached to the GitHub
Release.

First flash of the merged image (use `esptool` v4 or later) through the
**UART** port:

```bash
esptool.py --chip esp32s3 -p PORT write_flash 0x0 airplay2-esp32-usb-uac_<version>_esp32s3_n8r2_merged.bin
```

## Build

The firmware builds with **ESP-IDF v6.1.x** on Linux, macOS and Windows.
Everything it needs is in this repository, the AirPlay core included
(`components/ap2_core`, `components/apple_clock`); the ESP-IDF component
manager fetches only Espressif's components (mDNS, libsodium, the audio
codecs and so on).

| | Linux and macOS | Windows |
|---|---|---|
| ESP-IDF v6.1, once | `git clone -b v6.1 --recursive https://github.com/espressif/esp-idf.git ~/esp-idf-v6.1`, then `~/esp-idf-v6.1/install.sh esp32s3` | Espressif's installer for Windows, version v6.1 ([guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/windows-setup.html)) |
| In every new terminal | `. ~/esp-idf-v6.1/export.sh` | the ESP-IDF terminal the installer adds |

Then, in the repository:

```bash
idf.py set-target esp32s3
idf.py menuconfig
idf.py -p PORT build flash monitor
```

`menuconfig` is optional: the defaults work ([Configure](#3-configure-optional)).
The port is `/dev/cu.usbmodem…` on a Mac, `/dev/ttyACM0` on Linux and `COMx`
on Windows.

> [!NOTE]
> **Windows:** make a new clone if yours was made with
> `core.autocrlf=true` before this version. The repository's
> `.gitattributes` now checks every text file out with LF line endings, but
> an old clone keeps its CRLF files.

## Installation

### 1. Install ESP-IDF

The firmware is built with **ESP-IDF v6.1**. Follow Espressif's
[installation guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/index.html),
then open a terminal with the ESP-IDF environment loaded
(`source ~/esp-idf/export.sh`, or the path where you installed it).

### 2. Get the code

```bash
git clone https://github.com/DRMx86/airplay2-esp32.git
cd airplay2-esp32
```

### 3. Configure (optional)

```bash
idf.py set-target esp32s3
idf.py menuconfig
```

| Menu | What you can set |
|---|---|
| **USB DAC Output** | core for the USB tasks, VBUS enable GPIO, keep-running on pause, default output latency of your DAC, wired latency measurement, web admin password |
| **AirPlay Receiver** | setup Wi-Fi name and password, HomeKit pairing, artwork, speaker model, optional AAC limiter, hardware buttons |
| **Amplifier Power Control** | amplifier enable GPIO, active level, power-off delay |
| **RGB Audio/VU LED** | LED on/off, GPIO, brightness, modes |
| **AirPlay Logs and Diagnostics** | log detail |

The defaults work for a self-powered dongle on the native USB port, so this step can be skipped.

### 4. Build and flash

Connect the board's **UART** port to your computer and run:

```bash
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

On Windows the port is `COMx`, on Linux usually `/dev/ttyACM0`. Flashing
keeps the saved Wi-Fi, name and EQ.

### 5. Updates

Later versions can be installed **over Wi-Fi**: on the board's main page,
**Firmware Update** → choose `build/airplay-esp32_<version>.bin` →
**Upload Firmware**. The web interface is part of the firmware and is updated
with it.

## First start

1. **Connect to Wi-Fi.** A new board opens the access point
   **`ESP32-AirPlay-Setup`**. Join it with a phone or laptop; the setup page
   opens by itself (or go to `http://192.168.4.1/`). Choose your network,
   enter the password, **Connect to WiFi**.
2. **Name the speaker.** Find its IP address in your router (or the serial
   log), open `http://<board-ip>/` and set **AirPlay Device Name**, e.g.
   *Kitchen*. Until then it is called *ESP32 AirPlay* plus a short code.
   To change that **built-in default** in the source, see
   [Changing the default AirPlay name](#changing-the-default-airplay-name).
3. **Play.** On an iPhone or iPad open Control Center → the **AirPlay** icon
   and pick the speaker; on a Mac use the AirPlay menu or the Music app; on an
   Apple TV use the audio output in Control Center.
4. **Group it.** Tick several speakers in the same AirPlay menu (HomePods,
   other boards, other AirPlay 2 speakers) and they play together.
5. **Add it to Apple Home** to assign a room and access artwork and playback
   controls (see [Apple Home / HomeKit](#apple-home--homekit)).

> [!TIP]
> If your DAC or amplifier adds delay (a DSP, a soundbar input), set
> **Output Latency** on the main page so this speaker stays in sync with the
> rest of the group. With a wired loopback to GPIO 7 the board can measure it
> itself (**Measure**).

## Settings

Everything is configured in the browser at `http://<board-ip>/`.

### Main page

| Card | What it does |
|---|---|
| **Playback** | play/pause, next, previous and volume of the current AirPlay sender |
| **WiFi Network** | scan and change the network |
| **Device Settings** | the AirPlay name |
| **Output Latency** | delay of your hardware after the ESP (DAC, DSP), so all speakers in a group stay in sync; *Measure* runs a wired loopback test |
| **Firmware Update** | OTA update with a `.bin` file |
| **System** | IP, MAC, memory, firmware, uptime, reset reason, Wi-Fi network, signal, channel, PHY and BSSID; restart |
| **Reset** | **Reset HomeKit** forgets pairing and keeps Wi-Fi/audio settings; **Factory Reset** erases all saved data and restarts for Wi-Fi setup |
| **Audio EQ / System Logs / WiFi Speedtest** | links to the pages below |

### Audio EQ page (`/eq`)

| Card | What it does |
|---|---|
| **Speaker wiring** | **Full range** for two full-range outputs. **Bi-amp** splits the signal between a woofer and a tweeter, with an adjustable Linkwitz–Riley crossover and a selectable tweeter output. |
| **This speaker plays** | **Mono** mixes L and R. **Left** or **Right** feeds the selected input to both outputs, including both drivers in bi-amp. **Stereo** sends L to amp L and R to amp R and is available in Full range. |
| **Equalizer** | **Stereo** has separate Left and Right EQ. **Mono**, **Left** and **Right** use Shared EQ before the signal goes to both outputs. Each EQ supports up to **24 biquad filters** and a preamp. In Bi-amp, the crossover also provides driver level, delay and polarity controls. |
| **Loudness** | ISO 226 compensation restores bass and treble at low volumes. Loudness settings save immediately. |
| **Apply while adjusting** | Previews channel selection, EQ and crossover adjustments on the current wiring. Bi-amp frequency has a logarithmic slider from 800 Hz to 8 kHz and a numeric entry. |
| **Apply & Save** | Applies and saves the wiring, input role, crossover and EQ settings. Changes to wiring or the tweeter output require confirmation. |

Filters are recalculated for the stream's sample rate (44.1 or 48 kHz), so a
crossover stays at the same frequency whatever the source.

To import room correction, select **Generic** in the REW EQ window and use
**Export filter settings as text**. Load the file with **Import REW** in
Shared EQ, Left EQ or Right EQ. In Stereo, **Import REW for both** loads the
same filters into both channels. The import replaces the selected EQ's bands
with the active peaking (PK) filters from the file. Use **Apply & Save** to
keep the settings after a restart.

In Bi-amp, measure with both drivers playing through the crossover, then
import that measurement's filters into **Shared EQ**. If you update from an
older firmware with saved per-output EQ, your correction stays active
until you import into Shared EQ or choose **Use Shared EQ**.

### Other pages

- **`/logs`**: live log of the board over WebSocket.
- **`/speedtest`**: ping, download and upload between the browser and the
  board, to check Wi-Fi where the speaker stands.

**Resetting the speaker:** both reset actions ask for confirmation and stop
AirPlay before erasing data. **Factory Reset** additionally requires typing
`ERASE ALL`; it clears Wi-Fi networks, name, EQ/routing/preamps, loudness,
volume, output latency and pairing keys. After a HomeKit reset, remove the
old speaker entry from Apple Home before adding it again. The installed
firmware and its build-time defaults remain in place.

**Security:** with a **Web UI admin password** set in `menuconfig`, firmware
updates, restart, both reset actions, Wi-Fi and name changes and the latency settings and test
require the user `admin` and that password.

## Technical details

### Audio formats

The receiver advertises these formats; the sender chooses one per stream:

| Transport | Codec | Rate | Bit depth | Frames / packet |
|---|---|---|---|---|
| Realtime UDP (type 96) | ALAC | 44.1 kHz | 16-bit | 352 |
| Buffered TCP (type 103) | ALAC | 44.1 kHz | 16-bit | 352 |
| Buffered TCP (type 103) | ALAC (lossless) | 48 kHz | 24-bit | 352 |
| Buffered TCP (type 103) | AAC-LC | 44.1 / 48 kHz | F24 profile, decoded to 32-bit | 1024 |

All formats are **stereo**. 5.1 / 7.1 is not advertised; for wireless
surround from an Apple TV see the sister project
[esp32-airplay2-surround](https://github.com/Kristian8606/esp32-airplay2-surround).

- **The sender decides the format**, from the formats the speaker announces
  and from what the content offers. Music from Apple Music typically arrives as
  AAC 48 kHz; system audio, screen mirroring and many apps use realtime ALAC
  44.1 kHz.
- **Format changes mid-stream.** Every audio packet carries its format in the
  RTP SSRC. The board switches codec, bit depth or rate per packet, without a
  new SETUP, and only after the packet has authenticated. A rate change
  (44.1 ↔ 48 kHz) reprograms the DAC's sample rate at the right moment with a
  short gap, and the timeline stays continuous.

### Signal path

1. **Decoding.** **AAC** is decoded with **Fraunhofer FDK AAC** through a
   32-bit output API: signed 32-bit straight to float, without a 16-bit step.
   **ALAC** uses Espressif's decoder; 24-bit samples also go straight to
   float.
2. **Optional AAC limiter.** The experimental FDK limiter keeps S32 output
   and compensates its lookahead in the PCM RTP timestamps: 720 frames at
   48 kHz or 661 at 44.1 kHz (about 15 ms). The project defaults enable it.
   Use **Test FDK PCM limiter (S32, lookahead compensated)** in `menuconfig`
   to toggle it. ALAC bypasses it.
3. **DSP** in 32-bit float: source routing, EQ / crossover, loudness, volume.
4. **USB audio** at the stream's rate (44.1 or 48 kHz). Float PCM is converted
   to signed 32-bit with saturation, queued in 480-frame blocks and sent as one
   isochronous packet per 1 ms USB frame, in the widest sample format the DAC
   offers (32, 24 or 16-bit; narrower formats keep the most significant bits).

### Synchronisation

Playback is scheduled from the sender's **PTP clock**: each packet carries
an RTP timestamp, and the board plays every sample at the time the sender
asked for. The output rate is fine-tuned live to follow the sender (the number
of frames in each 1 ms USB packet varies, no stops), so grouped speakers stay
together over hours. The time a block leaves the USB bus is reconstructed from
the exact 1 ms USB frame clock, so the timing is not limited by the jitter of
the USB transfer callbacks. A DAC that follows the packet rate (adaptive mode,
most dongles) plays at the tuned rate; one locked to its own clock drops or
repeats a sample now and then instead.
The **output latency** of your DAC or DSP is taken into account, so the sound
leaves every speaker at the same moment.

### Performance and memory

| | |
|---|---|
| Compressed stream buffer | 512 KiB in PSRAM (shared with the ALAC staging ring (64 slots) and packet pools; 6 MB on the N16R8 branch) |
| PCM FIFO | 512 KiB in PSRAM (1.5 s; 1 MiB on the N16R8 branch) |
| Realtime ALAC packet pools | 16 + 8 slots (64 + 32 on the N16R8 branch): fewer packets can be buffered or re-requested on a lossy Wi-Fi |
| Decoded audio ahead of the output | ~850 ms |
| Decode task stack | 20 KiB in PSRAM |
| Firmware size | ~2.0 MB of a 3 MiB app partition; the partition table fits the 8 MB flash (two partitions for OTA) |

| Core 0 | Core 1 |
|---|---|
| Wi-Fi, RTSP, PTP, AAC decode / EQ, realtime ALAC receive and decode | USB playout (host + transfers), ordered ALAC staging / EQ, buffered stream reader |

The FDK changes (32-bit output, hardware bit counting on the ESP32-S3,
smaller buffers and the optional S32 limiter) are listed in
[`components/fdk_aac/MODIFICATIONS.md`](components/fdk_aac/MODIFICATIONS.md).

## Changing the default AirPlay name

The name the speaker shows in the AirPlay menu is, in order of priority:

1. the name saved in the board's NVS storage, set on the web page
   (`http://<board-ip>/` → **AirPlay Device Name** → **Save Name**). This is the
   normal way and needs no rebuild;
2. otherwise the **built-in default** `ESP32 AirPlay` plus the last three hex
   digits of the Wi-Fi MAC (for example `ESP32 AirPlay EC8`).

To change the built-in default in the source, edit these two places and
rebuild:

| File | Define |
|---|---|
| [`components/settings/include/settings.h`](components/settings/include/settings.h) | `SETTINGS_DEFAULT_DEVICE_NAME` (the suffix is added by `settings_default_device_name()` in `components/settings/src/settings_core.c`) |
| [`components/ap2_core/src/mdns/mdns_airplay_txt.h`](components/ap2_core/src/mdns/mdns_airplay_txt.h) | `MDNS_AIRPLAY_FALLBACK_NAME` (mDNS fallback) |

Keep the new name short: `SETTINGS_DEFAULT_NAME_SIZE` in
`components/settings/src/settings_core.h` sizes the buffer (`"ESP32 AirPlay "`
plus three hex digits plus the NUL = 18) and must grow with a longer name. The
placeholder text in `data/www/index.html` is only a hint. A board that already
has a saved name keeps it; erase the NVS (`idf.py erase-flash` also wipes the
saved Wi-Fi and EQ) to see the new default.

## Limitations

- **Stereo only**; surround is a separate project (see
  [Audio formats](#audio-formats)).
- **2.4 GHz Wi-Fi only** (ESP32-S3).
- **The sender chooses the format.** Advertising ALAC 48 kHz / 24-bit does not
  mean every sender uses it; most Apple Music playback arrives as AAC.
- A switch between 44.1 and 48 kHz has a short silence while the DAC is
  reconfigured.
- At the start of a session, or when the group's clock master changes (for
  example when a HomePod joins), synchronisation takes a few seconds up to
  about a minute to settle within a millisecond.
- AirPlay video (screen mirroring picture) is not supported; audio only.

## Troubleshooting and logs

| Problem | Check |
|---|---|
| The speaker does not appear in the AirPlay menu | Same Wi-Fi network as the sender; the board's IP in your router; guest networks often block AirPlay. |
| AirPlay works but the speaker cannot be added to Apple Home | Enable HomeKit and use model `AirPlaySpeaker1,1` in **AirPlay Receiver**; see [Apple Home / HomeKit](#apple-home--homekit). |
| No sound | **Mute** buttons and **Source mode** on `/eq`; PCM5102A **XSMT** jumper; wiring of BCLK / LRCK / DATA; amplifier enable GPIO. |
| Dropouts | Wi-Fi signal at the speaker (`/speedtest`, RSSI on the main page). |
| USB DAC sounds distorted or too fast | The log line `rates: …` and `DAC does not list 44100 Hz …`; see [USB DAC compatibility](#usb-dac-compatibility-and-sound-quality). |
| USB DAC not found | `USB device attached` in the log, then the `AS iface=…` / `iface=… class=…` lines: a device with no audio-streaming interface, or `EP MPS … exceeds supported limit`, is not usable. |
| Speaker early or late in a group | **Output Latency** of that board (DSP, external processors). |
| Only one channel plays | **Source mode** on `/eq`: *Left input* / *Right input* play one channel on purpose. |

Useful lines in the serial log or at `http://<board-ip>/logs`:

| Line | Meaning |
|---|---|
| `NOW PLAYING \| AAC-LC \| 48000 Hz \| 24-bit (F24) \| stereo L/R` | AAC from the sender, decoded at 32-bit |
| `NOW PLAYING \| ALAC \| 48000 Hz \| 24-bit \| stereo L/R` | a lossless 24-bit stream |
| `NOW PLAYING \| ALAC \| 44100 Hz \| 16-bit \| stereo L/R` | realtime ALAC (system audio, mirroring, many apps) |
| `SETUP audioFormat=… -> …` | the format the sender chose for this stream |
| `AUDIO FORMAT … -> …; SSRC …` | the sender changed the format mid-stream |
| `USB RATE 44100 -> 48000 Hz` | the DAC's sample rate was changed |
| `audio_status: … sync=…ms … pcm=…ms` | every 2 s: offset from the sender's clock (should stay well under ±1 ms) and decoded audio waiting for the output |

For deeper debugging enable **AirPlay Logs and Diagnostics → Log every RTSP
request and response** in `menuconfig` (verbose; turn it off afterwards).

## Licenses and credits

- **This repository** is under the **Apache License 2.0**, Copyright 2026
  Kristian Dimitrov: [`LICENSE`](LICENSE), [`NOTICE`](NOTICE). The
  components in `components/` carry their own copy of the license and a
  `NOTICE`. The exceptions are below.
- **AirPlay 2 protocol core** (`components/ap2_core`,
  `components/apple_clock`, Apache License 2.0) is part of this repository.
  Its **FairPlay setup replies**
  (`components/ap2_core/src/fairplay/fairplay_tables.c`) are fixed interop
  data from reverse engineering, not under the Apache License; see
  [`components/ap2_core/NOTICE`](components/ap2_core/NOTICE).
- **Fraunhofer FDK AAC** (`components/fdk_aac/fdk-aac`) is under the
  Fraunhofer FDK license, [`NOTICE`](components/fdk_aac/fdk-aac/NOTICE). The
  copy here is a **Third-Party Modified Version of the Fraunhofer FDK AAC
  Codec Library for Android**; the changes and their dates are listed in
  [`MODIFICATIONS.md`](components/fdk_aac/MODIFICATIONS.md). The license
  allows redistribution in source and binary form without copyright fees but
  **grants no patent rights**: AAC patent licenses are available through Via
  Licensing or the patent owners.
- Other components (ESP-IDF, `esp_audio_codec`, libsodium, mDNS, cJSON,
  led_strip) come through the ESP-IDF component manager under their own
  licenses.

Sister project by the same author, for 5.1 / 7.1:
[esp32-airplay2-surround](https://github.com/Kristian8606/esp32-airplay2-surround),
a Gateway and one speaker per channel. The AirPlay 2 protocol, clock, Wi-Fi,
web server and other components have the same origin; each project carries
its own copy ([`docs/PORTING.md`](docs/PORTING.md)).
AAC decoding through [fdk-aac](https://github.com/mstorsjo/fdk-aac).

AirPlay, Apple TV, HomePod and HomeKit are trademarks of Apple Inc. This project is not
affiliated with or endorsed by Apple.

<p align="center">
  <br>
  If this project helped you build your AirPlay speaker, please consider
  supporting it. 🙏
  <br><br>
  <a href="https://www.paypal.com/donate/?business=VGY3ZM78NAL78&no_recurring=0&currency_code=EUR"><img src="https://img.shields.io/badge/Donate-PayPal-ff5e5b?style=for-the-badge&logo=paypal&logoColor=white" alt="Donate with PayPal"></a>
</p>
