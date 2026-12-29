"""Offline PB1 tests with a fake serial port and CoreAudio process."""

import asyncio
import builtins
import os
import plistlib
from types import SimpleNamespace
from unittest import IsolatedAsyncioTestCase, TestCase
from unittest.mock import AsyncMock, MagicMock, Mock, patch

import bridge
import install_mac


DEVICE = "/dev/cu.usbmodemTest"
SERIAL = "example-knob"


class BridgeTests(IsolatedAsyncioTestCase):
    def setUp(self):
        self.status = asyncio.Queue()
        self.commands = asyncio.Queue()
        self.spawn = self.enterContext(patch.object(asyncio, "create_subprocess_exec"))
        self.serial = self.enterContext(patch.object(bridge.serial, "Serial"))
        self.ports = self.enterContext(patch.object(bridge.list_ports, "comports"))
        self.watch = Mock(
            stdout=asyncio.StreamReader(), returncode=None, wait=AsyncMock()
        )

        async def spawn(path, mode, *args, **kwargs):
            self.assertEqual(path, bridge.SPEAKER)
            if mode == "watch":
                self.watch.stdout.feed_data(b"Playbar\t-1\n")
                return self.watch
            self.commands.put_nowait((mode, *args))
            return Mock(returncode=0, wait=AsyncMock(return_value=0))

        self.spawn.side_effect = spawn

    def test_identity_required(self):
        good = dict(device=DEVICE, vid=0x303A, pid=0x1001, serial_number=SERIAL)
        self.ports.return_value = [
            SimpleNamespace(**(good | {key: bad}))
            for key, bad in (
                ("device", "/dev/tty.usbmodemTest"),
                ("vid", 1),
                ("pid", 2),
                ("serial_number", None),
                ("serial_number", "different-knob"),
            )
        ]
        self.assertIsNone(bridge.find_knob(SERIAL))
        self.ports.return_value.append(SimpleNamespace(**good))
        self.assertEqual(bridge.find_knob(SERIAL), DEVICE)
        self.ports.return_value.append(SimpleNamespace(**good))
        with self.assertRaisesRegex(RuntimeError, "More than one"):
            bridge.find_knob(SERIAL)

    async def start(self):
        read, write = os.pipe()
        os.set_blocking(read, False)
        self.addCleanup(os.close, read)
        self.input = os.fdopen(write, "wb", buffering=0)
        self.addCleanup(self.input.close)
        port = self.serial.return_value = MagicMock()
        port.fileno.return_value = read

        def open_port():
            self.assertIs(port.dtr, False)
            self.assertIs(port.rts, False)
            self.assertEqual(port.port, DEVICE)

        def read_data(count):
            try:
                data = os.read(read, count)
            except BlockingIOError:
                return b""
            if not data:
                raise bridge.serial.SerialException("detached")
            return data

        def send(packet):
            self.status.put_nowait(packet)
            return len(packet)

        port.open.side_effect = open_port
        port.read.side_effect = read_data
        port.write.side_effect = send
        task = asyncio.create_task(bridge.session(DEVICE))
        self.addCleanup(task.cancel)
        self.assertEqual(await asyncio.wait_for(self.status.get(), 1), b"PB1 P -1\n")
        self.assertEqual(self.serial.call_args.kwargs["baudrate"], 115200)
        port.open.assert_called_once()
        return task

    async def test_changes_heartbeat_detach_and_reconnect(self):
        for _ in range(2):
            task = await self.start()
            self.watch.stdout.feed_data(
                b"Mac mini\t50\nMac mini\t49\nMac mini\t49\nOther\t72\nUnknown\t-1\n"
            )
            for line in ("M 50", "M 49", "M 49", "O -1", "U -1"):
                self.assertEqual(
                    await asyncio.wait_for(self.status.get(), 1),
                    f"PB1 {line}\n".encode(),
                )
            self.input.close()
            with self.assertRaises(builtins.ExceptionGroup) as error:
                await asyncio.wait_for(task, 1)
            self.assertIsInstance(
                error.exception.exceptions[0], bridge.serial.SerialException
            )
            self.serial.return_value.__exit__.assert_called_once()
        self.assertEqual(self.watch.terminate.call_count, 2)
        self.assertEqual(self.watch.wait.await_count, 2)
        self.assertTrue(self.commands.empty())

    async def test_filters_split_commands_and_exit(self):
        task = await self.start()
        self.input.write(b"PB1 toggle\n[other:17]: PB1 toggle\n")
        for bad in ("", "-1", "101", "43.5", "0; toggle", "toggle"):
            self.input.write(f"[audio_usb:005]: PB1 level {bad}\r\n".encode())
        self.input.write(b"\x1b[0;32m[00:00:00][I][audio_")
        await asyncio.sleep(0.01)
        self.assertTrue(self.commands.empty())
        self.input.write(b"usb:003]: PB1 toggle\x1b[0m\r\n")
        self.assertEqual(await asyncio.wait_for(self.commands.get(), 1), ("toggle",))
        self.assertEqual(self.spawn.call_count, 2)
        task.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await task
        self.watch.terminate.assert_called_once()
        self.watch.wait.assert_awaited_once()
        self.serial.return_value.__exit__.assert_called_once()

    async def test_coalesces_level_bursts_without_crossing_toggles(self):
        task = await self.start()
        self.input.write(
            b"".join(
                f"[audio_usb:100]: PB1 {cmd}\n".encode()
                for cmd in (
                    "level 35",
                    "level 40",
                    "level 100",
                    "toggle",
                    "level 3",
                    "level 2",
                    "level 0",
                )
            )
        )
        for args in (("level", "100"), ("toggle",), ("level", "0")):
            self.assertEqual(await asyncio.wait_for(self.commands.get(), 1), args)
        self.assertEqual(self.spawn.call_count, 4)
        task.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await task


class SetupTests(TestCase):
    def test_launch_settings_round_trip(self):
        args = SimpleNamespace(
            serial=SERIAL, dac="Example  USB Output", internal="Example Speaker"
        )
        config = install_mac.settings(args)
        plist = plistlib.loads(plistlib.dumps(install_mac.agent(config)))
        self.assertEqual(
            plist["EnvironmentVariables"],
            {
                "NEEDLE_USB_SERIAL": SERIAL,
                "NEEDLE_DAC_UID": "Example  USB Output",
                "NEEDLE_INTERNAL_UID": "Example Speaker",
            },
        )
        self.assertEqual(plist["ProgramArguments"], install_mac.ARGS)
        self.assertTrue(plist["KeepAlive"])

    def test_refuses_unrelated_agent(self):
        with (
            patch.object(install_mac, "PLIST") as plist,
            patch.object(install_mac, "stop_agent") as stop,
        ):
            plist.read_bytes.return_value = plistlib.dumps(
                {"Label": install_mac.LABEL, "ProgramArguments": ["unrelated"]}
            )
            with self.assertRaisesRegex(SystemExit, "Unrelated"):
                install_mac.uninstall()
            stop.assert_not_called()

    def test_missing_knob_cannot_start_install(self):
        with (
            patch.object(bridge, "knobs", return_value=[]),
            patch.object(install_mac, "run") as run,
        ):
            args = SimpleNamespace(serial=SERIAL, dac="dac", internal="speaker")
            with self.assertRaisesRegex(SystemExit, "No matching"):
                install_mac.install(args, "speaker")
            run.assert_not_called()
