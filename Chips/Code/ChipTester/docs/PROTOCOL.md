# CHIPS-CTRL 2.1 serial protocol

> DAC levels are limited to **0–1800 mV** (the chip's 1.8 V maximum). The firmware replies
> `ERR BAD_MV` above that (since 2.1), and the host app refuses them before sending.

ST-LINK virtual COM port, 115200 8N1. One command per line (LF or CR), case-insensitive,
up to 95 characters. Every command gets exactly one reply line: `OK ...` or `ERR <reason>`.
The firmware sends `READY` once after reset. Received bytes are buffered by an interrupt, so
commands sent during a long `EOM` window are not lost.

`<pi>` = `1` / `E` / `EARLY` or `2` / `L` / `LATE`.  `<dac>` = `A` / `HI` / `HIGH` or `B` / `LO` / `LOW`.

| Command | Reply | Notes |
|---|---|---|
| `ID` | `OK CHIPS-CTRL 2.1` | |
| `STATUS` | `OK PI1=<pos> PI2=<pos> DACA=<mV> DACB=<mV> EARLY=<0\|1> LATE=<0\|1> WH=<ns> WL=<ns>` | EARLY/LATE are instantaneous input levels; WH/WL are the pulse width |
| `DAC <dac> <mV>` | `OK <code>` | **0–1800 mV** (2.0 allowed up to 3300). code = mV × 4095 / 3300. The output buffer is inaccurate below about 200 mV |
| `UP <pi> [n]` | `OK PI<x>=<pos>` | n SHIFT-up pulses (1–8, default 1). Stops at 7 |
| `DN <pi> [n]` | `OK PI<x>=<pos>` | n SHIFT-down pulses. Stops at 0 |
| `GOTO <pi> <pos>` | `OK PI<x>=<pos>` | **new**: steps to 0–7 |
| `RST [pi]` | `OK` | 8 DN pulses, position 0. Resets both PIs if pi is omitted |
| `EOM [ms]` | `OK <early_errors> <late_errors> <window_us>` | Counts both inputs for 1–60000 ms (default 100). errors = 16 × edges |
| `LVL` | `OK <early> <late>` | Instantaneous input levels |
| `PIN <UP1\|DN1\|UP2\|DN2> <0\|1>` | `OK` | Holds a SHIFT pin. Position is not tracked |
| `WIDTH <high_ns> [low_ns]` | `OK <high> <low>` | Pulse width 100 ns – 1 ms, default 500/500 |
| `WIDTH?` | `OK <high> <low>` | |
| `DEFAULTS` | `OK` | **new**: power-up state (pins low, width 500 ns, both PIs reset, DAC 1600/200) |
| `HELP` | `OK <command list>` | |

Errors: `ERR UNKNOWN`, `ERR USAGE <syntax>`, `ERR BAD_PI`, `ERR BAD_COUNT`, `ERR BAD_POS`,
`ERR BAD_MV`, `ERR BAD_MS`, `ERR BAD_WIDTH`, `ERR LINE_TOO_LONG`.
Numbers must be plain decimal: `DAC A 12x` is now rejected instead of being read as 12.

## Changes in 2.1

- DAC levels are limited to 1800 mV (`DAC_MAX_MV` in `board.h`). Above that the firmware replies `ERR BAD_MV`.

## Changes from 1.1 (2.0)

- `SWEEP` has been removed from the firmware. Sweeps are now recipes in the host app (see
  *DAC comparator sweep*), which can also sweep PIs, nest sweeps, and save CSV.
- Added `GOTO`, `DEFAULTS`, and `WH`/`WL` in `STATUS`.
- Arguments are parsed strictly, and receive is interrupt-driven.
- Pins, timers, pulse timing, the EOM counting method, and power-up behaviour are unchanged.
