# tests

Tests run on the host, without a board (Unity framework). One `test_*` folder per suite.

```sh
cd firmware
pio test -e native
```

For now: a single test that checks the toolchain.
