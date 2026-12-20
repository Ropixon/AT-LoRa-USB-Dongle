This native C regression executable links the production `AT_cmd.c` and the
production `portZephyr.h`. Small stubs replace UART output, reset, UID, the
factory-reset result, and the parser's semaphore. No Zephyr SDK or board is
needed; use a native GCC or Clang compiler.

From the firmware root:

```sh
cmake -S ports/zephyr/tests/at -B build/at-contract -G Ninja
cmake --build build/at-contract
ctest --test-dir build/at-contract --output-on-failure
```

The contract covers exact CAPS/error/reset bytes, CRLF, UID width, command
boundaries and case, parameter forwarding, a maximum-size RF HEX request,
busy/no-handler errors, and the legacy AT/help behavior. It checks context
copying and receive-buffer clearing as well.

This test does not exercise GSC parameter validation, asynchronous RF response
formatting, UART/DMA timing, NVS durability, or a physical device. A successful
cross-compilation alone is not a successful execution of this test.
