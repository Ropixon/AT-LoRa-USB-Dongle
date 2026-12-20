# RTOS adapter tests

The tests compile the production `src/rtos.c` against the real Zephyr kernel.
They exercise FIFO/copy/full/timeout queue behavior, calls from real interrupt
context, binary semaphore saturation, mutex ownership, one-shot timers,
callback rearming, timer command ordering, delayed command timing, and the
20-command service queue. There is no host emulation of the Zephyr API.

From the firmware repository root, with the Zephyr/NCS environment active:

```sh
west build -b qemu_cortex_m3 ports/zephyr/tests/rtos -d build/zephyr-rtos-tests
west build -d build/zephyr-rtos-tests -t run
```

The second command requires `qemu-system-arm` from the Zephyr SDK host tools
or an equivalent QEMU installation. On a supported Linux host, `native_sim`
may replace `qemu_cortex_m3`. To let Twister build and run the test:

```sh
west twister -T ports/zephyr/tests/rtos -p qemu_cortex_m3 --inline-logs
```

These tests do not access the dongle, flash memory, UART, SPI or SX1262.
