# Chip Tester

Firmware and a desktop GUI for testing the chip with a **NUCLEO-L152RE** board.

The NUCLEO does the hardware work:
- sets the two comparator DAC levels
- steps the Early and Late phase interpolators (PIs) with a SHIFT pulse and a DIR level each
- counts Early and Late errors

A Python app on your computer controls it through a browser page. It has a manual control
panel and a **Test Builder** that lets you define full test sequences (sweeps, eye scans,
repeatability runs) without writing code. Results are saved as CSV.

This guide goes from a fresh `git clone` to running your first test.

---

## Contents

1. [What you need](#1-what-you-need)
2. [Get the code](#2-get-the-code)
3. [Wire the board](#3-wire-the-board)
4. [Flash the firmware](#4-flash-the-firmware)
5. [Install and start the app](#5-install-and-start-the-app)
6. [Check the setup (bring-up)](#6-check-the-setup-bring-up)
7. [Manual control](#7-manual-control)
8. [Setting up tests](#8-setting-up-tests)
9. [Results](#9-results)
10. [Command line and Python scripting](#10-command-line-and-python-scripting)
11. [Troubleshooting](#11-troubleshooting)
12. [Project layout](#12-project-layout)

---

## 1. What you need

**Hardware**
- NUCLEO-L152RE board
- A USB cable **that carries data**. Many cables are charge-only and the board will not show up.
- Jumper wires to the chip board, plus a shared ground

**Software**

| Tool | Used for | How to get it |
|---|---|---|
| Git | getting the code | https://git-scm.com |
| Python 3.9 or newer | the GUI and test runner | https://www.python.org (on macOS, `brew install python` also works) |
| PlatformIO | building and flashing the firmware | Option A: VS Code with the **PlatformIO IDE** extension. Option B: `python3 -m pip install platformio`, used from a terminal |

The ST-LINK programmer is built into the NUCLEO. On Windows you may also need ST's
**ST-LINK USB driver** (STSW-LINK009). macOS and Linux need no driver.

> On Windows, type `python` and `pio` wherever this guide says `python3` and
> `~/.platformio/penv/bin/pio`.

---

## 2. Get the code

```bash
git clone <repo-url>
```

```bash
cd Senior-Design-Repo/Chips/Code/ChipTester
```

All later commands are run from this `ChipTester` folder unless noted.

---

## 3. Wire the board

Use the NUCLEO's Arduino-style header names. All signals are 3.3 V. Level shifters go on
the chip board.

| Signal | NUCLEO pin | MCU pin | Direction | Function |
|---|---|---|---|---|
| DAC_HI | **A2** | PA4 | out (analog) | Comparator HIGH level. 1600 mV at power-up |
| DAC_LO | **D13** | PA5 | out (analog) | Comparator LOW level. 200 mV at power-up (also drives the green LED) |
| Early PI SHIFT | **D6** | PB10 | out | One step per rising edge |
| Early PI DIR | **D7** | PA8 | out | High = down, low = up |
| Late PI SHIFT | **D8** | PA9 | out | One step per rising edge |
| Late PI DIR | **D9** | PC7 | out | High = down, low = up |
| EARLY_ERR | **A0** | PA0 | in | Early error output. 1 rising edge = 16 errors |
| LATE_ERR | **A1** | PA1 | in | Late error output. 1 rising edge = 16 errors |
| GND | any GND | | | **Must be shared with the chip board** |

**SHIFT and DIR are open-drain.** The NUCLEO only pulls D6–D9 low; it never drives them
high. Wire each one straight to the chip (no level shifter) and add a **1–2.2 kΩ pull-up
from each line to the chip's 1.8 V supply**, so the lines swing 0–1.8 V. Without the
pull-ups the lines never go high and the PIs don't step. To drive 3.3 V push-pull instead,
set `PI_OUTPUT_MODE` to `GPIO_MODE_OUTPUT_PP` in `firmware/include/board.h` and reflash.

USB goes into the **ST-LINK mini-USB connector** at the top of the board (CN1). It also
powers the board. Leave both **CN2** jumpers and **JP5 = U5V** in their factory positions.

**What happens at power-up or reset:**
1. All SHIFT and DIR pins go low and the board waits 10 ms.
2. Each PI gets 8 SHIFT pulses with DIR = down, which puts both at position 0.
3. The DACs are set to 1600 mV (Hi) and 200 mV (Lo).
4. The board prints `READY`.

---

## 4. Flash the firmware

Do this once, and again whenever someone changes the code in `firmware/`. Close any open
serial monitor or debug session first, because only one program can use the board at a time.

### Option A: VS Code

1. **File → Open Folder…** and choose `ChipTester/firmware` (the folder that contains
   `platformio.ini`).
2. Wait for PlatformIO to finish its first-time setup. It downloads the STM32 toolchain,
   which takes a few minutes.
3. In the PlatformIO sidebar, open **nucleo_l152re → General → Upload**.

### Option B: Terminal

```bash
cd firmware
```

```bash
~/.platformio/penv/bin/pio run -t upload
```

Use `pio run -t upload` instead if PlatformIO is on your PATH (for example after
`pip install platformio`).

**Success looks like** `** Verified OK **` and then `[SUCCESS]` at the end. The board resets
and starts running the new firmware.

**Optional quick check:** open a serial monitor:

```bash
~/.platformio/penv/bin/pio device monitor
```

Type `ID` and press Enter. The board should reply `OK CHIPS-CTRL 2.2`. Press **Ctrl+C**
to close the monitor; it has to be closed before the app can connect.

---

## 5. Install and start the app

### First time only

Create a virtual environment and install the one dependency (`pyserial`):

```bash
cd host
```

```bash
python3 -m venv .venv
```

```bash
source .venv/bin/activate
```

```bash
python3 -m pip install -r requirements.txt
```

On Windows, activate with `.venv\Scripts\activate` instead of `source .venv/bin/activate`.

### Every time

```bash
cd host
```

```bash
source .venv/bin/activate
```

```bash
python3 -m chiptester
```

A browser tab opens at **http://localhost:8765**. If only one ST-LINK board is plugged in,
the app connects to it automatically. Otherwise choose the port in the top-right corner
(it is marked `(ST-LINK)`) and click **Connect**. The dot next to "Chip Tester" turns green
once connected.

Leave the terminal window open while you work. Press **Ctrl+C** in it to quit the app.

### No hardware? Use the simulator

```bash
python3 -m chiptester --sim
```

You can also click **Simulator** in the GUI. Everything works against a rough simulated eye,
which is useful for learning the GUI and building tests before you are in the lab. The dot
turns amber in simulator mode. The simulated numbers are not a model of the real chip.

### Useful options

| Option | Effect |
|---|---|
| `--port /dev/cu.usbmodemXXXX` (macOS), `/dev/ttyACM0` (Linux), `COM5` (Windows) | Connect to a specific port |
| `--http-port 9000` | Serve the GUI on a different port |
| `--no-browser` | Don't open a browser tab automatically |

---

## 6. Check the setup (bring-up)

Do this the first time with a new board or new wiring. The chip does not need to be connected.

1. **Board talks:** In the **Control** tab, the top-right badge shows `CHIPS-CTRL 2.2 · <port>`.
2. **DACs:** Set Hi = 1000 and Lo = 500. Measure A2 and D13 to GND with a meter. You should
   read about 1.00 V and 0.50 V. Then click **1600 / 200** to go back to the defaults.
3. **SHIFT pulses:** Put a scope on D6.
   - In **Advanced**, set the pulse width to High 10000 / Low 10000 ns and click **Apply**,
     so the pulses are easy to see.
   - Click **▲ Shift up** under Early PI. You should see one 10 µs pulse on D6 with D7 (DIR) low.
   - Click **▼ Shift down**. You should see D7 go high just before the D6 pulse.
   - Repeat with the Late PI buttons (SHIFT D8, DIR D9).
   - Set the width back to 500 / 500.
4. **Error inputs:** Connect a function generator to A0 (3.3 V square wave, for example 1 kHz).
   Click **Measure** with a 100 ms window. You should get about 100 edges × 16 = **~1,600**
   Early errors. Do the same on A1 for Late.
5. **Restore:** Click **Restore power-up defaults** in **Advanced**.

---

## 7. Manual control

The **Control** tab is for poking at the chip by hand.

| Panel | What it does |
|---|---|
| **Comparator DACs** | Set Hi (A2) and Lo (D13) with the slider or by typing a value and pressing Enter. Shows the window (Hi − Lo) and the common mode. **Limited to 0–1800 mV** (see below). The DAC is not accurate below about 200 mV. |
| **Phase interpolators** | Click a position (0–7) to step straight to it, or use **Shift up / Shift down** for one pulse. **Reset** sends 8 down steps. The board tracks positions by counting the pulses it sends; it can't read them back from the chip. If you suspect pulses were missed, reset. |
| **Error counters** | **Measure** counts Early and Late errors over the chosen window. **Live** measures over and over and charts errors per second. Enter the link's bit rate (in Gb/s) to also see the bit error rate (BER = errors ÷ bits). |
| **Advanced** | SHIFT pulse width; holding a SHIFT pin high for scope checks (reset the PI afterwards); restoring power-up defaults; a firmware console for typing raw commands (see `docs/PROTOCOL.md`). |
| **Activity** | A log of connections, test runs, and warnings. |

**1.8 V limit.** DAC levels can't go above 1800 mV. The firmware enforces this (it replies
`ERR BAD_MV`), and so does the app: GUI controls, test validation, the console, the shell,
and `ChipBoard` scripts. To change the limit, edit `DAC_MAX_MV` in all three places:
`firmware/include/board.h` (then reflash), `host/chiptester/board.py`, and
`host/chiptester/web/app.js`.

---

## 8. Setting up tests

A **test** (also called a *recipe*) is a list of steps that the app runs from top to bottom.
Tests are saved as JSON files in `host/recipes/`. Commit them to git to share them with your team.

### 8.1 Start from a built-in test

Open the **Test Builder** tab. The list on the left shows every file in `host/recipes/`:

| Test | What it does |
|---|---|
| **DAC comparator sweep** | Steps Hi down from 1800 to 900 mV while Lo steps up from 0 to 900 mV, 50 mV at a time, and measures for 100 ms at each step. Replaces the old firmware `SWEEP` command. |
| **PI phase scan** | Resets both PIs, then steps both through positions 0–7 and measures 200 ms at each. |
| **2-D eye scan** | For each comparator window, scans the PIs through 0–7. Plotted as a heat map (PI position × DAC Hi). |
| **PI SHIFT up/down integrity** | Steps the Early PI 0→7→0. Matching counts on the way up and the way down mean no pulses were missed. |
| **Repeatability** | Sets fixed levels, then takes 50 back-to-back measurements to show noise and drift. |

Click a test to load it, change it if you want, and press **▶ Run test**.

### 8.2 Build your own

1. Click **+ New**. Give the test a **Name**, and optionally a description.
2. Optional settings:
   - **Bit rate (Gb/s):** adds BER columns to the results.
   - **Restore settings afterwards** (on by default): puts the DACs, PI positions, and pulse
     width back to what they were before the run.
3. Add steps with the **+ add** buttons. Each step has its own fields:

   | Step | Fields | What it does |
   |---|---|---|
   | **Sweep** | mode, settle ms, axes | Repeats the steps inside it at every point (see 8.3) |
   | **Measure errors** | window ms, repeat, label | Counts Early and Late errors. **Every measurement becomes one row of results**, so a test needs at least one. |
   | **Set DAC levels** | Hi mV, Lo mV | Leave a field blank to keep that level unchanged |
   | **PI go to** | PI, position | Steps the chosen PI to position 0–7 |
   | **PI step** | PI, steps | Steps by the given amount; negative steps go down |
   | **Reset PI** | early, late, or both | Sends 8 down steps, setting the position to 0 |
   | **Wait** | ms | Pauses, for example to let the chip settle |
   | **Pulse width** | high ns, low ns | Width of the SHIFT pulses |
   | **Restore defaults** | none | Returns to the power-up state |
   | **Log message** | text | Writes a note to the run log |

4. Use **↑ ↓** to reorder steps, **⧉** to duplicate one, and **✕** to delete one.
5. Watch the bar at the bottom. It shows either problems to fix (for example
   `step 1 axis 1: must be 0..3300 mV`) or
   `✓ Ready · N measurements · about T s`.
6. Click **Save** (or **Save as…**) to write the test to `host/recipes/<name>.json`, then
   **▶ Run test**.

### 8.3 Sweeps

A sweep has one or more **axes**. Each axis changes one variable:

| Variable | Changes |
|---|---|
| DAC Hi (mV) | comparator high level |
| DAC Lo (mV) | comparator low level |
| Early PI | Early PI position (0–7) |
| Late PI | Late PI position (0–7) |
| Trial # | nothing; just a counter for repeated measurements |

You give each axis its values in one of two ways:
- **range:** *from*, *to*, and *step*. Both ends are included. The sweep can count up or
  down, for example 1800 → 900 in steps of 50.
- **list:** values separated by commas, for example `0, 2, 4, 6`.

**Mode** decides how multiple axes combine:

- **grid** tries every combination, and the first axis is the outer loop.
  Example: Early PI 0–7 combined with DAC Hi 900–1700 in steps of 100 gives 8 × 9 = 72 points.
- **zip** moves all axes together, one point at a time. If one axis runs out of values
  first, it stays at its last value. Example: Hi 1800→900 together with Lo 0→900 makes the
  comparator window close symmetrically.

**Settle ms** is a pause after setting each point, before the steps inside run.

You can put a sweep inside another sweep. That's how the 2-D eye scan works: the outer sweep
moves the DACs, and an inner sweep scans the PIs and measures.

### 8.4 Example: an Early-PI eye at three thresholds

The goal is a heat map of Early errors versus PI position and DAC Hi.

1. **+ New**, then name it "Early eye, 3 thresholds".
2. Add **Reset PI** and set it to `both`.
3. Add a **Sweep**:
   - Mode `grid`, settle 5.
   - Change its default axis to **DAC Hi**, range from 1300 to 1100, step 100.
   - Click **+ axis** and set the new axis to **Early PI**, range from 0 to 7, step 1.
   - Inside the sweep (under "at each point"), keep the **Measure errors** step and set the
     window to 200 ms.
4. The bottom bar should read `✓ Ready · 24 measurements`. Click **Save**, then **▶ Run test**.

The Results tab will show a heat map with Early PI on X and DAC Hi on Y.

### 8.5 Editing tests as JSON

Click **Edit JSON** in the Test Builder to edit the raw file, or edit
`host/recipes/*.json` in any text editor. The format:

```json
{
  "name": "Early eye, 3 thresholds",
  "description": "optional notes",
  "bit_rate_hz": 1000000000,
  "restore": true,
  "steps": [
    { "type": "pi_reset", "pi": "both" },
    { "type": "sweep", "mode": "grid", "settle_ms": 5,
      "axes": [
        { "var": "dac_hi",   "start": 1300, "stop": 1100, "step": 100 },
        { "var": "pi_early", "values": [0, 1, 2, 3, 4, 5, 6, 7] }
      ],
      "body": [ { "type": "measure", "ms": 200, "repeat": 1 } ]
    }
  ],
  "plot": { "kind": "heatmap", "x": "pi_early", "y": "dac_hi", "z": "early_errors" }
}
```

- **Step types:** `defaults`, `set_dac` (`hi`, `lo`), `pi_reset` (`pi`), `pi_goto` (`pi`, `pos`),
  `pi_step` (`pi`, `n`), `width` (`high_ns`, `low_ns`), `wait` (`ms`),
  `measure` (`ms`, `repeat`, `label`), `log` (`text`), and
  `sweep` (`mode`, `settle_ms`, `axes`, `body`).
- **`pi`** can be `early`, `late`, or (for `pi_reset` only) `both`.
- **Axis `var`** is one of `dac_hi`, `dac_lo`, `pi_early`, `pi_late`, `trial`.
- **`plot`** is optional. It only sets the starting plot in the Results tab. Without it, the
  app chooses a heat map for 2-D scans and a line plot otherwise.

The full reference is the docstring at the top of `host/chiptester/recipes.py`.

---

## 9. Results

The **Results** tab opens automatically when a test starts.

- **Progress bar and Abort.** Aborting stops after the current measurement and still
  restores your settings.
- **Plot:** choose a line plot or a heat map.
  - X axis: any column.
  - Line plot: Y is any set of columns.
  - Heat map: Y is any column and the color is errors, rate, or BER.
  - **Log scale** helps when error counts span several orders of magnitude.
  - Hover over the plot to read exact values.
- **Data table:** every measurement, as it arrives.
- **Saved results:** every past run. Click one to plot it again.

Every run writes two files to `host/results/`. This folder is not in git, so copy anything
you want to keep.
- `YYYYMMDD_HHMMSS_<name>.csv`: written row by row, so an aborted or crashed run keeps its data.
- `YYYYMMDD_HHMMSS_<name>.json`: the exact test that ran, the firmware version, the port,
  start and finish times, and the final status.

**CSV columns:**

| Column | Meaning |
|---|---|
| `index`, `t_s` | row number; seconds since the run started |
| `label`, `repeat`, `trial` | from the measure step and sweep |
| `dac_hi`, `dac_lo`, `dac_window`, `dac_cm` | comparator levels, window (Hi − Lo), and common mode, in mV |
| `pi_early`, `pi_late` | PI positions |
| `window_us` | actual counting window in µs |
| `early_errors`, `late_errors` | 16 × counted edges. Each count is ±15 because the chip's ÷16 divider is not reset between windows |
| `early_rate`, `late_rate` | errors per second |
| `early_ber`, `late_ber` | errors ÷ (bit rate × window); empty if no bit rate was set |

---

## 10. Command line and Python scripting

These commands run from `host/` with the virtual environment active.

**Run a saved test without the GUI:**

```bash
python3 -m chiptester run recipes/03_eye_scan_2d.json
```

Add `--sim` to use the simulator, `--port <port>` to pick a board, or `--out <folder>` to
save somewhere else. Press Ctrl+C to abort.

**Type firmware commands directly** (see `docs/PROTOCOL.md`):

```bash
python3 -m chiptester shell
```

**From Python** (a notebook or your own script):

```python
from chiptester.board import ChipBoard

b = ChipBoard.open()               # auto-detects the ST-LINK; ChipBoard.open(sim=True) for the simulator
b.set_dac(hi=1200, lo=600)
b.pi_reset()                       # both PIs to 0
b.pi_goto("early", 4)
m = b.measure(500)                 # 500 ms window
print(m.early_errors, m.late_errors, m.early_rate, m.ber(1e9))
b.close()
```

---

## 11. Troubleshooting

| Symptom | Fix |
|---|---|
| Upload fails with `Error: open failed` / `OpenOCD init failed` | The computer can't see the ST-LINK. Check the cable is a **data** cable plugged into the ST-LINK connector (CN1) and that the COM LED is lit. Try a different USB port, avoiding hubs. On macOS, `ls /dev/cu.usbmodem*` should list the board. Also stop any VS Code debug session (Shift+F5). On Windows, install the ST-LINK driver. |
| Upload fails with `libusb … access denied` (Linux) | Install the PlatformIO udev rules (https://docs.platformio.org/en/latest/core/installation/udev-rules.html), then unplug and replug the board. |
| App says "No ST-LINK serial port found" | Same causes as above. You can also click ↻ and pick the port by hand. |
| "Could not open …: Resource busy" | Another program has the port: a PlatformIO serial monitor, another copy of the app, or a terminal program. Close it. |
| "Firmware '…' found; this app needs CHIPS-CTRL 2.x" | The board still has old firmware. Flash `firmware/` (section 4). |
| `ModuleNotFoundError: serial` | The virtual environment isn't active, or you skipped `pip install -r requirements.txt`. |
| Browser shows "can't connect" | The app isn't running, or port 8765 is taken. Start it with `--http-port 9000`. |
| Controls are greyed out | You're not connected, or a test is running. Abort the test or wait for it to finish. |
| PI position doesn't match what the chip is doing | Pulses were missed or a pin was held by hand. Reset the PI, and try a longer pulse width. |
| Error counts are always 0 | Check the wiring to A0/A1 and the shared ground, and that the chip's error outputs are 3.3 V logic. The **inputs** dots on the Error counters panel show the live pin levels. |
| DAC voltage is a little off below 0.2 V | Normal. The DAC's output buffer can't go fully to 0 V. |
| `DAC level must be 0..1800 mV` or `ERR BAD_MV` | The 1.8 V limit (section 7). |

---

## 12. Project layout

```
ChipTester/
├── firmware/                 PlatformIO project: the one build that goes on the NUCLEO
│   ├── platformio.ini
│   ├── include/board.h       pinout and every default value, in one place
│   └── src/
│       ├── main.c            startup sequence and main loop
│       ├── board.c           clocks, cycle counter, fault handlers
│       ├── dac.c             comparator levels (internal DAC)
│       ├── pi.c              SHIFT + DIR stepping and position tracking
│       ├── eom.c             Early/Late error counters (TIM2 / TIM5)
│       ├── host_link.c       USB serial (interrupt-buffered receive)
│       └── commands.c        text command protocol
├── host/
│   ├── requirements.txt      pyserial
│   ├── chiptester/
│   │   ├── __main__.py       command line: gui (default), run, shell
│   │   ├── board.py          board driver and simulator
│   │   ├── recipes.py        test format, validation, and runner
│   │   ├── server.py         local web server behind the GUI
│   │   └── web/              GUI (HTML/CSS/JS, no internet needed)
│   ├── recipes/              test definitions (*.json); commit yours here
│   ├── results/              run output (created automatically; not in git)
│   └── legacy/               old v1 scripts, for reference only
└── docs/
    ├── PROTOCOL.md           serial command reference (CHIPS-CTRL 2.2)
    ├── COMMANDS_v1.md        old v1 cheat sheet
    └── datasheet/
```

To change a pin or a default value, edit `firmware/include/board.h`. If you change a default,
also update the matching constant at the top of `host/chiptester/board.py`. Then reflash.
