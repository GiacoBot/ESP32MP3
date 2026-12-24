#!/usr/bin/env python3
"""Talk to the player over USB: update the firmware, send commands, read logs.

    device.py update .pio/build/esp32dev/firmware.bin
    device.py cmd status "play 3"
    device.py log 20            # current log, without restarting the board
    device.py log 20 --reset    # restart the board and show the boot log
    device.py screen            # what the display shows
    device.py put tone.flac     # test file, then: cmd "test play tone.flac"
    device.py install .pio/build/recovery     # first installation, needs ENTER
    device.py merge .pio/build/esp32dev player.bin   # one file for a release

Needs pyserial, already included in PlatformIO's own Python.
"""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import time
import zlib

import serial
from serial.tools import list_ports

BAUD = 115200
FAST_BAUD = 921600
USB_SERIAL_VIDS = {0x1A86, 0x10C4, 0x0403}  # WCH (CH340), Silicon Labs, FTDI
CONFIRM_TIMEOUT = 40


class DeviceError(Exception):
    pass


def find_port():
    ports = [p.device for p in list_ports.comports() if p.vid in USB_SERIAL_VIDS]
    if len(ports) != 1:
        raise DeviceError(f"expected one USB serial port, found {ports or 'none'}: use --port")
    return ports[0]


# Two transistors connect DTR and RTS to EN and GPIO0. While the two lines have
# the same level nothing happens; DTR released with RTS asserted pulls EN low.
# Keeping both asserted (as Linux does when it opens the port) and moving only
# DTR means that opening the port never restarts the board.
def open_port(port):
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, BAUD, 0.1
    s.dtr = s.rts = True
    s.open()
    return s


def reset(s):
    s.dtr = False
    time.sleep(0.1)
    s.reset_input_buffer()
    s.dtr = True


def lines(s, seconds):
    """Yield the text lines received within the given time."""
    pending, end = b"", time.monotonic() + seconds
    while time.monotonic() < end:
        pending += s.read(max(1, s.in_waiting))
        while b"\n" in pending:
            line, pending = pending.split(b"\n", 1)
            yield line.decode("utf-8", "replace").strip("\0 \r\t")  # \0: noise of the speed change


def wait_for(s, prefix, seconds):
    for line in lines(s, seconds):
        if line.startswith("ERR"):
            raise DeviceError(line)
        if line.startswith(prefix):
            return line
    raise DeviceError(f"no '{prefix}' from the board after {seconds} s")


def enter_maintenance(s):
    reset(s)
    old_timeout, s.timeout = s.timeout, 0.05  # the board listens for 250 ms
    pending, end = b"", time.monotonic() + 5
    while time.monotonic() < end:
        s.write(b"MAINT\n")
        pending += s.read(256)
        if b"MAINT READY" in pending:
            s.timeout = old_timeout
            time.sleep(0.1)
            s.reset_input_buffer()
            return
    raise DeviceError("the board did not enter maintenance mode "
                      "(is a firmware with serial update installed?)")


def firmware_id(image):
    """ELF SHA-256 stored in the app descriptor, as printed by the firmware."""
    if image[0] != 0xE9 or struct.unpack_from("<I", image, 0x20)[0] != 0xABCD5432:
        raise DeviceError("not an ESP32 application image")
    return image[0xB0:0xB8].hex()


def send_chunks(s, data):
    chunk_size = int(wait_for(s, "OK SEND", 5).split()[2])
    s.timeout = 5  # erasing flash blocks can take a while
    offset, percent, started = 0, -1, time.monotonic()
    while offset < len(data):
        chunk = data[offset:offset + chunk_size]
        s.write(chunk + struct.pack("<I", zlib.crc32(chunk)))
        answer = s.read(1)
        if answer == b"K":
            offset += len(chunk)
        elif answer != b"R":
            s.timeout = 0.5
            raise DeviceError(f"transfer stopped at {offset}: {(answer + s.read(200))!r}")
        if offset * 10 // len(data) != percent:
            percent = offset * 10 // len(data)
            print(f"  {percent * 10}%", flush=True)
    s.timeout = 0.1
    print(f"  sent {len(data)} bytes in {time.monotonic() - started:.0f} s")


