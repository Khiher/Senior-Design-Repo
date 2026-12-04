/* commands.h - text command protocol (CHIPS-CTRL 2.2).
 *
 * One command per line, case-insensitive. Every command gets exactly one reply line
 * starting with "OK" or "ERR <reason>". "READY" is sent once after reset.
 * <pi> is 1|E|EARLY or 2|L|LATE.   <dac> is A|HI|HIGH or B|LO|LOW.
 *
 *   ID                          OK CHIPS-CTRL 2.2
 *   STATUS                      OK PI1=<pos> PI2=<pos> DACA=<mV> DACB=<mV>
 *                                  EARLY=<0|1> LATE=<0|1> WH=<ns> WL=<ns>
 *   DAC <dac> <mV>              set a comparator level, 0..1800  -> OK <code>
 *   UP <pi> [n]                 n steps up (DIR up, n SHIFT)     -> OK PI<x>=<pos>
 *   DN <pi> [n]                 n steps down (DIR down, n SHIFT) -> OK PI<x>=<pos>
 *   GOTO <pi> <pos>             step to a position 0..7          -> OK PI<x>=<pos>
 *   RST [pi]                    8 down steps, pos = 0 (both if omitted) -> OK
 *   EOM [ms]                    count both error inputs (default 100 ms)
 *                                                 -> OK <early_errors> <late_errors> <window_us>
 *   LVL                         instantaneous error-input levels -> OK <early> <late>
 *   PIN <SH1|DIR1|SH2|DIR2> <0|1> hold a SHIFT/DIR pin (position not tracked) -> OK
 *   WIDTH <high_ns> [low_ns]    pulse width, 100 ns .. 1 ms      -> OK <high> <low>
 *   WIDTH?                      current pulse width              -> OK <high> <low>
 *   DEFAULTS                    power-up state: PIs reset, DAC defaults, width default -> OK
 *   HELP                        OK <command list>
 *
 * Errors: ERR UNKNOWN, ERR USAGE <syntax>, ERR BAD_PI, ERR BAD_COUNT, ERR BAD_POS,
 *         ERR BAD_MV, ERR BAD_MS, ERR BAD_WIDTH, ERR LINE_TOO_LONG
 */
#ifndef COMMANDS_H
#define COMMANDS_H

void cmd_apply_defaults(void);   /* also used at power-up */
void cmd_execute(char *line);    /* modifies line; sends exactly one reply */

#endif
