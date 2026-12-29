# /// script
# requires-python = ">=3.13,<3.14"
# dependencies = ["pyserial==3.5"]
# ///
"""Relay PB1 commands from one configured Needle dial to CoreAudio."""

import asyncio
import logging
import os
import re
import signal
from collections import deque
from contextlib import asynccontextmanager, suppress
from pathlib import Path

import serial
from serial.tools import list_ports

SPEAKER = Path(__file__).resolve().with_name("speaker")
LABELS = {"Playbar": "P", "Mac mini": "M", "Other": "O", "Unknown": "U"}
COMMAND = re.compile(
    rb"\[audio_usb:\d+\]: PB1 (toggle|level (?:100|[0-9]{1,2}))\b(?:\x1b\[[0-9;]*m)*\s*$"
)


def knobs():
    """Only the ESP32-S3 USB Serial/JTAG callout port carries PB1."""
    return [
        port
        for port in list_ports.comports()
        if port.device.startswith("/dev/cu.usbmodem")
        and (port.vid, port.pid) == (0x303A, 0x1001)
        and port.serial_number
    ]


def find_knob(serial_number):
    matches = [port.device for port in knobs() if port.serial_number == serial_number]
    if len(matches) > 1:
        raise RuntimeError("More than one USB device has the configured serial number")
    return matches[0] if matches else None


@asynccontextmanager
async def speaker(*args):
    output = (
        asyncio.subprocess.PIPE if args == ("watch",) else asyncio.subprocess.DEVNULL
    )
    proc = await asyncio.create_subprocess_exec(
        SPEAKER, *args, stdout=output, stderr=asyncio.subprocess.DEVNULL
    )
    try:
        yield proc
    finally:
        if proc.returncode is None:
            with suppress(ProcessLookupError):
                proc.terminate()
            try:
                await asyncio.wait_for(proc.wait(), 2)
            except TimeoutError:
                with suppress(ProcessLookupError):
                    proc.kill()
                await proc.wait()


async def publish(port):
    # A fresh watcher reports immediately after every USB connection.
    async with speaker("watch") as proc:
        while True:
            line = await asyncio.wait_for(proc.stdout.readline(), 30)
            label, _, raw = line.decode(errors="replace").rstrip().partition("\t")
            if label not in LABELS or not re.fullmatch(r"-1|[0-9]{1,2}|100", raw):
                raise RuntimeError(
                    "speaker watch stopped or returned an invalid status"
                )
            level = int(raw) if label == "Mac mini" else -1
            packet = f"PB1 {LABELS[label]} {level}\n".encode("ascii")
            if port.write(packet) != len(packet):
                raise OSError("Incomplete USB write")


class Controls:
    """Run one helper at a time. Coalesce only adjacent volume targets."""

    def __init__(self):
        self.pending = deque()
        self.ready = asyncio.Event()

    def on_line(self, line):
        match = COMMAND.search(line)
        if not match:
            return
        args = tuple(match[1].decode("ascii").split())
        if args[0] == "level" and self.pending and self.pending[-1][0] == "level":
            self.pending.pop()
        self.pending.append(args)
        self.ready.set()

    async def run(self):
        while True:
            await self.ready.wait()
            while self.pending:
                args = self.pending.popleft()
                async with speaker(*args) as proc:
                    if await asyncio.wait_for(proc.wait(), 5):
                        logging.warning("speaker %s failed", args[0])
            self.ready.clear()


async def receive(port, controls):
    loop = asyncio.get_running_loop()
    ready = asyncio.Event()
    fragment = b""
    loop.add_reader(port.fileno(), ready.set)
    try:
        while True:
            await ready.wait()
            ready.clear()
            # pyserial raises SerialException on detach. Retain split log lines.
            lines = (fragment + port.read(4096)).split(b"\n")
            fragment = lines.pop()[-512:]
            for line in lines:
                controls.on_line(line)
    finally:
        loop.remove_reader(port.fileno())


async def session(device):
    port = serial.Serial(baudrate=115200, timeout=0, write_timeout=0.5, exclusive=True)
    port.dtr = port.rts = False
    port.port = device
    port.open()
    with port:
        logging.info("Needle connected over USB")
        controls = Controls()
        async with asyncio.TaskGroup() as group:
            group.create_task(receive(port, controls))
            group.create_task(controls.run())
            group.create_task(publish(port))


async def main():
    asyncio.get_running_loop().add_signal_handler(
        signal.SIGTERM, asyncio.current_task().cancel
    )
    serial_number = os.environ.get("NEEDLE_USB_SERIAL")
    if not serial_number:
        raise SystemExit("Configure the USB serial number with install_mac.py")
    waiting = False
    while True:
        try:
            if device := find_knob(serial_number):
                waiting = False
                await session(device)
            elif not waiting:
                logging.info("Waiting for Needle over USB")
                waiting = True
        except* (OSError, RuntimeError) as errors:
            logging.warning("USB bridge reconnecting. %s", errors.exceptions[0])
        await asyncio.sleep(2)


if __name__ == "__main__":
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    with suppress(asyncio.CancelledError, KeyboardInterrupt):
        asyncio.run(main())
