# Ropixon AT LoRa USB Dongle User Manual

This manual describes the original STM32 dongle. The separate nRF54L05/Zephyr
target keeps the AT and RF interface; its CH343P USB–UART transport, separate
diagnostic UART, missing AUX pins (no AUX commands on board rev 2) and hardware verification status are covered
in the [port documentation](ports/zephyr/README.md).

[Product overview and quick start](README.md) · [Czech user manual](AT_LORA_DONGLE_MANUAL.md) · [Firmware changelog](CHANGELOG.md)

The dongle uses raw LoRa. It sends the payload you supply as text or hex, without adding an application wrapper or encryption. A compatible peer needs matching radio settings.

## Serial Connection

| Parameter | Value |
|-----------|-------|
| Baud rate | 230400 (default) |
| Data bits | 8 |
| Parity | None |
| Stop bits | 1 |
| Flow control | None |
| Line ending | CR+LF (`\r\n`) |

Supported baud rates are 9600, 19200, 38400, 57600, 115200 and 230400. If the USB serial port does not appear, install the [Silicon Labs CP210x VCP driver](https://www.silabs.com/developers/usb-to-uart-bridge-vcp-drivers).

### Communication Test

Send `AT` or `AT+HELP` - dongle will respond with a list of all available commands.

Send `AT+IDENTIFY` - dongle will respond with device identification:
```
Ropixon AT-USB LoRa Dongle, FW: v<version>, HW: <freq_band> <osc_type> v1.0, Build: <date> <time>, UID: xxxxxxxxxxxxxxxxxxxxxxxx
```

---

## AT Commands Reference

### System Commands

| Command | Description | Example |
|---------|-------------|---------|
| `AT` | Print help | `AT` |
| `AT+HELP` | Display all available commands | `AT+HELP` |
| `AT+IDENTIFY` | Return unique device ID | `AT+IDENTIFY` |
| `AT+CAPS` | List firmware capabilities | `AT+CAPS` |
| `AT+FACTORY_RST` | Reset to factory defaults and restart | `AT+FACTORY_RST` |
| `AT+SYS_RESTART` | System restart | `AT+SYS_RESTART` |
| `AT+UART_BAUD` | Set/query baud rate (restarts on change) | `AT+UART_BAUD=230400` |

**Capabilities (`AT+CAPS`)** - one line, comma-separated tokens, no spaces, no trailing `OK`:
```
+CAPS:HOST_V1,TX_DONE,RX_TO_UART,RX_FORMAT,RX_SNR,RADIO_ERR,TX_SAVED,TX_CW,TX_LBT,CAD,TOA,AUX,AUX_PWM_HW,UART_BAUD
```
`HOST_V1` is always present and marks support of host protocol v1 (required by the Python host driver). Host applications should search for individual tokens rather than compare the whole line.

### LoRa TX Parameters

| Command | Description | Values | Example |
|---------|-------------|--------|---------|
| `AT+LR_TX_FREQ` | TX frequency in Hz | 150-960 MHz | `AT+LR_TX_FREQ=869525000` |
| `AT+LR_TX_POWER` | TX power | 0 to +22 dBm | `AT+LR_TX_POWER=14` |
| `AT+LR_TX_SF` | Spreading Factor | 5-12 | `AT+LR_TX_SF=7` |
| `AT+LR_TX_BW` | Bandwidth | 0-9 (see table below) | `AT+LR_TX_BW=7` |
| `AT+LR_TX_CR` | Coding Rate | 45, 46, 47, 48 | `AT+LR_TX_CR=45` |
| `AT+LR_TX_PREAMBLE` | Preamble length | symbols | `AT+LR_TX_PREAMBLE=8` |
| `AT+LR_TX_SYNCWORD` | Sync word | Two hex digits, for example `12` or `34` | `AT+LR_TX_SYNCWORD=12` |
| `AT+LR_TX_CRC` | CRC enable/disable | 0=off, 1=on | `AT+LR_TX_CRC=1` |
| `AT+LR_TX_IQ` | IQ inversion | 0=off, 1=on | `AT+LR_TX_IQ=0` |
| `AT+LR_TX_HEADERMODE` | Header mode | 0=explicit, 1=implicit | `AT+LR_TX_HEADERMODE=0` |
| `AT+LR_TX_LDRO` | Low Data Rate Opt. | 0=off, 1=on, 2=auto | `AT+LR_TX_LDRO=2` |

### LoRa RX Parameters

Same parameters as TX, replace `TX` with `RX` in command names:
`AT+LR_RX_FREQ`, `AT+LR_RX_SF`, `AT+LR_RX_BW`, etc. For the RX sync word, use `AT+LR_RX_SYNCWORD=12` or the same two hex digits set on the transmitter.

> **Important:** `AT+LR_RX_PLDLEN` - Payload length is required for implicit header mode.

### Bandwidth Reference

| Value | Bandwidth | | Value | Bandwidth |
|:-----:|----------:|-|:-----:|----------:|
| 0 | 7.81 kHz  | | 5 | 41.67 kHz |
| 1 | 10.42 kHz | | 6 | 62.5 kHz  |
| 2 | 15.63 kHz | | 7 | 125 kHz   |
| 3 | 20.83 kHz | | 8 | 250 kHz   |
| 4 | 31.25 kHz | | 9 | 500 kHz   |

### Quick Setup Commands

Configure all RF parameters at once:

**TX configuration:**
```
AT+LR_TX_SET=SF:7,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,LDRO:2,Power:22
```

**RX configuration:**
```
AT+LR_RX_SET=SF:7,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,LDRO:2
```

`AT+LR_TX_SET` and `AT+LR_RX_SET` accept any subset of `KEY:value` pairs (keys are case-insensitive): `SF`, `BW`, `CR`, `Freq`, `IQInv`, `HeaderMode`, `CRC`, `Preamble`, `LDRO`, `SyncWord` (2 hex digits), TX only `Power`, RX only `PayloadLen` (used with implicit header, where the receiver must know the exact packet length; 0 = 255 B, which suits explicit header). All values are checked first. A valid command answers a single `OK`; an invalid one answers a single `ERROR: ...` line and changes nothing. The nRF54L05 board stores the whole command in one write; the STM32 EEPROM stores the changed values one by one, so a power loss during the write can keep part of them. Firmware up to 1.4.0 answered `OK` for every parameter and kept the values set before an error. `AT+LR_TX_SET?` and `AT+LR_RX_SET?` list the current values; `AT+LR_RX_SET?` no longer lists the TX power.

> **Tip:** Use [Semtech LoRa Calculator](https://www.semtech.com/design-support/lora-calculator) (select SX1262) to understand how different modulation settings affect your data/packet.

**Simple rule:** High BW + low SF = faster data rate but shorter range. Low BW + high SF = longer range but slower. Use `AT+RF_GET_TOA=<packet_size>` to check Time on Air.

### GFSK Modulation (board rev 2 only)

The nRF54L05 firmware (board rev 2) also transmits and receives GFSK. The STM32 boards stay LoRa-only. `AT+CAPS` lists the `GFSK` token where GFSK is available.

TX and RX each have their own modem: `LORA` or `GFSK`. The SX1262 receives in one modulation at a time, so the dongle cannot listen to LoRa and GFSK together. Prepare the settings first, then switch the modem:

```
AT+FSK_TX_SET=Freq:869525000,Power:14,Bitrate:600,Fdev:400,Shaping:BT0.5,Preamble:16,SyncWord:2DD4,CRC:2
AT+FSK_RX_SET=Freq:869525000,Bitrate:600,Fdev:400,RxBw:4800,Shaping:BT0.5,Preamble:16,SyncWord:2DD4,CRC:2
AT+RF_TX_MODEM=GFSK
AT+RF_RX_MODEM=GFSK
AT+RF_TX_HEX=48656C6C6F
```

| Command | Description |
|---------|-------------|
| `AT+RF_TX_MODEM=LORA\|GFSK`, `?` | Modem for transmission |
| `AT+RF_RX_MODEM=LORA\|GFSK`, `?` | Modem for reception; restarts RX |
| `AT+FSK_TX_SET=KEY:value,...`, `?` | GFSK TX settings |
| `AT+FSK_RX_SET=KEY:value,...`, `?` | GFSK RX settings; restarts RX |

`AT+FSK_TX_SET` and `AT+FSK_RX_SET` work like `AT+LR_TX_SET`: any subset of keys (case-insensitive), all values checked first, one `OK` or one `ERROR: ...` line, one write. The query lists one `KEY:value` line per parameter, then `OK`.

| Key | TX | RX | Values | Default |
|-----|----|----|--------|---------|
| `Freq` | ✓ | ✓ | 150000000-960000000 Hz | band frequency of the build |
| `Power` | ✓ | | 0-22 dBm | 22 |
| `Bitrate` | ✓ | ✓ | 600-300000 b/s | 50000 |
| `Fdev` | ✓ | ✓ | 100-200000 Hz | 25000 |
| `RxBw` | | ✓ | 4800, 5800, 7300, 9700, 11700, 14600, 19500, 23400, 29300, 39000, 46900, 58600, 78200, 93800, 117300, 156200, 187200, 234300, 312000, 373600, 467000 Hz | 117300 |
| `Shaping` | ✓ | ✓ | `OFF`, `BT0.3`, `BT0.5`, `BT0.7`, `BT1` | `BT0.5` |
| `Preamble` | ✓ | ✓ | 1-65535 bits | 32 |
| `SyncWord` | ✓ | ✓ | 1-8 bytes in HEX, or `NONE` | `C194C1` |
| `SyncWordLen` | ✓ | ✓ | 0-64 bits | 24 |
| `CRC` | ✓ | ✓ | 0 (off), 1 or 2 bytes | 2 |
| `CRCInv` | ✓ | ✓ | 0, 1 (inverted CRC) | 1 |
| `CRCPoly`, `CRCSeed` | ✓ | ✓ | 4 HEX digits | `1021`, `1D0F` |
| `Whitening` | ✓ | ✓ | 0, 1 | 1 |
| `WhiteningSeed` | ✓ | ✓ | HEX, 0-1FF | `01FF` |
| `Variable` | ✓ | ✓ | 1 = length byte sent over the air, 0 = fixed length | 1 |
| `PayloadLen` | | ✓ | 1-255 B, packet length with `Variable:0` | 255 |
| `Address` | | ✓ | `OFF`, `NODE`, `NODE_BROADCAST` | `OFF` |
| `NodeAddr`, `BroadcastAddr` | | ✓ | 2 HEX digits | `00` |

- **Both sides must match.** Bit rate, deviation, shaping, preamble, sync word, CRC (length, polynomial, seed, inversion), whitening and the length mode must be the same on the transmitter and the receiver. Choose `RxBw` of at least 2 × `Fdev` + `Bitrate`; the firmware does not enforce it.
- **Sync word:** `SyncWord` without `SyncWordLen` sets the length to all given bytes. `SyncWordLen` may use fewer bits from the start of the sync word. `NONE` means no sync word; the receiver then relies on the preamble only, which is not recommended. The preamble detector is chosen automatically (16 bits from a 24-bit preamble, 8 bits from an 8-bit one).
- **Fixed length:** with `Variable:0` the transmitter sends exactly the given data and the receiver must know their length (`PayloadLen`).
- **Address filtering:** the transmitter does not add an address; it is the first byte of the data. The receiver with `Address:NODE` accepts only packets whose first byte is `NodeAddr`, with `NODE_BROADCAST` also `BroadcastAddr`.
- **Received data:** `+RX:<length>,<data>,RSSI:<rssi>` without SNR, which GFSK does not measure. Packets with a CRC, length or address error are dropped.
- **Mixed modems:** after each transmission the radio returns to the RX modem, so the dongle can, for example, receive LoRa and transmit GFSK.
- **CAD and LBT** work only with the LoRa TX modem; `AT+RF_CAD` and `AT+RF_TX_LBT` answer `ERROR` with the GFSK TX modem. `AT+RF_GET_TOA` uses the TX modem, `AT+RF_GET_TSYM` gives the bit time in µs with GFSK, and `AT+RF_TX_CW` uses the frequency and power of the TX modem.
- **Storage:** LoRa and GFSK settings and both modems are stored separately; switching back to LoRa restores its last settings. `AT+FACTORY_RST` selects LoRa for both directions. This firmware stores the configuration in a new format and converts an older one at start-up, keeping all LoRa settings. Older firmware cannot read the new format: after flashing it, the dongle runs on defaults, read-only, until `AT+FACTORY_RST`.
- **Help:** `AT` shows the modem state and a short overview, `AT+HELP=GFSK` lists only the GFSK commands. The [Semtech SX126x calculator](https://www.semtech.com/design-support/lora-calculator) shows GFSK packet timing; check its units, some versions label seconds as ms.

### RF Transmission and Reception

| Command | Description | Example |
|---------|-------------|---------|
| `AT+RF_TX_HEX` | Transmit data in HEX format | `AT+RF_TX_HEX=48656C6C6F` |
| `AT+RF_TX_TXT` | Transmit data as text | `AT+RF_TX_TXT=Hello` |
| `AT+RF_TX_LBT` | Transmit HEX data after a channel check (CAD) | `AT+RF_TX_LBT=500,0,48656C6C6F` |
| `AT+RF_CAD` | Check the channel with CAD, no transmission | `AT+RF_CAD` |
| `AT+RF_RX_TO_UART` | Enable/disable RX output | `AT+RF_RX_TO_UART=1` |
| `AT+RF_RX_FORMAT` | RX data output format | `AT+RF_RX_FORMAT=HEX` |

**Listen before talk:** `AT+RF_TX_LBT=<max_ms>,<force>,<HEX data>` checks the channel with CAD using the TX settings. If the channel is free, the packet is sent at once. If it is busy, the dongle stays in RX and retries after a random delay, for at most `max_ms` (0-600000, 0 = a single check). If the channel is still busy after `max_ms`, the packet is sent anyway with `force=1` and discarded with `+TX:BUSY` with `force=0`. CAD detects only LoRa traffic with the same SF and BW. `AT+RF_TX_LBT` also stops periodic transmission.

**Channel check only:** `AT+RF_CAD` runs a single CAD with the same TX settings as `AT+RF_TX_LBT` and sends nothing. It answers `OK` and then asynchronously `+CAD:FREE` (no LoRa activity found) or `+CAD:BUSY` (LoRa preamble or data detected, or the dongle is transmitting itself). `+CAD:ERROR` means the check did not finish: an `AT+RF_TX_LBT` was pending, another radio command interrupted it, or the radio did not report a result. Afterwards the dongle returns to RX. One CAD takes only a few symbols, so a free result means the channel was free at that moment.

**Received data format:**
```
+RX:<length>,<data>,RSSI:<rssi>,SNR:<snr>
```
Example: `+RX:5,48656C6C6F,RSSI:-45,SNR:9` (5 bytes, data "Hello" in hex, RSSI -45 dBm, SNR 9 dB)

**Transmission finished:**
```
+TX:DONE
```
Sent asynchronously after every completed RF transmission (`AT+RF_TX_HEX`, `AT+RF_TX_TXT`, `AT+RF_TX_LBT`, `AT+RF_TX_SAVED` and each packet of `AT+RF_TX_SAVED_REPEAT`).

**Channel check result:**
```
+CAD:FREE
+CAD:BUSY
+CAD:ERROR
```
Result of `AT+RF_CAD` (see above).

**Transmission discarded:**
```
+TX:BUSY
```
Sent when a packet was not transmitted: the channel stayed busy for an `AT+RF_TX_LBT` packet, another `AT+RF_TX_LBT` was still pending, another radio command (`AT+RF_TX_HEX`, `AT+RF_TX_CW`...) cancelled it, or `AT+RF_TX_HEX` / `AT+RF_TX_TXT` / `AT+RF_TX_SAVED` arrived while the previous packet was still being transmitted. The packet being transmitted is not interrupted and still ends with `+TX:DONE`. `+TX:BUSY` also ends a packet whose transmission a radio fault interrupted, and a packet requested while the radio is not working. Every accepted packet ends with exactly one `+TX:DONE` or `+TX:BUSY`. If the serial output stays blocked for over a second (nRF54L05), that line can be dropped, so the host should still use its own timeout.

**Radio error:**
```
+RADIO:ERROR
```
Reports the state of the LoRa radio (SX1262), not the result of a packet (packets end with `+TX:DONE` or `+TX:BUSY`). Sent when the radio could not be initialized at startup, when a transmission (`AT+RF_TX_*`, `AT+RF_TX_CW`) or a channel check (`AT+RF_CAD`) is requested while the radio is not working, or when any radio operation fails (SPI, RX, CAD, TX) or `+TX:DONE` does not arrive in time. After a failure the dongle resets and initializes the radio again (up to three attempts) and returns to RX. If that does not help and the radio worked since start-up, the dongle restarts itself. If the radio could not be initialized at start-up, the dongle does not retry and does not restart: AT commands keep working, but no `+TX:DONE` / `+RX:` will follow; check the hardware and use `AT+SYS_RESTART` to try again.

### Saved Packets and Periodic Transmission

Store one packet in NVM memory for later or periodic transmission:

| Command | Description | Example |
|---------|-------------|---------|
| `AT+RF_SAVE_PACKET` | Save packet to memory | `AT+RF_SAVE_PACKET=010203` |
| `AT+RF_TX_SAVED` | Transmit saved packet once (`=1` also accepted); `ERROR: No packet saved` without a saved packet | `AT+RF_TX_SAVED` |
| `AT+RF_TX_SAVED_REPEAT` | Start/stop periodic TX | `AT+RF_TX_SAVED_REPEAT=ON` |
| `AT+RF_TX_NVM_PERIOD` | Set TX period in ms | `AT+RF_TX_NVM_PERIOD=1000` |
| `AT+RF_TX_PERIOD_STATUS` | Periodic TX status as `<active 0/1>,<period_ms>`, e.g. `1,1000` | `AT+RF_TX_PERIOD_STATUS?` |

### RF Test Commands

| Command | Description | Example |
|---------|-------------|---------|
| `AT+RF_TX_CW` | Continuous wave (carrier only) | `AT+RF_TX_CW=1` |
| `AT+RF_GET_TOA` | Calculate Time on Air (ms) | `AT+RF_GET_TOA=10` |
| `AT+RF_GET_TSYM` | Get symbol time | `AT+RF_GET_TSYM` |

### AUX GPIO Pins (1-8)

Pins 7 and 8 use a hardware PWM timer from 1 Hz to 320 kHz. Pins 1–6 use a software timer from 1 Hz to 500 Hz and round duty cycle to whole RTOS ticks. The dongle reports `WARN: duty rounded to X%` when it rounds the requested value.

| Command | Description | Example |
|---------|-------------|---------|
| `AT+AUX` | Set pin state | `AT+AUX=1,1` (pin 1 HIGH) |
| `AT+AUX_PULSE` | Start PWM | `AT+AUX_PULSE=1,1,50` (1 Hz, 50% duty) |
| `AT+AUX_PULSE_STOP` | Stop PWM | `AT+AUX_PULSE_STOP=1` |

---

## Practical Examples

### Example 1: Point-to-Point Communication

**Transmitter:**
```
AT+LR_TX_SET=SF:9,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,Power:22,LDRO:2
AT+RF_TX_HEX=AABBCCDD
```

**Receiver:**
```
AT+LR_RX_SET=SF:9,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,LDRO:2
```

Receiver output: `+RX:4,AABBCCDD,RSSI:-47,SNR:8`

### Example 2: Range Test with Periodic TX

**TX Dongle** (sends packet every 2 seconds):
```
AT+LR_TX_SET=SF:12,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,LDRO:2,Power:22
AT+RF_SAVE_PACKET=31313232333334343535
AT+RF_TX_NVM_PERIOD=2000
AT+RF_TX_SAVED_REPEAT=ON
```

**RX Dongle:**
```
AT+LR_RX_SET=SF:12,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,LDRO:2
AT+RF_RX_TO_UART=1
AT+RF_RX_FORMAT=ASCII
```

Output: `+RX:10,1122334455,RSSI:-68,SNR:5`

### Example 3: CW Test

Transmit carrier wave at 868 MHz with 10 dBm:
```
AT+LR_TX_FREQ=868000000
AT+LR_TX_POWER=10
AT+RF_TX_CW=1
```

Stop: `AT+RF_TX_CW=0`

### Example 4: Change Baud Rate

```
AT+UART_BAUD?        → 115200
AT+UART_BAUD=230400  → OK (dongle restarts)
```

> **Note:** Update your terminal to the new baud rate after restart.

---

## Important Notes

### TX/RX Parameter Compatibility

For successful communication, these RF settings **must match** on both sides:

| Parameter | TX = RX |
|-----------|---------|
| Frequency | `TX_FREQ` = `RX_FREQ` |
| Spreading Factor | `TX_SF` = `RX_SF` |
| Bandwidth | `TX_BW` = `RX_BW` |
| Coding Rate | `TX_CR` = `RX_CR` |
| Sync Word | `TX_SYNCWORD` = `RX_SYNCWORD` |
| Header Mode | `TX_HEADERMODE` = `RX_HEADERMODE` |
| CRC | `TX_CRC` = `RX_CRC` |
| IQ Inversion | `TX_IQ` = `RX_IQ` |
| LDRO | Use `2` (auto) on both sides |

### Range vs. Speed Optimization

| Setting | Maximum Range | Maximum Speed |
|---------|---------------|---------------|
| SF | 12 | 5 |
| BW | 0 (7.81 kHz) | 9 (500 kHz) |
| CR | 48 (4/8) | 45 (4/5) |
| Power | 22 dBm | 22 dBm |

Actual range depends on the antennas, installation and surroundings.

### Header Modes

| Mode | Value | Description |
|------|-------|-------------|
| Explicit | 0 | Header contains packet length (recommended) |
| Implicit | 1 | No header - `RX_PLDLEN` must be set on receiver! |

### LDRO (Low Data Rate Optimization)

| Value | Description |
|-------|-------------|
| 0 | Off (manual) |
| 1 | On (manual) |
| 2 | **Auto (recommended)** - firmware selects based on SF/BW |

---

## Troubleshooting

### Dongle Not Responding

1. Check baud rate (try 115200 or 230400)
2. Verify **MCU-USB** jumpers are connected on both RX and TX headers
3. Check line ending (must be CR+LF)
4. Reconnect USB cable
5. Try `AT+SYS_RESTART`

### RX Not Receiving Data

1. Verify all RF parameters match between TX and RX
2. Enable RX output: `AT+RF_RX_TO_UART=1`
3. Increase TX power or reduce distance

### Low RSSI / Packet Loss

1. Increase TX power (max 22 dBm)
2. Reduce distance
3. Increase SF (7 → 9 → 12)
4. Use external antenna (requires resoldering 0402 jumper from chip antenna to U.FL connector)

### CRC Errors

1. Change frequency (RF interference)
2. Verify TX/RX parameter match
3. Set LDRO to `2` (auto) on both sides

---

## Technical Specifications

| Component | Specification |
|-----------|---------------|
| **MCU** | STM32L071 (ARM Cortex-M0+) |
| **RF chip** | Semtech SX1262 |
| **Frequency** | 868 MHz or 915 MHz hardware, depending on the board variant. The firmware accepts frequency values from 150 to 960 MHz. The usable RF range depends on the populated RF path and antenna. |
| **TX power** | 0 to +22 dBm |
| **RX sensitivity** | -149.1 dBm (SF12, BW 7.81 kHz) |
| **USB** | Virtual COM port (CP2102) |
| **GPIO** | 8x AUX pins (PWM capable) |
| **Power supply** | 5V from USB |
| **Operating temp.** | -20°C to +70°C |

---

### Status LEDs

| LED | Function |
| --- | --- |
| Red | AT command activity |
| Green | System status |
| Blue | LoRa RX or TX activity |

## Python automation

The [Python example](examples/send_packet.py) requires Python 3.9 or later and sends the five bytes of `Hello` using the dongle's current TX settings. Use an idle dongle and stop periodic transmission before running it. Close any terminal connected to the same port.

```sh
python -m pip install pyserial
python examples/send_packet.py COM3
```

Replace `COM3` with your serial port, such as `/dev/ttyUSB0` on Linux. If you changed the dongle's baud rate, pass it with `--baud`.

The script checks `AT+IDENTIFY` and looks for the firmware's `TX_DONE` capability. It waits for `+TX:DONE` to confirm that the radio finished sending. Check the receiving device separately to confirm delivery.
