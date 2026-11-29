# Complete guide: build, install and use the elero-cc1101-stick

This guide is written for someone who has never built electronics or flashed a
microcontroller. Follow it from top to bottom. Every step says what you should
see, so you know when something went wrong.

Magyar nyelvű változat: [UTMUTATO.md](UTMUTATO.md)

**Contents**

1. [What this is](#1-what-this-is)
2. [Shopping list](#2-shopping-list)
3. [Wiring](#3-wiring)
4. [Putting the firmware on the ESP32](#4-putting-the-firmware-on-the-esp32)
5. [First test](#5-first-test)
6. [Teaching it your blinds](#6-teaching-it-your-blinds) (4 ways)
7. [Home Assistant and other systems](#7-home-assistant-and-other-systems)
8. [Every function explained](#8-every-function-explained)
9. [Troubleshooting](#9-troubleshooting)
10. [Updating, backup and reset](#10-updating-backup-and-reset)

---

## 1. What this is

Elero sold a USB stick, the **Centero Transmitter Stick** (Elero art. no.
221250001), that let a computer control Elero and Weinor radio blinds, roller
shutters and awnings. It is no longer made.

This project rebuilds that stick from two cheap parts:

- an **ESP32** board: a small computer with a USB port, about 8-15 EUR,
- a **CC1101** radio module for the 868 MHz band, about 3-10 EUR.

The finished device plugs into USB and **behaves exactly like the old stick**.
Home Assistant (with the Elero integration), openHAB, FHEM, ioBroker or
Homebridge talk to it the same way and do not notice the difference.

It talks to the blinds both ways: it sends commands (up, down, stop,
intermediate and tilt position) and receives the answer of each blind (top,
bottom, moving, blocked, overheated ...).

```
 Home Assistant ──USB── ESP32 ──wires── CC1101 ))) 868 MHz ((( Elero motors
   (unchanged)           (this firmware)
```

> **Status:** the software is unit tested and its radio encryption matches two
> other projects that are used with real motors. Hardware tests with real
> motors are still being collected. Pairing (`$PAIR`) is experimental.

---

## 2. Shopping list

| # | Part | What to look for | Approx. price |
|---|---|---|---|
| 1 | **ESP32-S3 DevKitC-1** (recommended) | Any "ESP32-S3 DevKitC-1" or clone with **two USB-C ports** (labelled `USB` and `COM`/`UART`). N8, N8R2, N16R8 versions all work | 8-15 EUR |
| 1b | or a classic **ESP32 DevKit V1** (ESP32-WROOM-32) | Works too, but opening the port can reset it (see [9](#9-troubleshooting)) | 5-8 EUR |
| 2 | **CC1101 module, 868 MHz** | The listing must say **868 MHz** (or 868/915). Good choices: Ebyte **E07-900M10S** (on a carrier board), or a "CC1101 868MHz" module with antenna | 3-10 EUR |
| 3 | **Antenna for 868 MHz** | Usually included: a spring, a wire, or an SMA antenna. A plain wire of **8.2 cm** also works | - |
| 4 | **7 jumper wires**, female-female | "Dupont" wires, 10-20 cm. If your module has no pins, you need to solder | 2 EUR |
| 5 | **USB cable** | Must carry **data**, not only power (USB-C for the S3) | - |
| 6 | Optional: small plastic box | Not metal: metal blocks the radio | - |

### 868 MHz versus 433 MHz: important

CC1101 chips work on both bands, but **the small parts around the chip are
tuned for one band**. Many cheap modules (for example the blue
"RF1100SE"/"HZ1101" boards) are sold as 433 MHz. They do work at 868 MHz, but
with a range of only 1-2 metres. Elero uses 868 MHz.

How to tell:

- The listing or the board print says 868 or 915: good. 433 or 315: short range.
- After setup, `$SNIFF ON` shows the signal strength (`rssi=`). With the blind
  2-5 m away, about -50 to -75 is fine. Around -90, or packets only when the
  stick is next to the motor, means a 433 MHz module or a missing antenna.

### Ready-made boards

Boards with a CC1101 built in (for example LilyGo T-Embed CC1101) use other
pins. They are not supported out of the box yet; you would need to change the
pin numbers in `platformio.ini` and build the firmware yourself.

---

## 3. Wiring

> **Unplug the USB cable while wiring.** The CC1101 runs on **3.3 V only**.
> Connecting it to 5 V destroys it.

The CC1101 has 7 connections we need (GDO2 stays unconnected). The pin names
are printed on the module; different modules use different names for the
same pin, so use this table:

| Signal | Also printed as | ESP32-S3 DevKitC-1 | Classic ESP32 DevKit |
|---|---|---|---|
| VCC | 3V3, 3.3V | **3V3** | **3V3** |
| GND | G | **GND** | **GND** |
| SCK | SCLK, CLK | **GPIO 12** | **GPIO 18** |
| MOSI | SI, SDI | **GPIO 11** | **GPIO 23** |
| MISO | SO, SDO, GDO1 | **GPIO 13** | **GPIO 19** |
| CSN | CS, SS | **GPIO 10** | **GPIO 5** |
| GDO0 | GD0 | **GPIO 9** | **GPIO 26** |
| GDO2 | GD2 | not connected | not connected |

On the board, `GPIO 12` is usually printed as `12` or `IO12`.

### Two common module layouts

**2x5 header** (the blue RFinChina "TI-CC1101" module), seen from the top:

```
      +-----+-----+
 VCC  |  1  |  2  |  VCC
 SI   |  3  |  4  |  SCK         SI   = MOSI
 SO   |  5  |  6  |  GDO2        SO   = MISO
 CSN  |  7  |  8  |  GDO0
 GND  |  9  | 10  |  GND
      +-----+-----+
```

Connect one VCC and one GND; the second pair is the same signal.

**1x8 row** (many green modules and the Ebyte E07 carrier boards):

```
 GND  VCC  GDO0  CSN  SCK  MOSI  MISO  GDO2
  |    |    |     |    |    |     |     (not connected)
```

The order differs between makers: **always go by the printed names**.

### Picture of the connections (ESP32-S3)

```
   CC1101 module                         ESP32-S3 DevKitC-1
  +-------------+                       +------------------+
  | VCC  ●──────┼───────── red ─────────┤● 3V3             |
  | GND  ●──────┼───────── black ───────┤● GND             |
  | SCK  ●──────┼───────── yellow ──────┤● 12              |
  | MOSI ●──────┼───────── green ───────┤● 11              |
  | MISO ●──────┼───────── blue ────────┤● 13              |
  | CSN  ●──────┼───────── white ───────┤● 10              |
  | GDO0 ●──────┼───────── orange ──────┤● 9               |
  | GDO2 ●      |                       |                  |
  |   ANT ●~~~~ antenna                 |  [USB]   [COM]   |
  +-------------+                       +------------------+
                                           ^ use this one for Home Assistant
```

Tips:

- Keep the wires short (10-15 cm) and put the antenna away from the ESP32 and
  from metal.
- Screw on / solder the antenna. Without one the range is very short.
- Different pins? Change `-DPIN_SCK=...` etc. in `platformio.ini` and build the
  firmware yourself ([4B](#4b-build-it-yourself-with-platformio)).

---

## 4. Putting the firmware on the ESP32

You do this once (and again for updates). Choose **A** (no programming tools,
just a browser) or **B** (build it yourself).

### 4A. Ready-made file, flashed from the browser

1. Open the project's GitHub page, tab **Actions**, click the newest green
   run of **CI** on `main`. At the bottom, under **Artifacts**, download
   `firmware-esp32s3` (or `firmware-esp32` for the classic board). You need
   to be logged in to GitHub. Unzip it.
   The file you need is `elero-cc1101-stick-esp32s3-FULL.bin`.
2. Open **https://espressif.github.io/esptool-js/** in Chrome or Edge
   (Firefox and Safari can't do this).
3. Connect the ESP32 with the USB cable. On the ESP32-S3 either port works for
   flashing.
4. Click **Connect**, choose the port in the list (for example
   "USB JTAG/serial debug unit" or "CP2102"/"CH340"), and **Connect**.
   If nothing connects: hold the **BOOT** button, press and release **RST**
   (or **EN**), release **BOOT**, then try again.
5. Click **Erase Flash** and wait until it is done.
6. In the table set **Flash Address** to `0x0` and choose the `-FULL.bin`
   file. Click **Program**. It takes about 30 seconds.
7. Press **RST** (or unplug and plug in again). The firmware now runs.

### 4B. Build it yourself with PlatformIO

1. Install [Visual Studio Code](https://code.visualstudio.com/) and in it the
   **PlatformIO IDE** extension. Or, on the command line:
   `pip install platformio`.
2. Download this repository (green **Code** button, **Download ZIP**, unzip)
   or `git clone` it.
3. In a terminal in that folder:

   ```
   pio run -e esp32s3 -t upload      # ESP32-S3
   pio run -e esp32   -t upload      # classic ESP32
   ```

   The first run downloads the tools and takes a few minutes.
4. Optional, no hardware needed: `pio test -e native` runs the unit tests.

### Which port is which (Linux, Windows, macOS)

| System | ESP32-S3 (`USB` port) | Classic ESP32 |
|---|---|---|
| Linux / Home Assistant OS | `/dev/ttyACM0`, best: `/dev/serial/by-id/usb-Espressif_...` | `/dev/ttyUSB0` |
| Windows | `COM3`, `COM4` ... (Device Manager, "Ports") | same |
| macOS | `/dev/cu.usbmodem...` | `/dev/cu.usbserial...` |

---

## 5. First test

You talk to the stick with short text commands that start with `$`. Use one of:

- **In the browser:** https://googlechromelabs.github.io/serial-terminal/
  (Chrome/Edge). Set **baud rate 38400**, line ending **LF** (`\n`). Connect.
- **Python tool from this repository** (shows everything live):

  ```
  pip install pyserial
  python3 tools/stick_cli.py /dev/ttyACM0 console
  ```

Close Home Assistant's access to the port first (or test on a PC): only one
program can use the port at a time.

Type:

```
$RADIO
```

Expected: `# CC1101 OK partnum=00 version=14 ...` (`version=04` is fine too).

- `NOT FOUND`, `version=00` or `version=FF`: the ESP32 can't talk to the
  module. Check the wiring ([9](#9-troubleshooting)).

Then:

```
$INFO
```

Expected: `# elero-cc1101-stick 0.2.0 addr=000000 cnt=1 freq=21717A ...`.

The stick prints nothing on its own (so Home Assistant never sees text it
doesn't expect), so an empty window after connecting is normal.

---

## 6. Teaching it your blinds

The blinds only obey transmitters they have learned. You have four ways; pick
the first one that applies to you.

| Situation | Use |
|---|---|
| You still have the **old Elero stick** and it works | [6A: clone the old stick](#6a-clone-the-old-stick-recommended) |
| You only have a **hand remote** (TempoTel, VarioTel, MonoTel ...) | [6B: clone a hand remote](#6b-clone-a-hand-remote) |
| No working transmitter, or you want the stick as an extra transmitter | [6C: pair as a new transmitter](#6c-pair-as-a-new-transmitter-experimental) |
| You already know the addresses (e.g. from esphome-elero) | [6D: enter by hand](#6d-enter-channels-by-hand) |

### 6A. Clone the old stick (recommended)

The new stick takes over the **identity** of your old stick. The blinds then
think it is the old one, and nothing has to be re-learned. Home Assistant keeps
its channel numbers.

1. Keep the old stick plugged in where it was; put the new one in a PC (or a
   second USB port) 1-5 m away. Open the console.
2. `$SNIFF ON`, then move a blind with the old stick (from Home Assistant).
   You should see lines like:

   ```
   # RX cnt=41 typ=6A ... src=908BEF ... dst=E039C9 ... rssi=-58 crc=1
   # RX cnt=12 typ=CA ... src=E039C9 ... rssi=-71 crc=1
   ```

   `typ=6A` is the old stick's command, `typ=CA` the blind's answer. If you see
   nothing, go to [9](#9-troubleshooting) (frequency, antenna). `$SNIFF OFF`.
3. `$LEARN ANY`, then use **each channel** of the old stick once (move each
   blind from Home Assistant). Each new one prints:

   ```
   # LEARNED channel 2
   CH 2 E039C9 rf=2 src=908BEF pi1=6A pi2=00 hop=0A p1=00 p2=04 status=00
   ```

4. `$LEARN OFF`, then `$LIST` to see all channels.
5. Unplug the old stick, plug the new one into the Home Assistant machine and
   set the integration to the new port ([7](#7-home-assistant-and-other-systems)).

Keep the old stick: if you ever need to start again, you can repeat this.

### 6B. Clone a hand remote

Same as 6A, but you press buttons on a hand remote. The stick then sends the
remote's packets, so the blinds react as if the remote was pressed.

1. `$SNIFF ON`, press UP on the remote: you should see `typ=44` lines (hand
   remotes send "button" packets). Note the `src=` value: that is the remote's
   address. `$SNIFF OFF`.
2. `$LEARN 1A010D` (the remote's address) or `$LEARN ANY`.
3. Select each channel on the remote and press UP or DOWN once. Each prints
   `# LEARNED channel n`.
4. `$LEARN OFF`, `$LIST`.

Note: remote packets go to a channel number, not to one blind address. Whether
blinds send their status back to such packets depends on the motor. Use 6A or
6C if you need status feedback.

### 6C. Pair as a new transmitter (experimental)

This teaches a motor the stick's **own address**, just like adding a new hand
remote. It needs no old stick. The packet format comes from
[manuschillerdev/esphome-elero](https://github.com/manuschillerdev/esphome-elero)
and is based on recordings of real remotes, but pairing has not been confirmed
on many motors yet.

The motor accepts a new transmitter only for a few minutes after it was
**switched on**:

> **Warning:** switching the power off and on puts **every motor on that
> circuit** into learn mode. Pair one motor at a time; if possible, switch only
> that motor's supply. Pairing works on the motor's radio channel `n` (1-15),
> use the stick channel number you want this blind to have in Home Assistant.

1. Have the stick within a few metres of the motor, console open.
   If you want a particular own address, set it first: `$ADDR 4a5b6c`.
   Otherwise the stick uses a number made from its chip ID.
2. Switch the motor's power **off for 10 seconds, then on**.
3. Within 5 minutes type `$PAIR 4` (for channel 4) and press Enter.
4. The motor starts moving. **Within one second** of it starting, send
   `$PAIR UP`. Tip: type `$PAIR UP` in advance and only press Enter when the
   motor moves.
5. The motor moves again. Within one second, send `$PAIR DOWN` (again: type
   it in advance).
6. The **motor stops**: it has learned the stick. The stick prints
   `# PAIR done: channel 4` and the channel settings. If the motor answered
   during pairing, the stick uses its address from now on, like the original
   stick (`pi1=6A`), and you get status feedback.
7. Test: `$SEND 4 UP`, `$SEND 4 STOP`.

If the motor keeps moving after step 5, it did not learn: switch the power off
and on and start again. Type faster: the motor waits about one second for each
step. `$PAIR OFF` cancels.

### 6D. Enter channels by hand

If you know the addresses (for example from an esphome-elero YAML, or from
`$SNIFF`):

```
$ADDR f0d008                  the address this stick sends from (the "remote_address")
$CH 4 a831e5                  stick channel 4 -> blind with address a831e5
$CH 5 a1b2c3,d4e5f6           channel 5 -> two blinds at once (a group, max 4)
$CH 6 a831e5 RF=3 HOP=0B P2=03   with extra options (see section 8)
$SEND 4 UP                    try it
```

---

## 7. Home Assistant and other systems

### Home Assistant with the Elero integration

1. Install the integration
   [W00D00/home-assistant-elero](https://github.com/W00D00/home-assistant-elero)
   with [HACS](https://hacs.xyz): HACS, three dots, **Custom repositories**,
   add the URL as type **Integration**, then install **Elero Centero** and
   restart Home Assistant.
2. Plug the stick into the Home Assistant machine, into the ESP32-S3's
   **`USB`** port.
3. **Settings, Devices & services, Add integration, Elero**.
4. Choose **USB / serial port** and select the port. Prefer the
   `/dev/serial/by-id/usb-Espressif_...` entry: it stays the same after a
   restart. (In Home Assistant OS you find it under **Settings, System,
   Hardware, All hardware**.)
5. The serial number is filled in from the USB port. If the field stays
   empty, type anything unique, for example `esp32-elero`.
6. Tick "create a cover for every taught channel", or add covers one by one
   with **Configure, Add cover**.

The original stick is found automatically because Home Assistant knows its USB
ID; the ESP32 has a different ID, so you select the port yourself, once.

Moving from the old stick: if the channels are the same (6A), you can use
**Reconfigure** on the existing Elero entry and just change the port. If the
serial number differs, create a new entry and remove the old one.

### Other systems

Anything that worked with the original stick works the same: point it at the
new serial port (38400 baud, 8N1).

- openHAB: `elerotransmitterstick` binding, bridge `portName`.
- FHEM: `EleroStick` module, device path.
- ioBroker: `elero-usb-transmitter` adapter, serial port setting.
- Homebridge: `homebridge-elero-stick`, port setting.

### Network instead of USB (optional)

The Home Assistant integration can also reach a stick over the network with
ser2net. Plug the stick into any Linux machine (for example a Raspberry Pi near
the blinds), run ser2net on its port, and choose **Network (ser2net)** in the
integration.

---

## 8. Every function explained

### What happens when Home Assistant moves a blind

1. Home Assistant sends **Easy Send** (channel, command) to the stick.
2. The stick builds an Elero radio packet with its address, the blind's
   address and a running counter, scrambles ("encrypts") it the Elero way and
   sends it **twice, 50 ms apart**.
3. Before sending it **listens**: if another transmitter is on air, it waits
   10, 20, then 40 ms and tries again; the last try is sent anyway.
4. The blind answers with its status (for example "moving down").
   The stick passes that to Home Assistant as **Easy Ack**.
5. No answer after 0.5 s: the command is sent again. Still none after 1 s:
   the stick asks the blind for its status. After 1.5 s it answers Home
   Assistant with the last known status (Home Assistant waits 2 s).
6. While a blind reports "moving", the stick asks it every **2 seconds**
   where it is (for at most 2 minutes), so the stored status is fresh when it
   stops. These checks are not sent to Home Assistant; they keep the last
   known status correct. After **STOP**, "moving" reports in the next
   3 seconds are ignored, because they are late echoes.

**Easy Info** (Home Assistant asking "where is the blind?") works the same with
the "check" command. **Easy Check** ("which channels exist?") is answered at
once from the channel table.

### Radio watchdog

Every 5 seconds the firmware checks that the CC1101 is still listening. If it
stopped (idle) or its receive buffer overflowed, it is restarted; after three
failed checks in a row the chip is reset and configured again. `$RADIO` shows
how often this happened (`recoveries=`, `resets=`) and how often the band was
busy (`busy=`).

### Console commands

Type them in the console ([5](#5-first-test)). Upper or lower case does not
matter. Addresses are 6 hex digits (`a831e5`), channels 1-15. All settings are
saved in the ESP32's flash and survive power loss.

| Command | What it does | Example |
|---|---|---|
| `$HELP` | Short list of commands | |
| `$INFO` | Version, own address, counter, frequency, switches (sniff, learn, poll, pair) | |
| `$RADIO` | Is the CC1101 found? Plus watchdog/busy counters | |
| `$LIST` | All 15 channels with their settings and last status | |
| `$ADDR <hex6>` | Set the stick's own radio address | `$ADDR f0d008` |
| `$CH <n> <dst>[,<dst>...] [options]` | Set channel *n* by hand | `$CH 4 a831e5` |
| `$DEL <n>` | Delete channel *n* | `$DEL 4` |
| `$LEARN ANY` | Learn channels from any stick/remote heard | |
| `$LEARN <hex6>` | Learn only from this transmitter | `$LEARN 908bef` |
| `$LEARN OFF` | Stop learning | |
| `$PAIR <n>` | Start pairing channel *n* with a motor in learn mode (6C) | `$PAIR 4` |
| `$PAIR UP` / `$PAIR DOWN` | Pairing confirmation steps | |
| `$PAIR OFF` | Cancel pairing (also stops by itself after 5 minutes) | |
| `$SEND <n> <cmd>` | Send UP, DOWN, STOP, TILT, INT or CHECK; prints the answer | `$SEND 4 DOWN` |
| `$SNIFF ON` / `OFF` | Print every radio packet heard and sent | |
| `$POLL ON` / `OFF` | Status checks while moving (on after every restart) | |
| `$FREQ <f2> <f1> <f0>` | CC1101 frequency registers, default `21 71 7A` | `$FREQ 21 71 C0` |
| `$FACTORY` | Erase all settings (channels, address) | |

`$CH` options (normally learned automatically; only change them if you know
why):

| Option | Meaning | Default |
|---|---|---|
| `RF=n` | Radio channel byte sent on air | channel number |
| `SRC=hex6` | Send this channel from another address | own address |
| `PI1=hh` | Packet type: `6A` addressed command, `44` remote button | `6A` |
| `PI2=hh` | Second type byte | `00` |
| `HOP=hh` | Hop byte | `0A` |
| `P1=hh`, `P2=hh` | Two plain payload bytes. Some motors need `P2=03` | `00`, `04` |

### Commands and status codes

| Command | Code | | Status | Code |
|---|---|---|---|---|
| CHECK (where are you?) | 00 | | no information | 00 |
| STOP | 10 | | top (open) | 01 |
| UP | 20 | | bottom (closed) | 02 |
| TILT / ventilation | 24 | | intermediate | 03 |
| DOWN | 40 | | tilt / ventilation | 04 |
| INT (intermediate) | 44 | | blocked (obstacle) | 05 |
| | | | overheated | 06 |
| | | | timeout | 07 |
| | | | start moving up / down | 08 / 09 |
| | | | moving up / down | 0A / 0B |
| | | | stopped | 0D |
| | | | top + tilt | 0E |
| | | | bottom + intermediate / off | 0F |
| | | | switched off / on (receivers) | 10 / 11 |

### Serial protocol (for developers)

```
Easy Check   AA 02 4A cs             -> AA 04 4B hi lo cs        learned channel mask
Easy Send    AA 05 4C hi lo cmd cs   -> AA 05 4D hi lo st cs     status after the command
Easy Info    AA 04 4E hi lo cs       -> AA 05 4D hi lo st cs     current status
cs = (0x100 - sum of all previous bytes) & 0xFF
mask: bit (n-1) = channel n
```

`tools/stick_cli.py` sends these frames and prints the answers with timing,
for the old and the new stick alike:

```
python3 tools/stick_cli.py /dev/ttyACM0 check
python3 tools/stick_cli.py /dev/ttyACM0 send 4 up
python3 tools/stick_cli.py /dev/ttyACM0 info 4
```

---

## 9. Troubleshooting

| Problem | Likely cause and fix |
|---|---|
| `$RADIO` says `NOT FOUND`, `version=00` | MISO wire, or the module has no power. Check VCC=3V3, GND, MISO |
| `version=FF` | SCK, MOSI or CSN wire wrong or loose |
| Console shows nothing at all | Wrong port (S3: try the other USB port), wrong baud rate (38400), no line ending (choose LF) |
| No `# RX` lines with `$SNIFF ON` | No antenna; module tuned for 433 MHz (move closer to test); frequency: try `$FREQ 21 71 C0`, then `$FREQ 21 62 76` (868.0 MHz) |
| `crc=0` on most lines | Weak signal or slightly wrong frequency (same as above) |
| Blind doesn't react, but `# TX` lines appear | Wrong address or channel: compare `$SNIFF` output of the old stick with `$LIST`; some motors need `P2=03` |
| Blind reacts but Home Assistant shows wrong state | Blind's answer not heard (range), see `$SNIFF`; answers arrive as `typ=CA`/`C9` |
| Home Assistant can't open the port | Wrong port (use the `USB` port on the S3 and the by-id path); another program (terminal) still has it open |
| Classic ESP32: first command after a restart is lost | Opening the port resets the board (DTR). Use an ESP32-S3, or put a 10 µF capacitor between EN and GND |
| Short range | 433 MHz module, antenna missing or near metal/ESP32; use an 868 MHz module |
| `busy=` keeps rising in `$RADIO` | Another transmitter (or noise) on 868 MHz; the stick still sends after the last try |
| Pairing: motor keeps moving after `$PAIR DOWN` | Not learned. Power off/on, repeat faster; or use 6A/6B |

When asking for help, include the output of `$INFO`, `$RADIO`, `$LIST` and a
few `$SNIFF ON` lines.

---

## 10. Updating, backup and reset

- **Backup:** copy the output of `$LIST` and `$INFO` into a text file. You can
  type the `$ADDR` and `$CH` lines back in at any time.
- **Update:** flash the new firmware as in [4](#4-putting-the-firmware-on-the-esp32).
  With **4B** (`pio run -t upload`) the settings are kept. With **4A** don't
  click **Erase Flash**, and flash only `elero-cc1101-stick-esp32s3.bin` at
  address `0x10000` to keep the settings; a full flash erases them.
- **Reset:** `$FACTORY` erases all settings.

---

## Credits

- Encryption: reverse engineered by
  [QuadCorei8085/elero_protocol](https://github.com/QuadCorei8085/elero_protocol) (MIT).
- Radio settings and packet layout:
  [andyboeh/esphome-elero](https://github.com/andyboeh/esphome-elero),
  [stanleypa/eleropy](https://github.com/stanleypa/eleropy).
- Watchdog, back-off, movement polling, pairing packets and test vectors:
  ideas and data from
  [manuschillerdev/esphome-elero](https://github.com/manuschillerdev/esphome-elero)
  (MIT, Copyright (c) 2024 pfriedrich84). The code here is an independent
  implementation.
