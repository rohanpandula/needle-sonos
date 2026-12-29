# /// script
# requires-python = ">=3.13,<3.14"
# dependencies = ["pyserial==3.5"]
# ///
"""List hardware or manage the current user's Needle bridge. No sudo required."""

import argparse
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

import bridge

LABEL = "local.needle.sonos"
SOURCE = Path(__file__).resolve().parent
HOME = Path.home() / "Library"
TARGET = HOME / "Application Support" / "Needle Sonos"
PLIST = HOME / "LaunchAgents" / f"{LABEL}.plist"
PYTHON = TARGET / "runtime" / "bin" / "python"
ARGS = [str(PYTHON), "-u", str(TARGET / "bridge.py")]
DOMAIN = f"gui/{os.getuid()}"


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def settings(args):
    return {
        "NEEDLE_USB_SERIAL": args.serial,
        "NEEDLE_DAC_UID": args.dac,
        "NEEDLE_INTERNAL_UID": args.internal,
    }


def agent(config):
    return {
        "Label": LABEL,
        "ProgramArguments": ARGS,
        "EnvironmentVariables": config,
        "KeepAlive": True,
        "ThrottleInterval": 10,
        "StandardErrorPath": str(TARGET / "bridge.log"),
    }


def managed_install():
    if not PLIST.exists():
        return False
    previous = plistlib.loads(PLIST.read_bytes())
    if previous.get("Label") != LABEL or previous.get("ProgramArguments") != ARGS:
        raise SystemExit(f"Unrelated LaunchAgent at {PLIST}. Leaving it untouched.")
    return True


def stop_agent():
    service = f"{DOMAIN}/{LABEL}"
    if (
        subprocess.run(["launchctl", "print", service], capture_output=True).returncode
        == 0
    ):
        run("launchctl", "bootout", service)


def uninstall():
    if not managed_install():
        print("No Needle LaunchAgent installed.")
        return
    stop_agent()
    for name in ("bridge.py", "speaker", "bridge.log"):
        (TARGET / name).unlink(missing_ok=True)
    if (TARGET / "runtime").is_dir():
        shutil.rmtree(TARGET / "runtime")
    if TARGET.exists() and not any(TARGET.iterdir()):
        TARGET.rmdir()
    PLIST.unlink()
    print("Removed the Needle bridge. Audio routing was left in place.")


def install(args, helper):
    config = settings(args)
    if not bridge.find_knob(args.serial):
        raise SystemExit("No matching USB knob. Connect it and rerun list.")
    run(helper, "check", env={**os.environ, **config})
    existing = managed_install()
    if not existing and TARGET.exists() and any(TARGET.iterdir()):
        raise SystemExit(f"Unmanaged files at {TARGET}. Leaving them untouched.")

    # Finish hardware checks and compilation before replacing a running version.
    TARGET.mkdir(mode=0o700, parents=True, exist_ok=True)
    PLIST.parent.mkdir(parents=True, exist_ok=True)
    try:
        if not PYTHON.is_file():
            run("uv", "venv", "--python", "3.13", TARGET / "runtime")
        run("uv", "pip", "install", "--python", PYTHON, "pyserial==3.5")
    except (OSError, subprocess.CalledProcessError):
        if not existing:
            shutil.rmtree(TARGET / "runtime", ignore_errors=True)
        raise
    # Replace the signed executable atomically on updates.
    with TemporaryDirectory(dir=TARGET) as staging:
        stage = Path(staging)
        shutil.copy2(helper, stage / "speaker")
        shutil.copy2(SOURCE / "bridge.py", stage / "bridge.py")
        if existing:
            stop_agent()
        for name in ("speaker", "bridge.py"):
            (stage / name).replace(TARGET / name)
    PLIST.touch(mode=0o600, exist_ok=True)
    PLIST.write_bytes(plistlib.dumps(agent(config)))
    run("launchctl", "bootstrap", DOMAIN, PLIST)
    print(
        f"Needle LaunchAgent loaded. Check the connection in {TARGET / 'bridge.log'}."
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("list", help="Show USB serials and output UIDs without changes")
    setup = commands.add_parser("install", help="Install or update the login agent")
    setup.add_argument("--serial", required=True, help="Exact ESP32-S3 USB serial")
    setup.add_argument("--dac", required=True, help="Exact USB DAC output UID")
    setup.add_argument("--internal", required=True, help="Exact built-in output UID")
    commands.add_parser("uninstall", help="Stop and remove the login agent")
    args = parser.parse_args()
    if sys.platform != "darwin" or os.getuid() == 0:
        parser.error("Run as the signed-in macOS user without sudo.")
    if args.command == "uninstall":
        uninstall()
        return

    with TemporaryDirectory(prefix="needle-") as build:
        helper = Path(build) / "speaker"
        run("xcrun", "swiftc", "-O", SOURCE / "Speaker.swift", "-o", helper)
        if args.command == "list":
            print("ESP32-S3 port\tUSB serial")
            for port in bridge.knobs():
                print(f"{port.device}\t{port.serial_number}")
            print("Output type\tName\tUID", flush=True)
            run(helper, "list")
        else:
            install(args, helper)


if __name__ == "__main__":
    try:
        main()
    except (subprocess.CalledProcessError, OSError, RuntimeError) as error:
        raise SystemExit(str(error)) from None
