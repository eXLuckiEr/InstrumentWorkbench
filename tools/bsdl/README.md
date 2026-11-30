# BSDL files for the manual JTAG test

The files are not kept in the repository (vendor files). `tools/jtagcore_test.cpp` is a manual test and is not run in CI.
Put the files here and run it from the repo root:

    g++ -std=c++17 -Wall -Wextra -Iplugins/device/jtag tools/jtagcore_test.cpp -o /tmp/jtagt && /tmp/jtagt

Required (exact names):

| File | Device | Where to get it |
|---|---|---|
| `XC7Z020_CLG484.bsdl` | Xilinx Zynq-7000 XC7Z020, CLG484 | AMD/Xilinx, BSDL files of the Zynq-7000 family |
| `CYCLONE_V_5CSEMA5F31.bsdl` | Intel Cyclone V SoC 5CSEMA5F31 | Intel, BSDL models of Cyclone V |
| `LCMXO3LF_9400C_XXBG256.bsdl` | Lattice MachXO3LF-9400C, BG256 | Lattice, MachXO3 BSDL files |

Optional (the part of the test that uses them is skipped when they are absent):

| File | Device |
|---|---|
| `CYCLONE_V_5CSEMA5F31_HPS.bsdl` | ARM debug port of the Cyclone V HPS (the application has a built-in one) |
| `gw2ar_18_qn88.bsdl` | Gowin GW2AR-18, QN88 (Tang Nano 20K) |

`blaster_6810.hex` (USB-Blaster II firmware) is not needed by the test: it uses a synthetic hex.
`*.bsdl`, `*.bsd` and `*.hex` in this folder are ignored by git; this README is tracked.
