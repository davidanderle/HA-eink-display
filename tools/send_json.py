"""Sends a JSON file to the display. See inc/secure.h and lib/transfer/transfer.h for the protocol.

Usage: python send_json.py data.json [--this-week] [--key KEY | --setup-key KEY]

--this-week moves the calendar to the current week, starting yesterday. Handy for
sending the example.

--setup-key pairs with a display that shows a QR code, with the key that's below the code. It
prints the key to use from then on. HA can't send anything afterwards, until the button is held
for 5s and HA is paired again.

--key is what --setup-key has printed. Instead of it you can set the variable EINK_KEY.
"""
import argparse
import asyncio
import datetime
import hmac
import json
import os
import struct
import sys
import time

SERVICE = "6ff79d5c-e899-4531-90d8-5cc8adcf65a2"
CHARACTERISTIC = "6ff79d5d-e899-4531-90d8-5cc8adcf65a2"
MAX_ATTRIBUTE = 512
DATA_HEADER = 5
ATT_HEADER = 3


def frames(message: bytes, frame_size: int, key: bytes):
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM

    nonce = os.urandom(12)
    # The time is a counter that's higher each time
    start = struct.pack("<BBIQ", 1, 2, len(message) + 16, time.time_ns() // 1_000_000) + nonce
    yield start
    data = AESGCM(hmac.digest(key, b"eink v2 msg", "sha256")).encrypt(nonce, message, start)
    step = frame_size - DATA_HEADER
    for offset in range(0, len(data), step):
        yield struct.pack("<BI", 2, offset) + data[offset : offset + step]


async def send(client, message: bytes, key: bytes) -> None:
    """The reply to the last frame tells if the whole message is correct"""
    for frame in frames(message, min(MAX_ATTRIBUTE, client.mtu_size - ATT_HEADER), key):
        await client.write_gatt_char(CHARACTERISTIC, frame, response=True)


def move_to_this_week(data: dict) -> None:
    now = datetime.datetime.now()
    for calendar in data.get("calendars", []):
        for i, day in enumerate(calendar["days"]):
            date = now.date() + datetime.timedelta(days=i - 1)
            day["date"] = date.isoformat()
            day["name"] = ("Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun")[date.weekday()]
    data["week_number"] = now.isocalendar().week
    data["updated"] = now.strftime("%H:%M")


def parse_key(text: str) -> bytes:
    key = bytes.fromhex("".join(text.split()))
    if len(key) != 16:
        raise ValueError
    return key


async def main(args: argparse.Namespace) -> None:
    from bleak import BleakClient, BleakScanner

    with open(args.path, encoding="utf-8") as f:
        data = json.load(f)
    if args.this_week:
        move_to_this_week(data)

    print("Waiting for the display to advertise...")
    device = await BleakScanner.find_device_by_filter(
        lambda d, adv: SERVICE in adv.service_uuids or adv.local_name == "Tengri", timeout=20 * 60
    )
    if device is None:
        sys.exit("Display not found")

    async with BleakClient(device) as client:
        key = args.key
        if args.setup_key:
            key = os.urandom(16)
            await send(client, key, args.setup_key)
            print(f"Paired. The key is {key.hex()}")
        # Sets the clock of the display
        data["timestamp"] = int(time.time())
        message = json.dumps(data, ensure_ascii=False, separators=(",", ":")).encode()
        await send(client, message, key)
    print(f"Sent {len(message)} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("path")
    parser.add_argument("--this-week", action="store_true")
    parser.add_argument("--key", type=parse_key, default=os.environ.get("EINK_KEY"))
    parser.add_argument("--setup-key", type=parse_key)
    options = parser.parse_args()
    if not options.key and not options.setup_key:
        parser.error("either --key or --setup-key is needed")
    asyncio.run(main(options))
