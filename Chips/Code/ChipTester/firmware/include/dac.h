/* dac.h - comparator level outputs (internal DAC, buffered).
 *
 *   DAC_HI = channel 1 = PA4 = A2    comparator HIGH level
 *   DAC_LO = channel 2 = PA5 = D13   comparator LOW level
 *
 * VOUT = VDDA * code / 4095. The output buffer limits the usable range to
 * roughly 200 mV .. VDDA - 200 mV.
 */
#ifndef DAC_H
#define DAC_H

#include <stdint.h>

typedef enum { DAC_HI = 0, DAC_LO = 1 } dac_ch_t;

void     dac_init(void);                       /* both channels start at 0 V */
uint32_t dac_set_mv(dac_ch_t ch, uint32_t mv); /* returns the code written; clamps to DAC_MAX_MV */
uint32_t dac_get_mv(dac_ch_t ch);

#endif
