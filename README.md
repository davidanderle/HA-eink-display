# State of project (30 Dec 2026)
- LVGL can render any objects on the E-Ink screen through the IT8951
- HA ESPHome BLE Proxy ready to send data
- PC to ProS3 BLE data exchange works
- The UI shows the JSON received over BLE, encrypted with a key that's shared by scanning a QR code. The last data is saved to SPIFFS
- Only the changed parts of the panel are refreshed
- The IT8951 sleeps between updates, and the ESP32 light or deep sleeps
- HACS component is being prepared [here](https://github.com/davidanderle/HA-eink-display-HACS) (no clue what I'm doing): 

# Introduction
This project contains the necessary BOM and software files to build a Home Assistant E-Ink Display I've been developing through the past years. This display is a thin, light-weight, battery-driven, [E Ink](https://www.eink.com/) [Home Assistant](https://www.home-assistant.io/) display that acts as a BLE peripheral (GATT server) and displays data from my Home Assitant instance. The displayed data at is
- Next 7 days of calendar events from 2 different calendars
- Our home's daily energy/water consumtion
- Real-time commuting time to 2 locations (like work)
- Battery status
- Week number of the year
- House chores/extra TODOs
- Daily weather forecast
- Today's weather, with an hourly chart of the temperature and precipitation
- 6 entities of any kind, like thermostat readings or the next bin collection
- Last refresh time
- Location of users (Home/Work/Away or other named locations)

I started this project on 27 Aug 2023 and is a work in progress. My original attempt was to write the firmware in MicroPython using the LVGL graphics library, but alas after painful trials it turned out that LVGL's MicroPython port is not yet ready to to run on the ESP32-S3 chip. One legacy of this experiment is that now there is a MicroPython driver for the IT8951 chip to drive eink displays on one of the project's branches (TODO link).

# Hardware setup
1. Set the dip-switches into a 0b001 position (sw3 at ON position) to enable the SPI Slave communication. This is counter-intuitive as sw1 should've been bit0...
2. Ensure that the board is powered from a 5V line as the EPD PMIC needs this voltage. On the e-ink ICE driving board, I had to solder a wire on a resistor under the USB connector as the 5V line was not broken out on any of the pins...
![image](https://github.com/davidanderle/HA-eink-display/assets/17354704/3dca032c-fc01-4353-b139-fc69d722a0d5)
3. Download the [CP210x Universal Windows Driver](https://www.silabs.com/documents/public/software/CP210x_Universal_Windows_Driver.zip) and install it to allow you to upload code on the ProS3.
4. Connect the SPI_SCK, SPI_MOSI, SPI_MISO, SPI_CS and HRDY pins to the ICE board. 

# Hellow, world!
I am using a Visual Studio Code setup with PowerShell.
## Espressif setup through Platform-IO
1. Download the PlatformIO extension
2. Clone this repository. Once you open the folder, platformio should automatically recognise it as a project and pull in the required libraries and build tools. Now build the project
3. Put the ProS3 in download mode:
    - Press & hold the `BOOT` button
    - Press the `RST` button
    - Release the `BOOT` button
4. Upload the code on the ProS3
ESP32-S3 has a bug where the bootloader is not always entered/exitted on command, therefore the manual programming step is required...

## To upload the last binary without building
pio run -t nobuild -t upload

## Build environments
- `um_pros3`: always connectable, light sleeps in between. For development
- `um_pros3_battery`: deep sleeps, and advertises for up to 5s every 15 minutes (60s after a reset). It goes back to sleep 1s after a message. While it's asleep, uploading needs the manual download mode above. If it crashes three times in a row, it sleeps for 15 minutes before it tries again, then twice as long each time, up to 12 hours. Below 3.5 V it only checks the battery, once an hour, until it's back above 3.7 V
- `native`: runs the hardware independent tests on the PC with `pio test -e native`

ESP-IDF settings are in `sdkconfig.defaults`, and those only for `um_pros3_battery` in `sdkconfig.battery`. Delete the generated `sdkconfig.um_pros3*` files after changing it.

# Pairing and the BOOT button
Until it's paired, the display shows a QR code. Add the display in HA, and scan the code when HA asks for it. HA then sends it a random key, and from then on the display only accepts messages that are encrypted with that key. What it advertises is encrypted too. The QR code is different after each reset, and it's useless once the display is paired.

Once the firmware is running, `BOOT` is an ordinary button:

| Press | Not paired | Paired |
|---|---|---|
| Short | Switches between the QR code and the last data | Asks HA for an update |
| 5 s | Shows a new QR code | Forgets the key, and shows a QR code |

With `um_pros3_battery` a press wakes the display up too. For a long one keep holding it until the QR code appears.

You can't lock yourself out. New firmware can always be uploaded over USB, paired or not, as nothing is burned into the chip. Uploading keeps the key. `pio run -t erase` removes everything, including the key. The other side of this is that whoever can connect to the USB port can read the key from the flash.

# Sending data
The [Home Assistant integration](https://github.com/davidanderle/HA-eink-display-HACS) does this for you. The rest of this section is about the format.

The message is a JSON object, see [example_ble_data.json](example_ble_data.json). Top-level keys that are left out keep their last value, so it's enough to send what has changed. The calendar starts with yesterday, followed by today, so the sender has to move it on at midnight. The calendar `events`, `steps`, `commute` (minutes) and `locations` hold one entry per person: the first is shown next to 🎃, the second next to 🐸.

`weather` is about today. `hourly_temperature` (°C, line) and `hourly_precipitation` (mm, bars) hold 24 values from midnight, `null` if missing. HA's hourly forecast starts at the current hour, so the sender has to remember the earlier values. The total precipitation on the screen is the sum of the hourly values. It's left out if more than one of them is missing. `precipitation_probability` (%) is optional. Both axes of the chart adapt to the values, but the one of the precipitation goes up to at least 4 mm.

`entities` holds 6 entries, shown row by row in a 3x2 grid. Both `name` and `value` are text, so include the unit. The columns adapt to the text, and the widest one is truncated if it doesn't all fit.

As a BLE attribute holds 512 bytes at most, the message is sent in frames, described in [transfer.h](lib/transfer/transfer.h). To send one from a PC:
```
python3 -m venv .venv
.venv/bin/python -m pip install bleak cryptography
.venv/bin/python tools/send_json.py example_ble_data.json --this-week --setup-key "<key below the QR code>"
```
This pairs the display with the PC instead of HA, and prints the key to use from then on with `--key`. The key below the QR code is in the USB log too. Hold `BOOT` for 5 s to give the display back to HA.

The messages are encrypted with AES-256-GCM, see [secure.h](inc/secure.h). Each has a counter that must be higher than the last one, so a recorded message can't be sent again. The reply to the last frame is the ATT error 0x81 if the key is wrong, and 0x82 if the counter is too low.

The device advertises its battery level in [BTHome](https://bthome.io/) format. Each wake-up changes the packet ID, or the counter if it's encrypted, which can trigger HA to connect if it has new data. A short press of `BOOT` is advertised as a button event for 10 s. The percentage on the screen only changes together with the data, as it isn't worth a refresh of its own.

It also advertises when the panel was last refreshed, which HA shows as a timestamp sensor. The display learns the time from `timestamp` in the messages (Unix time in seconds, `{{ now().timestamp() | int }}` in HA), so include it in each one. A new `timestamp` alone doesn't refresh the panel, but `updated` does, as it's on the screen.

The advertisement also has an error code, as a BTHome count (0 if all is fine). It's shown at the bottom right of the screen too, next to the time of the update. If there are several errors, only the first one of this table is reported:

| Code | Name | Meaning | Ends |
|---|---|---|---|
| 1 | display | The IT8951 doesn't respond. Only advertised, as it can't be shown | With the next successful refresh |
| 2 | transfer | A message was cut off or damaged. On the screen only if it happens twice in a row | With the next complete message |
| 3 | message | A message isn't a JSON object | With the next valid message |
| 4 | storage | The data can't be saved, so it's lost at the next reset | Once it's saved |
| 5 | battery | The battery can't be measured | At a reset |
| 6 | restart | It has restarted after a crash or a voltage drop | With the next valid message |
| 7 | no data | Nothing valid has arrived for 25 hours | With the next valid message |
| 8 | not paired | HA doesn't have the key | Once it's paired |
| 9 | battery empty | Below 3.5 V, so `um_pros3_battery` stops waking up | Charge it. It notices that within an hour, or press `BOOT` |

# IT8951 power
| State between updates | Image kept in the IT8951 | Next update |
|---|---|---|
| SLEEP (default) | Yes | Only what has changed |
| STANDBY (`DISPLAY_IDLE_IN_STANDBY=1`) | Yes | Only what has changed |
| Power cut (`DISPLAY_CUT_POWER_IN_DEEP_SLEEP=1`) | No | Clears and redraws the whole panel |

If the ESP32 restarts while it's sending an image, the IT8951 hangs and keeps HRDY low. `it8951_init()` notices that after 3 s, releases it and redraws the whole screen.

After a deep sleep the IT8951 is only woken up, or powered, once a message has something new and the UI is ready to be drawn. The SPI pins are held low meanwhile, and `display_init()` releases them. Older firmware doesn't do that, so if it's uploaded over a sleeping `um_pros3_battery`, the display only works after a press of `RESET`.

If the IT8951 loses its power in the meantime, e.g. while it's being rewired, the next update notices that, sets it up again and redraws the whole panel.

Set `DISPLAY_PWR_EN_GPIO` to the GPIO of the 5V load switch once there's one. All three are build flags, see [display.h](inc/display.h). GxEPD2's author found that SLEEP draws more than STANDBY, so measure both.

# Special character support
1. Convert ttf/wooff fonts [here](https://lvgl.io/tools/fontconverter) to LVGL format (see [ext_montserrat_14.c](https://github.com/davidanderle/eink_calendar/blob/espidf/src/ext_montserrat_14.c) as example)
2. Display uses [Montserrat](https://fonts.google.com/specimen/Montserrat) extended with [Noto emoji](https://fonts.google.com/noto/specimen/Noto+Emoji) as its default font. 
3. Supported emojies: 0x203C-0x3299 and 🤖🎃😀😁😂🤣😍🥰😘🥺🥚🐸👀🍆🥹😊🙂
4. 🎃 was edited by hand in `ext_montserrat_48.c` to a plain pumpkin without a face, so keep it if you regenerate the font
5. The emoji set can easily be extended but it quickly eats up the flash
6. Check the encoding of characters on [UTF-8 tool](https://www.cogsci.ed.ac.uk/~richard/utf-8.cgi?input=1F970&mode=hex) 

# Test setup
Examine BLE and write to characteristics from [WebBluetooth](chrome://bluetooth-internals/#devices)
[Unity](https://github.com/ThrowTheSwitch/Unity) tests running on the PC or on the ProS3

# HA Bluetooth proxy
[ESPHome Bluetooth proxy](https://esphome.io/projects/?type=bluetooth)

# BOM
- [ProS3](https://www.amazon.co.uk/gp/product/B09X22YBG7/ref=ewc_pr_img_2?smid=AGX9N6DGNRN2Q&psc=1) EPS32-S3 based WiFi+BLE+LiPo charger+PicoBlade to JST cable from [@UnexpectedMaker](https://github.com/UnexpectedMaker)'s [esp32s3](https://github.com/UnexpectedMaker/esp32s3) project, £26.99
- [375678 LiPo](https://www.aliexpress.com/item/1005004946019552.html?spm=a2g0o.cart.0.0.d80e38daNEjZz4&mp=1#nav-specification), 2500mAh, 3.7mm thick battery. (Positive and negative wires are swapped compared to the ProS3's LiPo charger!) £13.41
- [E-Ink VB3300-KCA](https://www.waveshare.com/product/displays/e-paper/epaper-1/10.3inch-e-paper-d.htm?___SID=U), flexible, 450ms full refresh, 4bpp, 10.3", 1872x1404 px display, £156.23+postage
- [ESP32-PICO-D4 WiFi BT donlge](https://www.aliexpress.com/item/1005006118961103.html), £5.58

# Reading the external SPI NOR flash from the ICE board
Using a J-Link Ultra+, download the SEGGER J-Flash SPI tool and go `Target > Read back > Entire chip`. Ensure that your SPI speed is sufficiently low to cope with the wiring's length. At `1MHz` it took me 34sec to download.
![image](https://github.com/davidanderle/HA-eink-display/assets/17354704/6486e221-4802-4124-b2e9-9e668b6178bf)

# UI design
I used [SquareLine Studio](https://squareline.io/) to aid my UI design, but I soon ran into limitations. Therefore many elements were simply adjusted by hand. Some extra widgets were generated by AIs to suit my needs.

# References
ICE driving board
![image](https://github.com/davidanderle/HA-eink-display/assets/17354704/14772f9d-02dd-4990-bba2-ac562887a5ad)

