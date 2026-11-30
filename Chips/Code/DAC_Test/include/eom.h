/**
 * EOM error counter.
 *
 * The chip's eye-opening monitor divides its error count by 16: EOM_ERR makes one
 * cycle per 16 errors, so its frequency is the error rate / 16. EOM_CLK is the
 * chip's clock, whose frequency may change; the error ratio is
 *
 *     errors / clock cycles = 16 * EOM_ERR edges / EOM_CLK cycles
 *
 * Both are counted over the same window, so the window length and the clock
 * frequency cancel out.
 *
 *   EOM_ERR -> PA1 -> Arduino A1  (TIM5_CH2, 32-bit, counts rising edges)
 *   EOM_CLK -> PA0 -> Arduino A0  (TIM2_ETR, /8 prescaler, counts clock cycles)
 *   PB6 / D10 is no longer used; a wire left there does no harm.
 *
 * Limits (32 MHz timer clock): EOM_CLK up to ~60 MHz (the ETR input after /8 must stay
 * under 8 MHz); EOM_ERR high and low times of at least ~70 ns each, i.e. up to
 * ~7 MHz for a square wave. Clock cycles are counted in steps of 8, and the /16
 * divider in the chip is not reset per window, so each reading is +-8 cycles and
 * +-15 errors.
 */
#ifndef EOM_H
#define EOM_H

#include <stdint.h>

typedef enum {
    EOM_OK = 0,
    EOM_NO_CLOCK = -1,    /* no EOM_CLK edges seen during the window */
} eom_status_t;

#define EOM_ERR_DIV  16u  /* errors per EOM_ERR cycle */
#define EOM_CLK_DIV   8u  /* TIM2 ETR prescaler */

void         eom_init(void);
eom_status_t eom_measure(uint32_t ms, uint64_t *errors, uint64_t *cycles);
int          eom_err_level(void);   /* instantaneous EOM_ERR pin level, 0 or 1 */

#endif
