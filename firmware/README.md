# Needle firmware 1.4.1

This build turns an **OpenNextion ONX2424G013** into a dedicated volume dial for one Sonos Playbar. A USB charger or a computer can supply power. The default build talks directly to the speaker over Wi-Fi. Home Assistant and the Mac bridge are independent options.

## Prepare the build

Use a USB data cable, a 2.4 GHz Wi-Fi network and a reachable Playbar. Reserve the speaker's IPv4 address on your router. The dial sends local Sonos RenderingControl requests on TCP port 1400.

The examples use Python 3.13 and ESPHome 2026.12.3. Run these commands from the repository root.

```sh
cd firmware
python3.13 -m venv .venv
source .venv/bin/activate
python -m pip install 'esphome==2026.12.3'
cp -n secrets.example.yaml secrets.yaml
```

1. Set `wifi_ssid`, `wifi_password` and `sonos_ip` in `secrets.yaml`. Replace the example address with the speaker's IPv4 address alone, without a protocol or port.
2. Check `font_file` in [needle.yaml](needle.yaml). The default path points to Arial Bold on macOS. On another system, point it to an installed bold TrueType font with similar widths and a degree glyph. The layout is tuned for Arial Bold. Font files are supplied locally at build time.
3. Choose any [optional integrations](#optional-integrations) before building. Leave `mac_bridge` set to `"false"` for Sonos-only use, including when the dial is plugged into a computer.

Keep `secrets.yaml`, generated firmware and full configuration output private. The generated configuration can contain the speaker address, and the binary contains Wi-Fi credentials.

## Build and install

Validation and compilation leave the dial unchanged.

```sh
esphome config needle.yaml
esphome compile needle.yaml
python -m serial.tools.list_ports -v
```

ESPHome may flag GPIO3, the factory display data/command pin, and the pinned PlatformIO toolchain. The pin map below applies only to this board.

**Uploading replaces the existing firmware.** Save your previous configuration and a way to restore the previous firmware first. Stop any bridge or serial monitor using this port. Replace `PORT` with the exact USB serial device from the list.

```sh
esphome upload needle.yaml --device PORT
```

On startup the display shows **Loading** until the speaker replies. Check the displayed number against the Sonos app, then turn down slowly by one step and confirm the change. Turning faster increases the step size up to four levels. Changing direction starts again at one. On a Wi-Fi disconnect the dial drops the old target and briefly buffers unaccelerated motion until a fresh reading arrives.

If **Loading** persists, check the speaker address, Wi-Fi details and reachability between the devices. For USB diagnostics run `esphome logs needle.yaml --device PORT`. Quit the log viewer before starting the bridge. To recover a previous build, flash your saved firmware using its original installation method. Needle updates use USB.

## Optional integrations

### Mac mini audio switching

Set `mac_bridge: "true"` in `needle.yaml` and set up the [Mac bridge](../mac/). The PB1 serial messages require the USB Serial/JTAG port and the configured INFO log level. Double-click to switch between Playbar and Mac mini. The dial follows the selected output. In bridge mode a computer connection needs the bridge to report its current output. With a wall charger, the dial falls back to Playbar.

### Home Assistant readings

1. Generate a unique key with `openssl rand -base64 32` and save it as `api_encryption_key` in `secrets.yaml`.
2. Edit the three entity IDs in [home-assistant.yaml](home-assistant.yaml). The dial shows temperature and humidity together when both are available. Temperature uses the value reported by Home Assistant. The **Unlocked** label appears only for the `unlocked` lock state.
3. Uncomment the two package lines near the top of `needle.yaml`, then build and upload again.
4. Add Needle through the ESPHome integration in Home Assistant using the same key. The encrypted API supplies readings, display brightness, restart and Wi-Fi signal. Sonos volume works independently.

## Hardware reference

The target is an ESP32-S3 with 16 MB flash, 8 MB octal PSRAM and a 240 × 240 GC9A01A display.

| Function | GPIO |
| --- | --- |
| SPI clock, MOSI, chip select | 5, 1, 2 |
| Display data/command, reset, backlight | 3, 8, 6 |
| Encoder A, B | 48, 47 |
| Active-low button | 9 |

## Offline tests

From `firmware/`, use a C++17 compiler to check the volume state, turn acceleration and press timing.

```sh
(
  set -e
  build=$(mktemp -d)
  trap 'rm -f "$build/check" && rmdir "$build"' EXIT
  for test in test_*.cpp; do
    c++ -std=c++17 -Wall -Wextra -Werror "$test" -o "$build/check"
    "$build/check"
    printf 'Passed %s\n' "$test"
  done
)
```