def update(s, path, confirm):
    with open(path, "rb") as f:
        image = f.read()
    wanted = firmware_id(image)
    print(f"Updating to firmware {wanted}")
    enter_maintenance(s)
    s.write(b"INFO\n")
    print(" ", wait_for(s, "INFO", 2))
    s.write(f"BAUD {FAST_BAUD}\n".encode())
    wait_for(s, "OK BAUD", 2)
    time.sleep(0.05)
    s.baudrate = FAST_BAUD
    time.sleep(0.05)
    s.write(f"UPDATE {len(image)} {hashlib.md5(image).hexdigest()}\n".encode())
    send_chunks(s, image)
    wait_for(s, "OK DONE", 15)
    s.baudrate = BAUD
    if not confirm:
        return
    # A reset before the confirmation would bring the old firmware back
    print("Waiting for the new firmware to confirm itself...")
    for line in lines(s, CONFIRM_TIMEOUT):
        print("  |", line)
        if "firmware" in line and "confirmed" in line:
            if wanted not in line:
                break
            print("Update complete")
            return
    raise DeviceError("new firmware not confirmed: the board goes back to the old one "
                      "at the next reset")


def put(s, path):
    """Copy a file into the test folder of the SD card."""
    with open(path, "rb") as f:
        data = f.read()
    print(os.path.basename(path))
    s.reset_input_buffer()
    s.write(f"test put {len(data)} {FAST_BAUD} {os.path.basename(path)}\n".encode())
    wait_for(s, "OK BAUD", 3)
    s.baudrate = FAST_BAUD
    try:
        send_chunks(s, data)
    finally:
        s.baudrate = BAUD
    wait_for(s, "ok", 3)


def screen(s):
    """Print the display content, two rows of pixels for each line of text."""
    s.reset_input_buffer()
    s.write(b"screen\n")
    rows = [line for line in lines(s, 2) if len(line) == 128 and set(line) <= {"0", "1"}]
    if len(rows) != 64:
        raise DeviceError("no screen from the board")
    rows = [row[::-1] for row in rows[::-1]]  # the display is mounted upside down
    for top, bottom in zip(rows[::2], rows[1::2]):
        print("".join(" ▀▄█"[int(a) + 2 * int(b)] for a, b in zip(top, bottom)))


def boot_mode(s):
    """Restart the chip with GPIO0 low and return the boot mode it reports."""
    s.dtr = False  # with RTS asserted: EN low
    s.rts = True
    time.sleep(0.1)
    s.reset_input_buffer()
    s.dtr = True   # EN released, then GPIO0 low
    s.rts = False
    text, end = b"", time.monotonic() + 0.4
    while time.monotonic() < end:
        text += s.read(max(1, s.in_waiting))
    s.rts = True   # both asserted again: lines at rest
    match = re.search(rb"boot:0x[0-9a-f]+ \((\w+)", text)
    return match[1].decode() if match else "no answer"


