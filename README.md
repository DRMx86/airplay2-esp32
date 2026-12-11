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
> set up for the **ESP32-S3 N8R2** (8 MB flash, **2 MB quad PSRAM**, with reduced
> PSRAM buffers, see [N8R2 memory budget](#n8r2-memory-budget)) with the I2S
> pinout **BCK = GPIO 9, DIN = GPIO 10, LRCK = GPIO 11**, and with a GitHub
> Actions workflow that builds the firmware (see
> [Prebuilt firmware (GitHub Actions)](#prebuilt-firmware-github-actions)).

**A wireless AirPlay 2 speaker built from a low-cost ESP32-S3 board, an I2S
DAC or amplifier and the speaker of your choice.**

The board shows up next to your HomePods in the AirPlay menu of an iPhone,
iPad, Mac or Apple TV. Play to it on its own or **group it with other
AirPlay 2 speakers**: every speaker in the group plays each sample at the same
moment, kept together by AirPlay 2's **PTP clock**. Build one for the kitchen,
one for the office and a stereo pair for the living room.

- 🏠 **Multiroom**: a real AirPlay 2 receiver, in sync with HomePods, Apple TV
  and other AirPlay 2 speakers.
- 🎵 **High-quality stereo**: lossless **ALAC 48 kHz / 24-bit** and
  44.1 kHz / 16-bit, **AAC 44.1 / 48 kHz** decoded with Fraunhofer FDK at
  32-bit output precision, followed by float DSP and 32-bit I2S output.
- 🏡 **Apple Home / HomeKit**: add the speaker to a room, see album artwork
  and track information, and control playback and volume from the Home app.
- 🔀 **Follows the source**: the I2S output switches between 44.1 and 48 kHz
  with the stream, so nothing is resampled.
- 🎛️ **Web interface**: 2 × 24-band parametric EQ / active crossover,
  loudness, stereo / mono / left / right routing, output latency with a wired
  measurement, Wi-Fi, firmware updates over Wi-Fi, live logs.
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
      <br><sub><b>Simplest build:</b> ESP32-S3 + MAX98357A I2S amplifier + one speaker</sub>
    </td>
    <td align="center" width="50%">
      <a href="images/wiring-pcm5102a-2way.jpg"><img src="images/wiring-pcm5102a-2way.jpg" alt="ESP32-S3 + PCM5102A DAC + 2-channel amplifier, woofer and tweeter" width="100%"></a>
      <br><sub><b>Active 2-way build:</b> ESP32-S3 + PCM5102A DAC + 2-channel amplifier, woofer + tweeter</sub>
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
  I2S amplifier   DAC + amp      (two boards)    speaker)
       │              │              │
    speaker      woofer +        speakers
                  tweeter
```

## What you need

| Part | Notes |
|---|---|
| **ESP32-S3 board with 8 MB flash and 2 MB PSRAM** (**N8R2**), e.g. an ESP32-S3-WROOM-1-N8R2 devkit | PSRAM is required. This branch shrinks the PSRAM buffers to fit 2 MB (see [N8R2 memory budget](#n8r2-memory-budget)); the stock firmware needs about 7 MB. The N8R2 uses **quad** PSRAM, so GPIO 35, 36 and 37 are free for other uses. **Do not flash this build on an N8R8 / N16R8 board** (octal PSRAM) or the N16R8 / N8R8 builds on this board: the PSRAM mode must match the module or PSRAM init fails at boot. |
| **Audio output**, one of: | |
| &nbsp;&nbsp;• an **I2S amplifier** such as **MAX98357A** | Simplest: digital in, speaker out, about 3 W. Good for a small kitchen or desk speaker. |
| &nbsp;&nbsp;• an **I2S DAC** such as **PCM5102A** + **any analogue amplifier** | Any size: mini (PAM8403, 2 × 3 W), medium or powerful (TPA3110 / TPA3116, TDA7498…), one- or two-channel. |
| **Speaker(s)**, 4–8 Ω | One full-range driver, a stereo pair, or a woofer + tweeter pair (see [Option B](#option-b--dac--any-amplifier)). |
| **Power supply** | 5 V USB (≥ 1 A) for the ESP32-S3; a separate supply for a larger amplifier (e.g. 12 V ≥ 2 A, as your amplifier requires). |
| **Enclosure** | 3D-printed, wooden or an existing speaker box. |
| Jumper wires or a small PCB | 5 wires for the I2S connection. |

**Sender and network**

- Any Apple device with AirPlay 2: **iPhone, iPad, Mac or Apple TV**.
- A **2.4 GHz Wi-Fi** network with a good signal where the speaker stands (the
  ESP32-S3 has no 5 GHz radio).

## Assembly and wiring

> [!NOTE]
> The GPIOs below are the defaults of this fork and can be changed in
> `menuconfig` (see [Installation](#installation)). The wiring pictures
> `images/wiring-*.png|jpg` still show the original pins (BCK 5, LRCK 6,
> DIN 4); **follow the tables**, not the pictures.

### Option A — I2S amplifier (MAX98357A)

<a href="images/wiring-max98357a.png"><img src="images/wiring-max98357a.png" alt="MAX98357A wiring" width="420" align="right"></a>

| ESP32-S3 | MAX98357A |
|---|---|
| GPIO 9 | BCLK |
| GPIO 11 | LRC (WS) |
| GPIO 10 | DIN |
| 5V | VIN |
| GND | GND |

- Speaker to **SPK+ / SPK−** (4–8 Ω).
- Leave **SD** and **GAIN** unconnected (default: **(L+R)/2** mono output,
  9 dB gain). One speaker then plays both channels of the music.
- At full volume the amplifier draws up to ~1 A from 5 V: use a good USB
  supply and short power wires.

<br clear="right">

### Option B — DAC + any amplifier

<a href="images/wiring-pcm5102a-2way.jpg"><img src="images/wiring-pcm5102a-2way.jpg" alt="PCM5102A wiring with a 2-channel amplifier" width="420" align="right"></a>

| ESP32-S3 | PCM5102A |
|---|---|
| GPIO 9 | BCK |
| GPIO 11 | LCK (LRCK / WS) |
| GPIO 10 | DIN |
| 5V | VIN |
| GND | GND |
| — | SCK: not used (connect to GND, or close the module's SCK bridge) |

On the common purple PCM5102A module check the solder jumpers on the back:
**FLT = L, DEMP = L, XSMT = H** (otherwise the DAC stays muted), **FMT = L**
(I2S).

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

**Power:** the ESP32-S3 and the DAC run from USB 5 V; a larger amplifier gets
its own supply (e.g. 12 V ≥ 2 A). Connect the grounds of the DAC and the
amplifier (the signal ground), and keep the amplifier's power wires away
from the I2S wires.

<br clear="right">

### Optional extras

| Function | Default GPIO | Notes |
|---|---|---|
| Amplifier enable / standby | 21 | switches the amplifier on while AirPlay is connected and off 5 minutes after it disconnects; active high or low |
| WS2812 RGB VU LED | 38 | the on-board LED of many DevKitC boards; VU / colour music while playing |
| Buttons: play/pause, next, previous, volume − / + | disabled | any free GPIO, to GND |
| Wired latency measurement (ADC loopback) | 7 | DAC output → coupling capacitor + bias divider → ADC pin |

## Prebuilt firmware (GitHub Actions)

The workflow [`.github/workflows/drmx86-esp32s3-n8r2-build.yml`](.github/workflows/drmx86-esp32s3-n8r2-build.yml)
builds the firmware with ESP-IDF v6.1 for `esp32s3` (N8R2 settings) on every
push, pull request and tag `v*`, and can be started by hand from the
**Actions** tab (**Run workflow**).

Each run uploads an artifact `airplay2-esp32-<version>-esp32s3-n8r2`:

| File | Use |
|---|---|
| `airplay2-esp32_<version>_esp32s3_n8r2_merged.bin` | complete image for a first flash at offset `0x0` (bootloader, partition table and app) |
| `airplay2-esp32_<version>_esp32s3_n8r2_app-ota.bin` | app only, for **Firmware Update** in the web interface; keeps the saved Wi-Fi, name and EQ |
| `bootloader.bin`, `partition-table.bin`, `ota_data_initial.bin`, `flasher_args.json` | separate parts, if you flash them yourself |
| `SHA256SUMS.txt` | checksums |

For a tag such as `v4.5.13` the files are also attached to the GitHub Release.

First flash of the merged image (use `esptool` v4 or later):

```bash
esptool.py --chip esp32s3 -p PORT write_flash 0x0 airplay2-esp32_<version>_esp32s3_n8r2_merged.bin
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
| **I2S Playout** | BCLK / LRCK / DATA / MCLK GPIOs, default output latency of your DAC, wired latency measurement, web admin password |
| **AirPlay Receiver** | setup Wi-Fi name and password, HomeKit pairing, artwork, speaker model, optional AAC limiter, hardware buttons |
| **Amplifier Power Control** | amplifier enable GPIO, active level, power-off delay |
| **RGB Audio/VU LED** | LED on/off, GPIO, brightness, modes |
| **AirPlay Logs and Diagnostics** | log detail |

The defaults work for the wiring above, so this step can be skipped.

### 4. Build and flash

Connect the board over USB and run:

```bash
idf.py build
idf.py -p /dev/cu.usbmodem* flash monitor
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
  (44.1 ↔ 48 kHz) restarts I2S at the right moment with a short gap, and the
  timeline stays continuous.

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
4. **I2S** with 32-bit samples in 32-bit slots at the stream's rate (44.1 or
   48 kHz). Float PCM is converted to signed 32-bit with saturation before DMA.

### Synchronisation

Playback is scheduled from the sender's **PTP clock**: each packet carries
an RTP timestamp, and the board plays every sample at the time the sender
asked for. The I2S clock is fine-tuned live (fractional MCLK divider, no
stops) to follow the sender, so grouped speakers stay together over hours.
The **output latency** of your DAC or DSP is taken into account, so the sound
leaves every speaker at the same moment.

### Performance and memory

| | |
|---|---|
| Compressed stream buffer | 768 KiB in PSRAM on this N8R2 build (6 MB on the 8 MB PSRAM builds) |
| Decoded audio ahead of the output | ~850 ms |
| Decode task stack | 20 KiB in PSRAM |
| Firmware size | ~2.0 MB of a 3 MiB app partition (two partitions for OTA) |

#### N8R2 memory budget

The stock firmware allocates over 7 MB of PSRAM at start-up (6 MB shared stream
store, 1 MiB decoded-PCM FIFO, 128 KiB web-log history), plus stacks, Wi-Fi /
lwIP spill-over and the AAC decoder. A 2 MB PSRAM board cannot hold that, so this
branch turns those sizes into options (`menuconfig` → **PSRAM Memory Budget**;
the defaults are still the 8 MB profile) and sets smaller values in
`sdkconfig.defaults.esp32s3`:

| Option | 8 MB PSRAM default | This N8R2 build | What it costs |
|---|---|---|---|
| Compressed stream store (also the shared ALAC workspace) | 6144 KiB | **768 KiB** | The sender preloads less audio: roughly 30 s of AAC per MiB, only 5-10 s of lossless. The size is advertised to the sender, so TCP back-pressure keeps it consistent. Long AutoMix parking of compressed audio is reduced. |
| Decoded PCM FIFO | 2^17 frames (1 MiB) | **2^16 frames (512 KiB)** | Nothing for normal playback: buffered streams decode ~0.85 s ahead and realtime ALAC publishes just before each deadline. |
| Realtime ALAC staging ring | 128 slots (2.97 s) | **64 slots (1.49 s)** | Realtime (type 96) streams whose latency is above ~1.4 s would drop audio. Buffered AAC / ALAC (type 103, e.g. the Music app) is not affected. |
| Realtime ALAC packet pools (data + retransmit) | 64 + 32 slots | **32 + 16 slots** | Less burst headroom for realtime packets. |
| Web log history | 2^17 B (128 KiB) | **2^15 B (32 KiB)** | A shorter log history in the web interface. |

The five large blocks add up to about 1.28 MiB, which leaves roughly 0.7 MiB for
everything else. That split is an estimate from the source; **check it on the
board**: the firmware logs `MEM ... psramFree=… psramLargest=… psramMin=…` lines
(serial console or the web log). If `psramMin` gets close to zero, lower the stream store first (it
must stay above about 640 KiB for realtime ALAC, otherwise start-up logs
`shared codec workspace too small`); if you have headroom, raise it.

| Core 0 | Core 1 |
|---|---|
| Wi-Fi, RTSP, PTP, AAC decode / EQ, realtime ALAC receive and decode | I2S playout, ordered ALAC staging / EQ, buffered stream reader |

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
- A switch between 44.1 and 48 kHz has a short silence while I2S is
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
| `I2S RATE 44100 -> 48000 Hz` | the output clock changed |
| `audio_status: … sync=…ms … pcm=…ms` | every 2 s: offset from the sender's clock (should stay well under ±1 ms) and decoded audio waiting for I2S |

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
