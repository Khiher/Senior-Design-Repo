# YIG tuning testbench results

Simulated retuning runs for all three boards and both controller strategies, made with the
script sim (`sim/yig_sim_chunk.m`). 294 retunes in total: 3 boards × 2 strategies ×
5 scenarios, 49 retunes per board and strategy (44 without the cold starts).

**These are model results, not measurements.** Several parameters are still placeholders
(see `params/yig_params.m`), most importantly the eddy-current time constant
(`tau_eddy` = 30 µs, an estimate), the Hall sensor, the trim coil and the charger accuracy.

## Re-run it

From MATLAB, in the `YIG_Model` folder:

```matlab
yig_testbench          % about 4 minutes; writes the CSV files below
yig_testbench_plots    % redraws plots/ from the CSV files
```

## Scenarios

| Scenario | What it does |
|---|---|
| `sweep_up` | 4.6 → 12.5 GHz in ~1 GHz steps, 25 ms per target |
| `sweep_down` | the same, downwards |
| `random_hops` | 16 random targets in 4.6–12.8 GHz (fixed seed), 25 ms each |
| `small_steps` | 8 GHz ± 5, 10, 20, 50, 100, 200 MHz moves, 25 ms each |
| `env_stress` | hold 5, 9 and 12.5 GHz for 120 ms each, while the temperature ramps 25 → 45 °C and a ±0.5 mT stray field (≈ 14 MHz) switches on and off |

Every scenario starts from a demagnetised magnet, so its first retune is a cold start
(`f_from_GHz` = NaN). Cold starts are left out of the summary and the plots.

## Files

| File | Contents |
|---|---|
| `steps.csv` | One row per retune: board, strategy, scenario, from/to frequency, response time, worst error afterwards, time out of spec, pulses used (reset / write / reverse), pulse energy, standby power |
| `summary.csv` | One row per board and strategy: median / 90th percentile / max response time, % of retunes meeting each spec, pulses per retune, standby power |
| `pulses.csv` | Every coil pulse: time, kind, charge voltage, peak current |
| `runs/<board>_s<strategy>_<scenario>.csv` | Time series every 100 µs: target, true frequency, error, coil current (peak in each 100 µs bin, so pulses show), trim current, controller mode, temperature, stray field |
| `plots/*.png` | The figures below |

Controller modes in `runs/`: 1 reset charge, 2 pulse wait, 3 write charge, 4 measure,
5 track, 6 standby, 7 wake, 8 reverse-pulse charge.

## Results

| Board | Strategy | Median response | 90th percentile | Worst | < 1 ms | Stays ±10 MHz | Pulses per retune |
|---|---|---|---|---|---|---|---|
| PCB1-YIG12 | 1 | 0.65 ms | 1.26 ms | 1.30 ms | 64% | 11% | 4.7 |
| PCB1-YIG12 | 2 | 0.65 ms | 1.26 ms | 1.30 ms | 64% | 16% | 3.3 |
| PCB2-old | 1 | 0.76 ms | 1.93 ms | 2.30 ms | 68% | 14% | 4.5 |
| PCB2-old | 2 | 0.77 ms | 1.89 ms | 1.95 ms | 68% | 14% | 3.6 |
| PCB2-YIG6 | 1 | 0.64 ms | 0.71 ms | 1.28 ms | 91% | 16% | 3.8 |
| PCB2-YIG6 | 2 | 0.64 ms | 0.71 ms | 1.29 ms | 91% | 11% | 2.8 |

Standby power is 0.21 mW for every board and strategy (spec: < 1 mW).

### What the numbers say

- **Response time.** A retune that needs one reset and one write takes 0.6–0.8 ms. The
  ones over 1 ms are the retunes whose first write misses by more than the 50 MHz window,
  so the controller has to pulse again. PCB2-old misses most often (its lookup table fits
  the model worst: 13.5 MHz RMS), PCB2-YIG6 least.
- **Small moves.** Moves of 10 MHz or less are handled by the trim coil alone and settle
  in under 0.12 ms on every board.
- **Strategy 2 uses fewer pulses** (about 25% fewer) for the same response time.
- **Staying within ±10 MHz afterwards fails on most retunes.** About 5 ms after each
  retune the controller fires a small "nudge" pulse so the magnet holds the frequency on
  its own and the trim coil can switch off (needed for the < 1 mW standby spec). Each
  nudge briefly knocks the frequency out of spec, typically by 100–200 MHz for well under
  a millisecond. This is a known trade-off in the current controller, not a sim artifact.
- **Disturbances are corrected late.** In standby the controller only checks the Hall
  sensor every 20 ms, so a 0.5 mT stray-field step can leave the filter 10–20 MHz off
  for up to about 20 ms. Each 120 ms hold in `env_stress` spends 10–37 ms out of spec.
  Temperature drift alone (25 → 45 °C) is tracked well.

## Plots

![Response time of every retune](plots/response_times.png)

![Response time vs size of the move](plots/response_vs_step.png)

![Share of retunes meeting each spec](plots/spec_pass.png)

![Random frequency hops](plots/random_hops.png)

![Tuning error under temperature drift and stray field](plots/env_stress.png)