FLASH_OPTIONS = ["--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "8MB"]


def flash_images(build_dir, packages):
    """Address and file of everything a new board needs."""
    images = ["0x1000", os.path.join(build_dir, "bootloader.bin"),
              "0x8000", os.path.join(build_dir, "partitions.bin"),
              "0xe000", os.path.join(packages, "framework-arduinoespressif32", "tools",
                                     "partitions", "boot_app0.bin"),
              "0x10000", os.path.join(build_dir, "firmware.bin")]
    for path in images[1::2]:
        if not os.path.isfile(path):
            raise DeviceError(f"missing {path}")
    return images


def merge(build_dir, packages, output):
    """Join everything in one file, to be written at address 0 with any tool.

    It also covers the area of the settings: last song and paired speakers are forgotten.
    """
    images = flash_images(build_dir, packages)
    if subprocess.run([sys.executable, os.path.join(packages, "tool-esptoolpy", "esptool.py"),
                       "--chip", "esp32", "merge_bin", "-o", output] + FLASH_OPTIONS + images).returncode:
        raise DeviceError("merge failed")


def install(port, build_dir, packages, wait):
    """Write bootloader, partitions and firmware through the ROM loader.

    On Rev 1.0 GPIO2 has a pull-up, so the chip enters the real download mode
    only while ENTER is held. Without it the ROM starts in UART_BOOT: esptool
    connects anyway, but the flash is not reachable and every write is lost.
    """
    images = flash_images(build_dir, packages)
    print("Hold ENTER on the board...", flush=True)
    with open_port(port) as s:
        end = time.monotonic() + wait
        while (mode := boot_mode(s)) != "DOWNLOAD_BOOT":
            if time.monotonic() > end:
                reset(s)
                raise DeviceError(f"ENTER not detected (boot mode: {mode})")
    print("ENTER detected, it can be released", flush=True)

    esptool = [sys.executable, os.path.join(packages, "tool-esptoolpy", "esptool.py"),
               "--chip", "esp32", "--port", port, "--before", "no_reset", "--after", "no_reset"]
    probe = subprocess.run(esptool + ["--no-stub", "flash_id"], capture_output=True, text=True)
    if "Detected flash size: 8MB" not in probe.stdout:
        raise DeviceError("flash not reachable, nothing written:\n" + probe.stdout[-600:])
    written = subprocess.run(esptool + ["--baud", "460800", "write_flash", "-z"] + FLASH_OPTIONS + images)
    if written.returncode:
        raise DeviceError("writing failed: run install again")
    with open_port(port) as s:
        reset(s)
        for line in lines(s, 20):
            print("  |", line, flush=True)


def command(s, text):
    s.reset_input_buffer()
    s.write(text.encode() + b"\n")
    for line in lines(s, 5):
        print(line)
        if line in ("ok", "error"):
            return line == "ok"
    raise DeviceError(f"no answer to '{text}'")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port")
    sub = parser.add_subparsers(dest="action", required=True)
    p = sub.add_parser("update")
    p.add_argument("image")
    p.add_argument("--no-confirm", action="store_true", help="do not wait for the confirmation")
    p = sub.add_parser("cmd")
    p.add_argument("commands", nargs="+")
    p = sub.add_parser("log")
    p.add_argument("seconds", type=float, nargs="?", default=10)
    p.add_argument("--reset", action="store_true")
    p = sub.add_parser("put")
    p.add_argument("files", nargs="+")
    sub.add_parser("screen")
    p = sub.add_parser("install")
    p.add_argument("build_dir")
    p.add_argument("--packages", default=os.path.expanduser("~/.platformio/packages"))
    p.add_argument("--wait", type=float, default=120, help="seconds to wait for ENTER")
    p = sub.add_parser("merge")
    p.add_argument("build_dir")
    p.add_argument("output")
    p.add_argument("--packages", default=os.path.expanduser("~/.platformio/packages"))
    args = parser.parse_args()

    try:
        if args.action == "merge":
            merge(args.build_dir, args.packages, args.output)
            return 0
        if args.action == "install":
            install(args.port or find_port(), args.build_dir, args.packages, args.wait)
            return 0
        with open_port(args.port or find_port()) as s:
            if args.action == "update":
                update(s, args.image, not args.no_confirm)
            elif args.action == "put":
                for path in args.files:
                    put(s, path)
            elif args.action == "screen":
                screen(s)
            elif args.action == "cmd":
                if not all([command(s, c) for c in args.commands]):
                    return 1
            else:
                if args.reset:
                    reset(s)
                started = time.monotonic()
                for line in lines(s, args.seconds):
                    print(f"{time.monotonic() - started:6.2f} {line}", flush=True)
    except (DeviceError, serial.SerialException) as e:
        print(f"Error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
