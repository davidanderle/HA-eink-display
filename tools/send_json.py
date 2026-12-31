"""Sends a JSON file to the display. See lib/transfer/transfer.h for the protocol.

Usage: python send_json.py data.json [--this-week]

--this-week moves the calendar to the current week, starting yesterday. Handy for
sending the example.
"""
import asyncio
import datetime
import json
import struct
import sys
import time
import zlib

SERVICE = "6ff79d5c-e899-4531-90d8-5cc8adcf65a2"
CHARACTERISTIC = "6ff79d5d-e899-4531-90d8-5cc8adcf65a2"
MAX_ATTRIBUTE = 512
DATA_HEADER = 5
# Wait for a reply to every nth frame, so that they don't pile up
ACKNOWLEDGE_EVERY = 8
ATT_HEADER = 3


def frames(message: bytes, frame_size: int):
    yield struct.pack("<BBII", 1, 1, len(message), zlib.crc32(message))
    step = frame_size - DATA_HEADER
    for offset in range(0, len(message), step):
        yield struct.pack("<BI", 2, offset) + message[offset : offset + step]


async def send(client, message: bytes) -> None:
    """The reply to the last frame tells if the whole message is correct"""
    characteristic = client.services.get_characteristic(CHARACTERISTIC)
    # Missing from older firmware, or if the OS still remembers the services of that
    can_skip = "write-without-response" in characteristic.properties
    parts = list(frames(message, min(MAX_ATTRIBUTE, client.mtu_size - ATT_HEADER)))
    for i, frame in enumerate(parts):
        response = not can_skip or i % ACKNOWLEDGE_EVERY == 0 or i == len(parts) - 1
        await client.write_gatt_char(characteristic, frame, response=response)


def move_to_this_week(data: dict) -> None:
    now = datetime.datetime.now()
    for calendar in data.get("calendars", []):
        for i, day in enumerate(calendar["days"]):
            date = now.date() + datetime.timedelta(days=i - 1)
            day["date"] = date.isoformat()
            day["name"] = ("Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun")[date.weekday()]
    data["week_number"] = now.isocalendar().week
    data["updated"] = now.strftime("%H:%M")


async def main(path: str, this_week: bool) -> None:
    from bleak import BleakClient, BleakScanner

    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    if this_week:
        move_to_this_week(data)

    print("Waiting for the display to advertise...")
    device = await BleakScanner.find_device_by_filter(
        lambda d, adv: SERVICE in adv.service_uuids or adv.local_name == "Tengri", timeout=20 * 60
    )
    if device is None:
        sys.exit("Display not found")
    # Sets the clock of the display
    data["timestamp"] = int(time.time())
    message = json.dumps(data, ensure_ascii=False, separators=(",", ":")).encode()

    async with BleakClient(device) as client:
        # The first write triggers the pairing
        await send(client, message)
    print(f"Sent {len(message)} bytes")


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--this-week"]
    if len(args) != 1:
        sys.exit(__doc__)
    asyncio.run(main(args[0], "--this-week" in sys.argv))
