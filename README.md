# Ropixon AT LoRa USB Dongle - SX1262 with AT Commands

The original STM32/FreeRTOS build remains at the repository root. The separate
[nRF54L05/Zephyr target](ports/zephyr/README.md) shares the AT parser, command
handlers and RF tasks. Its board wiring and hardware verification status are
documented there; board rev 2 has no AUX pins, so the AUX commands are not available on it.

**Send and receive RAW LoRa packets directly from your PC - no firmware coding required.**

Connect the dongle to USB, open a serial terminal, set your LoRa parameters, and send your first packet using simple AT commands.

**RAW packet access lets you process LoRa data directly on your PC in Python.** Read sensor values, decode your own packet formats, log received data, or automate tests through the serial port - without changing the dongle firmware. The dongle adds no extra protocol headers or encryption to your payload.

- **Test your LoRa devices** - send custom packets and inspect received data with RSSI and SNR.
- **Build your own wireless link** - exchange RAW data in ASCII or HEX format.
- **Check real-world range** - use periodic transmission to compare settings and antenna setups.
- **Control the radio** - adjust frequency, spreading factor, bandwidth, and TX power.
- **Go beyond radio** - control 8 AUX pins, including PWM, through AT commands.

Based on the **Semtech SX1262**, with a USB virtual COM port and an RF design optimized for **868 MHz**.

