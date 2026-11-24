/**
 * Phase-interpolator step control: two PIs, each with an UP and a DN pulse input.
 *
 *   PI1_UP = PB10 -> Arduino D6     PI1_DN = PA8 -> Arduino D7
 *   PI2_UP = PA9  -> Arduino D8     PI2_DN = PC7 -> Arduino D9
 *
 * SHIFT up / SHIFT down: the chip steps once per pulse. The pulses are not synchronized
 * to the chip's clock (that clock is derived from the input data rate). The MCU just
 * produces clean pulses; widths are set in pi.c.
 */
#ifndef PI_H
#define PI_H

#include <stdint.h>

#define PI_COUNT          2
#define PI_RESET_PULSES   8u    /* DN pulses at startup / on reset (spec: at least 8) */

void    pi_init(void);                       /* GPIOs low, cycle counter on */
void    pi_up(int pi, uint32_t n);           /* pi = 1 or 2 */
void    pi_down(int pi, uint32_t n);
void    pi_reset(int pi);                    /* PI_RESET_PULSES DN pulses, position = 0 */
int32_t pi_position(int pi);                 /* steps from reset, as tracked by firmware */

/* Manual control */
void    pi_set_pin(int pi, int up, int level);  /* drive UP (up=1) or DN pin to 0/1; position unchanged */
int     pi_set_width(uint32_t high_ns, uint32_t low_ns);  /* 0 = ok */
void    pi_get_width(uint32_t *high_ns, uint32_t *low_ns);

#define PI_WIDTH_MIN_NS   100u
#define PI_WIDTH_MAX_NS   1000000u

#endif
