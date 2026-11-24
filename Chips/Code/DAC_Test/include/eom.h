/**
 * EOM error capture: two analog inputs sampled by the ADC and stored in MCU RAM.
 *
 *   EOM1 -> PA0 -> Arduino A0 (ADC_IN0)
 *   EOM2 -> PA1 -> Arduino A1 (ADC_IN1)
 *   Range 0 .. VDDA (3.3 V). Source impedance should be <= ~6.8 kOhm (48-cycle
 *   sampling, DS10002 Table 57); buffer the signals if they're higher impedance.
 *
 * A capture samples both inputs as a pair at a fixed rate (TIM6 triggers the ADC,
 * DMA writes the results), so the CPU and the command interface stay responsive.
 * Samples are raw 12-bit codes; mV = code * VDDA_MV / 4095.
 * The buffer lives in RAM, so it's lost on reset or power-off.
 */
#ifndef EOM_H
#define EOM_H

#include <stdint.h>

#define EOM_MAX_SAMPLES   8192u     /* per channel (32 KB of RAM for both) */
#define EOM_MAX_RATE_HZ   100000u   /* sample pairs per second */

typedef enum { EOM_IDLE, EOM_BUSY, EOM_DONE } eom_state_t;

void        eom_init(void);
int         eom_start(uint32_t rate_hz, uint32_t n, uint32_t *actual_hz);  /* 0 = ok */
eom_state_t eom_poll(uint32_t *done);          /* call from the main loop */
uint32_t    eom_count(void);                   /* samples per channel in the buffer */
uint32_t    eom_requested(void);               /* n of the current/last capture */
void        eom_sample(uint32_t i, uint16_t *ch1, uint16_t *ch2);
int         eom_read_now(uint16_t *ch1, uint16_t *ch2);  /* blocking ~0.5 ms average, 0 = ok */

/* Burst: n sample pairs at rate_hz into a separate buffer (stored capture untouched).
 * A sample counts as an error when it is above thr_code[ch]. Blocking, n/rate long. */
#define EOM_BURST_MAX     2048u
typedef struct {
    uint32_t n;
    uint32_t errors[2];
    uint16_t avg[2], min[2], max[2];
} eom_burst_t;
int         eom_burst(uint32_t n, uint32_t rate_hz, const uint16_t thr_code[2], eom_burst_t *out);

#endif
