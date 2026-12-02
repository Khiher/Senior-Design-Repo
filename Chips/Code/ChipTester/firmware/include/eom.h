/* eom.h - Early / Late error counters (digital inputs, pins in board.h).
 *
 * The chip's eye-opening monitor divides each error count by 16: an error output makes
 * one cycle per 16 errors. Both inputs' rising edges are counted in hardware over the
 * same window:
 *
 *     errors = 16 x edges          error rate = errors / window
 *
 *   EARLY_ERR -> PA0 / A0  TIM2_ETR, 16-bit extended to 32 by an overflow IRQ
 *   LATE_ERR  -> PA1 / A1  TIM5_CH2, 32-bit
 *
 * The window is timed with the CPU cycle counter and reported in microseconds.
 * Limits (32 MHz timer clock): EARLY_ERR edges up to ~8 MHz (ETR < fCK/4); LATE_ERR
 * high and low times >= ~70 ns (~7 MHz square wave). The /16 divider in the chip is
 * not reset per window, so each count is +-15 errors.
 */
#ifndef EOM_H
#define EOM_H

#include <stdint.h>

typedef struct {
    uint64_t early_errors;
    uint64_t late_errors;
    uint32_t window_us;
} eom_result_t;

void eom_init(void);
void eom_measure(uint32_t ms, eom_result_t *r);   /* blocking, ms >= 1 */
int  eom_early_level(void);                       /* instantaneous pin level, 0/1 */
int  eom_late_level(void);

#endif
