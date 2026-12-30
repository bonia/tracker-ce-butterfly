# Tests

Tests of the firmware sources that run on a PC. They need Linux or WSL with `g++` and `make`.

```
make test              # from the repository folder: all tests
make -C tests effects  # only one of them
make -C tests CORE=/other/version/core  # tests of the sources of another version
```

Each `test_*.cpp` is a program of its own, built from the real sources listed in the `Makefile`
and from replacements for the hardware in `support/`: an SD card in memory (`fake_fs.h`), a clock
(`fake_platform.h`) and empty memory for the big global objects (`blank_globals.c`).
The address and undefined behaviour sanitizers are on, so an access out of range fails the test.

What only shows on the device is not covered: display, buttons, real audio timing, USB and MIDI.

To add a test, write `test_name.cpp`, add `name` to `TESTS` and its sources as `SRC_name`.
