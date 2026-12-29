[![Needle — One dial. Two outputs.](docs/needle.svg)](#build-from-source)

**Needle turns an ONX2424G013 into a volume knob for a Sonos Playbar.** A red pointer sweeps across a cream dial, with the exact volume always visible below the pivot. Turn slowly for one level at a time, spin for larger changes, or double-click to switch a Mac mini between the Playbar and its built-in speakers.

[Firmware setup](firmware/README.md) · [Mac bridge](mac/README.md) · [Home Assistant](firmware/README.md#home-assistant-readings) · [Build from source](#build-from-source)

ESP32-S3 · 240 × 240 round display · ESPHome · Local Wi-Fi · Optional USB bridge for macOS

<p align="center">
  <img src="docs/screens/playbar.png" width="30%" alt="Playbar selected at 34, with the exact volume below the needle">
  <img src="docs/screens/mac-mini.png" width="30%" alt="Mac mini speakers selected at 64, with the room readings following the rim">
  <img src="docs/screens/unlocked.png" width="30%" alt="Playbar at 26 with the optional Unlocked alert">
</p>

<p align="center"><sub>Rendered firmware previews with sample readings · <a href="docs/screens/">Screen gallery</a> · <a href="firmware/needle.h">Dial drawing code</a></sub></p>

## What it does

- **Talks directly to the Playbar.** The dial reads and sets the speaker’s own volume over the local network. A USB charger is enough to power the standalone build.
- **Keeps the needle clear.** The level stays below the pointer, even after you stop turning. The active output follows the lower curve of the screen.
- **Follows the Mac’s selected output.** With the optional [USB bridge](mac/README.md), a double-click switches the default output between a USB DAC connected to the Playbar and the Mac mini’s internal speakers. The dial leaves other outputs alone.
- **Shows the room at a glance.** The optional [Home Assistant package](firmware/home-assistant.yaml) adds temperature and humidity around the rim. A red **Unlocked** label appears when the selected lock reports that state. The dial never operates the lock.

## How the dial responds

The first two steps in either direction move one level each. [Acceleration](firmware/acceleration.h) then ramps up by at most one tier per step. These are the results for ten evenly spaced steps, away from either end of the volume range.

| Turn speed | Time between steps | Levels moved |
| --- | ---: | ---: |
| Fine adjustment | 200 ms | 10 |
| Steady turn | 110 ms | 18 |
| Brisk turn | 70 ms | 25 |
| Fast spin | 35 ms | 31 |

Reversing direction, pausing for 150 ms or switching outputs brings the next step back to one. There’s no momentum after you let go.

<details>
<summary>How Needle handles a slow speaker or a Wi-Fi dropout</summary>

The [Sonos client](firmware/sonos_http.h) uses RenderingControl on TCP port 1400. A separate connection handles background reads. While a write is in progress, the dial keeps the latest destination. An older reply can’t pull the pointer back, and retrying an absolute level can’t double a step.

On a Wi-Fi disconnect the dial discards the old target. Recent turns count one level at a time against the next confirmed reading. Unsent movement expires after 2.5 seconds without a turn. The screen shows **Loading** while the current level is unknown.

</details>

## Choose a setup

| Setup | What you need |
| --- | --- |
| Playbar only | ONX2424G013, USB power, 2.4 GHz Wi-Fi and a Playbar with a stable IPv4 address. |
| Playbar and Mac mini | The same hardware, a USB data cable to the Mac, a USB DAC feeding the Playbar’s optical input and the [Mac bridge](mac/README.md). |
| Room readings and door alert | Either setup plus [Home Assistant](firmware/README.md#home-assistant-readings) with temperature, humidity and lock entities. |

## Troubleshooting

| Issue | What to check |
| --- | --- |
| The display stays on Loading | Check the Playbar address and whether the dial can reach port 1400. If Mac mode is enabled, check the USB bridge too. |
| The pointer moves before the sound changes | Check the speaker’s network connection. A wired connection to the Playbar can help on a congested Wi-Fi network. |
| Double-click does nothing | Enable the bridge in the firmware. Check the data cable, close serial monitors and verify both audio device IDs with the [Mac setup tool](mac/README.md#verify-and-recover). |
| The display says Other | A different output is selected. Choose the configured DAC or internal speakers in macOS Sound settings. |
| There is no door alert | Check the lock entity in Home Assistant. The alert also disappears if the reading is unavailable, so its absence cannot confirm a locked door. |

## Build from source

The example uses **Python 3.13** and **ESPHome 2026.12.3**. The font path defaults to Arial Bold on macOS. On another system, set `font_file` to a local bold TrueType font with a degree glyph.

```sh
git clone https://github.com/rohanpandula/needle-sonos.git
cd needle-sonos/firmware
python3.13 -m venv .venv
source .venv/bin/activate
python -m pip install 'esphome==2026.12.3'
cp -n secrets.example.yaml secrets.yaml
```

Fill in the Wi-Fi details and Playbar IP in `secrets.yaml`. For Mac switching, set `mac_bridge: "true"` in [needle.yaml](firmware/needle.yaml). Validate and compile locally.

```sh
esphome config needle.yaml
esphome compile needle.yaml
```

**Uploading replaces the firmware on the dial.** Confirm the board model and save a recovery copy first. Follow the [USB installation guide](firmware/README.md#build-and-install) when you’re ready. Keep local configuration, compiled binaries and device identifiers private.

The [firmware tests](firmware/README.md#offline-tests) exercise click timing, acceleration and delayed replies. The [Mac tests](mac/README.md#pb1-protocol-and-offline-tests) use simulated USB and audio devices.