**[Buy on Tindie](https://www.tindie.com/products/nn_6394/at-lora-usb-dongle/)** · **[Quick Start](#quick-start)** · **[AT Commands](#at-commands-reference)** · **[Python Example](#appendix-python-automation)**

![AT LoRa Dongle Hardware](HW_image.png)
*AT LoRa Dongle - hardware overview*

**Status LEDs**

The dongle has 3 LEDs serving these functions:

| LED | Function |
|-----|----------|
| 🔴 RED | Reception of new AT commands |
| 🟢 GREEN | System LED - indicates proper operation |
| 🔵 BLUE | Reception or transmission of LoRa data |


### Main Features

| Feature | Specification |
|---------|---------------|
| **RF LoRa Chip** | SX1262 LoRa transceiver from Semtech ([Datasheet](https://www.semtech.com/products/wireless-rf/lora-connect/sx1262)) |
| **Interface** | USB (Virtual COM port) |
| **Control** | AT commands via serial line |
| **Baud rates** | 9600, 19200, 38400, 57600, 115200, **230400** (default) |
| **Frequency** | 150 MHz - 960 MHz (optimized for 868 MHz band) |
| **TX power** | 0 to +22 dBm |
| **Spreading Factor** | SF5 to SF12 |
| **Bandwidths** | 7.81 kHz to 500 kHz |
| **Modulation** | LoRa; GFSK too on board rev 2 (nRF54L05), see [GFSK in the manual](AT_LORA_DONGLE_MANUAL_EN.md#gfsk-modulation-board-rev-2-only) |

> **Note:** RF path is optimized for 868 MHz band (EU: 863-870 MHz, USA: 915 MHz). The further from the operating band, the less power can be transmitted/received.


### AUX Pins

The dongle has 8 auxiliary pins that can be manually controlled or run PWM modulation:

```
AT+AUX_PULSE=<pin:1-8>,<freq_hz>,<duty%:0-100>
```

Pins 7-8 (aux7/aux8) are driven by a dedicated hardware PWM timer and support frequencies from 1 Hz up to 320 kHz. Pins 1-6 are driven by a FreeRTOS software timer, limited to 1-500 Hz; requested duty cycles are rounded to the nearest value representable in whole RTOS ticks (a `WARN: duty rounded to X%` response is sent when rounding occurs).

---

## Quick Start

**1.** Install driver according to your system: [Download drivers](https://www.silabs.com/interface/usb-bridges/classic/device.cp2102?tab=softwareandtools)

**2.** Connect **AT dongle** to USB and set desired LoRa parameter configuration (or leave defaults)

**3.** Send data via AT commands:
   - ASCII: `AT+RF_TX_TXT=Hello, this is AT LoRa dongle Ropixon!`
   - HEX: `AT+RF_TX_HEX=48656C6C6F2C2074686973206973204154204C6F526120646F6E676C6520526F7069786F6E21`

**4.** Reception is activated automatically - output format can be selected using `AT+RF_RX_FORMAT=HEX` or `AT+RF_RX_FORMAT=ASCII`

---

## Use Cases

- **Testing and development** of LoRa applications
- **Point-to-Point communication** over long distances
- **Range tests** - measuring LoRa connection range
- **Sensor networks** - collecting data from remote sensors
- **RF testing** - testing RF parameters, CW transmission
- **Packet reception** - capturing LoRa packets with matching radio settings

---

## Serial Connection

| Parameter | Value |
|-----------|-------|
| Baud rate | 230400 (default) |
| Data bits | 8 |
| Parity | None |
| Stop bits | 1 |
| Flow control | None |
| Line ending | CR+LF (`\r\n`) |

### Communication Test

Send `AT` or `AT+HELP` - dongle will respond with a list of all available commands.

Send `AT+IDENTIFY` - dongle will respond with device identification:
```
Ropixon AT-USB LoRa Dongle, FW: v1.1.0, HW: <freq_band> <osc_type> v1.0, Build: <date> <time>, UID: xxxxxxxxxxxxxxxxxxxxxxxx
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
| `AT+LR_TX_SYNCWORD` | Sync word | 0x0000-0xFFFF | `AT+LR_TX_SYNCWORD=0x3444` |
| `AT+LR_TX_CRC` | CRC enable/disable | 0=off, 1=on | `AT+LR_TX_CRC=1` |
| `AT+LR_TX_IQ` | IQ inversion | 0=off, 1=on | `AT+LR_TX_IQ=0` |
| `AT+LR_TX_HEADERMODE` | Header mode | 0=explicit, 1=implicit | `AT+LR_TX_HEADERMODE=0` |
| `AT+LR_TX_LDRO` | Low Data Rate Opt. | 0=off, 1=on, 2=auto | `AT+LR_TX_LDRO=2` |

### LoRa RX Parameters

Same parameters as TX, replace `TX` with `RX` in command names:
`AT+LR_RX_FREQ`, `AT+LR_RX_SF`, `AT+LR_RX_BW`, etc.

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
| Result | > 10 km (open space) | Fastest data rate |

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
| **Frequency** | 150 MHz - 960 MHz |
| **TX power** | 0 to +22 dBm |
| **RX sensitivity** | -149.1 dBm (SF12, BW 7.81 kHz) |
| **USB** | Virtual COM port (CP2102) |
| **GPIO** | 8x AUX pins (PWM capable) |
| **Power supply** | 5V from USB |
| **Operating temp.** | -20°C to +70°C |

---

## Appendix: Python Automation

Example script using `pyserial` for automated testing:

```python
#!/usr/bin/env python3
import serial
import time

# Configuration
PORT = "COM3"           # Windows: COM3, Linux: /dev/ttyUSB0
BAUD = 230400
FREQ = 869525000
DATA_HEX = "48656C6C6F" # "Hello"

def send_AT(ser, cmd, timeout=2.0):
    """Send AT command and wait for response."""
    ser.reset_input_buffer()
    ser.write((cmd + "\r\n").encode())

    t0, resp = time.time(), ""
    while time.time() - t0 < timeout:
        if ser.in_waiting:
            resp += ser.read(ser.in_waiting).decode(errors="ignore")
            if "OK" in resp or "ERROR" in resp:
                break
        time.sleep(0.01)
    return resp.strip()

# Main
ser = serial.Serial(PORT, BAUD, timeout=1)
time.sleep(0.5)

# Verify device
resp = send_AT(ser, "AT+IDENTIFY")
if "Ropixon AT-USB LoRa_Dongle" not in resp:
    print(f"Unknown device: {resp}")
    ser.close()
    exit(1)

print(resp)

# Configure and send
send_AT(ser, f"AT+LR_TX_SET=SF:7,BW:7,CR:45,Freq:{FREQ},IQInv:0,HeaderMode:0,CRC:1,Preamble:8,LDRO:2,Power:22")

for i in range(5):
    resp = send_AT(ser, f"AT+RF_TX_HEX={DATA_HEX}", timeout=3.0)
    print(f"Packet {i+1}: {'OK' if 'OK' in resp else 'FAIL'}")
    time.sleep(1.0)

ser.close()
```

[![I sell on Tindie](https://d2ss6ovg47m0r5.cloudfront.net/badges/tindie-smalls.png)](https://www.tindie.com/products/nn_6394/at-lora-usb-dongle/)

---

**© 2024-2026 Ropixon - AT LoRa Dongle**
