# Needle USB bridge for macOS

Use this bridge when your Mac sends audio to a Sonos Playbar through a USB DAC. Double-click the dial to switch between the DAC and the Mac’s built-in speakers. Turning the dial adjusts the selected output. The firmware talks directly to Sonos over Wi-Fi for Playbar volume. The Mac helper adjusts only the built-in speaker volume.

The bridge leaves headphones, other outputs, mute, the microphone and the system alert output setting alone. Apps pinned to a specific device may ignore changes to the macOS default output.

## Set up

**Enable the bridge on the dial first.** Set `mac_bridge: "true"` in [needle.yaml](../firmware/needle.yaml), then [build and upload](../firmware/README.md#build-and-install) that configuration. The default firmware controls Sonos only, even with a USB connection.

You need macOS 15 or later, Xcode Command Line Tools with the macOS 15 SDK or newer, and [uv](https://docs.astral.sh/uv/). The setup script uses Python 3.13 and pyserial 3.5. Connect the flashed dial with a USB **data** cable. Connect the DAC and close any serial monitors.

Run from the repository root as the signed-in user. First, list the hardware. This reads identifiers without opening the serial port or changing audio settings.

```sh
uv run mac/install_mac.py list
```

Copy the serial number for your ESP32-S3 and the two output UIDs from the final column. If there are several ESP32-S3 devices, unplug only the dial and compare the list before reconnecting it. Keep these identifiers private.

Replace the three placeholders below. Preserve spaces inside each UID, including repeated spaces. This command installs or updates a per-user LaunchAgent and starts the bridge immediately.

```sh
uv run mac/install_mac.py install \
  --serial 'KNOB_SERIAL' \
  --dac 'PLAYBAR_DAC_UID' \
  --internal 'BUILT_IN_UID'
```

Setup requires the exact USB serial, a connected USB output and built-in speakers with an adjustable main volume. If you move the DAC to another port, its UID may change. Run `list` again and reinstall with the new UID.

## Verify and recover

1. Select the DAC in System Settings → Sound → Output. Check that the dial shows Playbar.
2. With audio at a comfortable level, double-click. Confirm that macOS selects the built-in speakers. Turn one step and check the volume in Sound settings.
3. Double-click to return to the Playbar. Verify a one-step change in the Sonos app. Unplug and reconnect the dial to check that the current output returns.

The firmware uses the label **Mac mini** for the built-in route. The bridge reconnects automatically. For connection diagnostics, run the following command.

```sh
tail -n 30 "$HOME/Library/Application Support/Needle Sonos/bridge.log"
```

The agent stores the three IDs in `~/Library/LaunchAgents/local.needle.sonos.plist`. Its executable, script, Python environment and log live under `~/Library/Application Support/Needle Sonos/`. The bridge does not record audio, open a network listener or need Home Assistant credentials.

To free the serial port for flashing, stop and remove the bridge. This leaves the current audio output selected. Reinstall after flashing.

```sh
uv run mac/install_mac.py uninstall
```

## PB1 protocol and offline tests

The bridge listens for ESPHome log lines tagged `audio_usb` at 115200 baud. It accepts only `PB1 toggle` and `PB1 level N` with an integer percentage from 0 to 100. It sends a newline-terminated status on connection, after changes and every ten seconds.

| Packet | Meaning |
| --- | --- |
| `PB1 P -1` | Playbar DAC selected. Sonos supplies its level. |
| `PB1 M 50` | Built-in speakers at 50%. A level of -1 means unavailable. |
| `PB1 O -1` | Another output is selected. |
| `PB1 U -1` | The output could not be determined. |

The tests use a simulated serial port and CoreAudio process.

```sh
cd mac
uv run --python 3.13 --with pyserial==3.5 python -m unittest -v test_bridge
```
