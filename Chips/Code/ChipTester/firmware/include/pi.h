/* pi.h - phase-interpolator stepping: two PIs, each with a SHIFT pulse input and a DIR
 * level input (pins in board.h). PI 1 = Early, PI 2 = Late. Each rising edge on SHIFT
 * moves the PI one step in the direction DIR selects (PI_DIR_DOWN_LEVEL = down).
 *
 * The chip steps once per pulse. Pulses are not synchronized to the chip's clock (which
 * is derived from the input data); the MCU just produces clean pulses of the configured
 * width. Positions are tracked by counting pulses and clamped to 0..PI_POS_MAX: moves
 * only send pulses that stay inside the range, so the chip never sees a pulse past
 * either end. Tracking is valid after a reset (done at power-up).
 */
#ifndef PI_H
#define PI_H

#include <stdint.h>

void     pi_init(void);                        /* outputs low, positions 0 */
uint32_t pi_up(int pi, uint32_t n);            /* returns pulses actually sent */
uint32_t pi_down(int pi, uint32_t n);
int32_t  pi_goto(int pi, int32_t pos);         /* clamps; returns new position */
void     pi_reset(int pi);                     /* PI_RESET_PULSES down steps, pos = 0 */
int32_t  pi_position(int pi);                  /* 0 .. PI_POS_MAX, -1 for a bad pi */
int      pi_valid(int pi);

/* Manual / diagnostic control */
void     pi_set_pin(int pi, int shift, int level); /* hold SHIFT (shift=1) or DIR (0); position unchanged */
int      pi_set_width(uint32_t high_ns, uint32_t low_ns);  /* 0 = ok, -1 = out of range */
void     pi_get_width(uint32_t *high_ns, uint32_t *low_ns);

#endif
