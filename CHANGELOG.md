# Changelog

All notable changes to this firmware are documented here.
Format based on [Keep a Changelog](https://keepachangelog.com/), versions follow [SemVer](https://semver.org/) and match the value returned by `AT+IDENTIFY` (`FW_VERSION_MAJOR.MINOR.PATCH` in `Modules/ATInterface/AT_cmd.h`).

## [Unreleased]
### Added
- GFSK on board rev 2 (nRF54L05). `AT+RF_TX_MODEM` / `AT+RF_RX_MODEM` select `LORA` or `GFSK` separately for TX and RX; after each transmission the radio returns to the RX modem. `AT+FSK_TX_SET` / `AT+FSK_RX_SET` set bit rate, deviation, RX bandwidth, shaping, preamble, sync word (up to 64 bits), CRC (length, polynomial, seed, inversion), whitening, fixed or variable length and address filtering, with the same checking and single reply as `AT+LR_*_SET`. GFSK `+RX:` lines carry no SNR. `AT+RF_CAD` and `AT+RF_TX_LBT` answer `ERROR` with the GFSK TX modem. `AT+CAPS` adds `GFSK`. LoRa and GFSK settings and both modems are stored separately; the defaults keep LoRa in both directions. The STM32 firmware is unchanged.
- On board rev 2, `AT` shows the modem state and a short overview instead of the full command list; `AT+HELP` still lists everything and `AT+HELP=BASIC|LORA|GFSK|RF` lists one section.
- Separate `ports/zephyr` firmware target and Ropixon board definition for nRF54L05, retaining the STM32 CMake targets. The AT parser, command handlers, task state machines and portable Semtech driver are shared.
- The Zephyr target accepts the same four `HW_VARIANT` values and default (`915_TCXO`) as STM32: `868_XTAL`, `868_TCXO`, `915_XTAL`, `915_TCXO`. Board overlays select the default frequency and oscillator. The new-board TCXO variants use 1.8 V per the DRF1262T Rev. 1.20 datasheet; existing STM32 variants are unchanged.
- Native Zephyr UART, SPI/GPIO, queue, synchronization and serialized timer adapters; persistent configuration in an atomic NVS record in a dedicated 16 KiB RRAM partition. Diagnostics use UART30 separately from AT UART20.
- On board rev 2 (nRF54L05), which has no green heartbeat LED, the blue LED blinks three times after start-up once the radio is initialized.
- `AT+LR_TX_SET` and `AT+LR_RX_SET` accept `SyncWord`; `AT+LR_RX_SET` also accepts `PayloadLen`.
- `AT+RF_TX_PERIOD_STATUS?` answers `<active 0/1>,<period_ms>` instead of `TODO`.
- On nRF54L05, a stored configuration that cannot be read no longer stops the start: the dongle runs on defaults without overwriting the record, answers queries, and refuses other changes and transmissions with `ERROR: Stored configuration unreadable, use AT+FACTORY_RST` until `AT+FACTORY_RST`. If the storage itself cannot be mounted, `AT+FACTORY_RST` fails as well and the dongle stays read-only.
### Changed
- On nRF54L05 the stored configuration moves to record version 2 (modems and GFSK settings added). A version 1 record is converted at start-up and keeps all its values. Firmware without GFSK cannot read version 2 and runs read-only on defaults until `AT+FACTORY_RST`.
- `AT+LR_TX_SET` / `AT+LR_RX_SET` check all values before changing anything, reject empty items, and answer one `OK` or one `ERROR: ...` line. Previously every parameter answered `OK` and values set before an error were kept. Any subset of parameters may be given and RX is reconfigured once. nRF54L05 stores the command in one NVS write; STM32 writes only the changed EEPROM words, one by one. `AT+LR_RX_SET?` no longer lists `POWER`. `rf_range_test.py` accepts both reply styles and reads the settings back to confirm them.
- Every accepted packet ends with exactly one `+TX:DONE` or `+TX:BUSY`. A packet requested while the previous one is still being transmitted answers `+TX:BUSY` instead of cutting the previous transmission short. `+TX:BUSY` also ends a packet interrupted by `AT+RF_TX_CW`, radio on/off or a radio fault, and a packet requested while the radio does not work (previously only `+RADIO:ERROR`). An RX setting changed during a transmission takes effect after its `+TX:DONE`. A second `AT+RF_CAD` ends the pending one with `+CAD:ERROR`.
- `+RADIO:ERROR` reports the radio state. After a failed radio operation, including an SPI error on STM32 (previously an immediate MCU reset), or a missing `TX_DONE` (time on air + 10 % + 500 ms), the dongle resets and initializes the radio again (up to three attempts) and returns to RX. If that fails and the radio has received since start-up, the MCU restarts; if the radio could not be initialized at start-up, the dongle stays available over AT without retrying or restarting in a loop. A failed RX restart after a setting change answers `ERROR: RF task busy, setting stored but RX not reconfigured` instead of `OK`; `AT+RF_RX_TO_UART` stores the value only after the radio applied it; `AT+RF_TX_SAVED_REPEAT=1` answers an error when the timer cannot be started. Previously the firmware could stop in an endless loop or the host waited for `+TX:DONE` forever.
- `AT+RF_TX_LBT` keeps `max_ms`: a delayed backoff no longer starts a CAD that would end after it, and with `force=0` a packet is not sent once the CAD finished after `max_ms`.
- `AT+RF_TX_SAVED` works without `=1`, as documented, and answers `ERROR: No packet saved` when no packet is stored.
- The saved packet length and data are stored together. On nRF54L05 they share one NVS record; on STM32 the length is cleared first and written last after every byte was verified, and a failed write answers `ERROR: Packet not saved`.
- The watchdog heartbeat runs every second and a lost queue message only skips one cycle instead of causing a reset.
- On nRF54L05: VREGMAIN switches to DC/DC after start (L1 is fitted). LFRC calibration is off because it needs the 32 MHz crystal, which is not fitted, and nothing starts HFXO. AT replies are sent by DMA from a 4 KiB ring, so long output such as `AT+HELP` no longer blocks other tasks. A reply, including one written in several parts such as `AT+IDENTIFY` or `AT+LR_TX_SET?`, is queued whole or not at all: one that cannot be queued within 1 s is dropped completely, never cut short. DMA transfers are at most 256 B. Before a restart the dongle waits until the queued replies, including the running transfer, are sent at the current baud rate. The green heartbeat LED timer is not built for board rev 2.
### Fixed
- `+TX:DONE` is sent only after the radio reports `TX_DONE`; a late RX event no longer confirms a transmission early.
- Received packets of 254 and 255 bytes are delivered (the RX limit was 253 B).
- The time-on-air calculation no longer overflows with SF12 and long preambles (64-bit arithmetic), so the TX timeout is not cut short.
- In the configuration-unreadable mode, transmit commands are refused even when their data start with `?`.
- HEX data with non-hex characters (`AT+RF_TX_HEX`, `AT+RF_TX_LBT`, `AT+RF_SAVE_PACKET`, sync words) is rejected instead of being decoded as zeros.
- A failed `AT+RF_TX_LBT` answers one `ERROR` line instead of two; a full RF queue or missing memory answers `ERROR: RF task busy` instead of stopping the firmware.
- On nRF54L05, a command longer than one 256-byte DMA buffer is no longer executed in part when the serial worker sees a pause between DMA events; an idle line is recognized only after a quiet period scaled to the baud rate. Lines received completely before a receive error are still executed; several errors are tracked separately, and a line damaged by any of them is dropped up to its CR/LF or a quiet line. Data that the driver reports after a line error (framing error, overrun) is dropped, so a damaged command is never executed.
- On nRF54L05, a radio interrupt whose queue message was lost is still handled, because the RF task also checks the DIO1 level.
- On nRF54L05, command parsing runs in a serial worker instead of an ISR; identity retains the host-required 24 hexadecimal UID characters by extending the Nordic 64-bit identifier with zeroes. Board rev 2 has no AUX pins wired, so `AT+AUX`, `AT+AUX_PULSE` and `AT+AUX_PULSE_STOP` are not built for it: they answer `ERROR - Unknown command`, are missing from `AT+HELP`, and the `AUX`/`AUX_PWM_HW` capabilities are omitted. See [port status and verification](ports/zephyr/README.md) for wiring assumptions and pending hardware checks.

## [1.4.0] - 2026-11-07
### Added
- `AT+RF_TX_LBT=<max_ms>,<force>,<HEX data>` - transmit after a CAD channel check. While the channel is busy the dongle stays in RX and retries after a random backoff, for at most `max_ms`. After that the packet is sent anyway (`force=1`) or discarded (`force=0`). New `AT+CAPS` token `TX_LBT`.
- `AT+RF_CAD` - channel check only: one CAD with the TX settings, nothing is transmitted. Result arrives asynchronously as `+CAD:FREE`, `+CAD:BUSY` or `+CAD:ERROR`. New `AT+CAPS` token `CAD`.
- `+TX:BUSY` asynchronous notification - an `AT+RF_TX_LBT` packet was discarded because the channel stayed busy, or the pending transmission was cancelled by another radio command.

### Fixed
- Commands documented without parameters (`AT+RF_GET_TSYM`, `AT+RF_CAD`) are accepted without `=`; before, `AT+RF_GET_TSYM` returned `ERROR - Missing parameters`.

## [1.3.0] - 2026-10-22
### Added
- `+RX:` notification now includes packet SNR: `+RX:<len>,<data>,RSSI:<rssi>,SNR:<snr>` (SNR in dB). New `AT+CAPS` token `RX_SNR`.
- `+RADIO:ERROR` asynchronous notification - LoRa radio failed to initialize, or TX was requested while the radio is not working. New `AT+CAPS` token `RADIO_ERR`.
### Changed
- Radio init failure no longer resets the dongle - it is reported as `+RADIO:ERROR`, the AT interface keeps running.
- SX1262 BUSY pin wait now has a 100 ms timeout, so an unresponsive radio can no longer hang the RF task.

## [1.2.0] - 2026-10-06
### Added
- `AT+CAPS` command - returns firmware capabilities as one line: `+CAPS:HOST_V1,TX_DONE,...` (`HOST_V1` is required by the Python host driver).
- `+TX:DONE` asynchronous notification after every completed RF transmission.
- `AT+HELP` now lists asynchronous notifications (`+RX:`, `+TX:DONE`).
### Fixed
- Numeric query responses (e.g. `AT+LR_TX_FREQ?`, `AT+LR_TX_SF?`, `AT+RF_TX_NVM_PERIOD?`) are now terminated with `\r\n` like all other responses.

## [1.1.0] - 2026-08-06
### Changed
- AUX pin PWM: `aux7` (PA3/TIM21_CH2) and `aux8` (PA2/TIM2_CH3) are now driven by true hardware PWM timers instead of FreeRTOS software timers; the remaining AUX pins keep using software timers.
- `AUX_StartPWM()` now takes a frequency in Hz (`freq_hz`) instead of a period in ms.
- Added `AUX_IsHwPwmPin()` to query whether a given AUX index is HW- or SW-driven.
- Added `AUX_SwPwm_RoundDuty()` to report the nearest achievable duty cycle on the software-timer engine (limited to whole RTOS ticks), since HW PWM pins have no such rounding.
- Added separate min/max frequency bounds for the HW and SW PWM engines (`AUX_PWM_{SW,HW}_{MIN,MAX}_FREQ_HZ`), used both for `AT+AUX_PULSE` argument validation and its help text.

## [1.0.1]
### Fixed
- `AT+RF_RX_TO_UART` query handling.
- HDR error now checked correctly.

## [1.0.0] - Release
- Initial tagged release (`ReleaseV_1_0_0`).
