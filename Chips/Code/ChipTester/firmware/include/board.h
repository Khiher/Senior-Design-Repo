/**
 * board.h - single source of truth for the NUCLEO-L152RE chip-tester hardware.
 *
 * Every pin, peripheral and default value used by the firmware is defined here.
 * Pinout (Arduino header names; all signals 3.3 V, level shifters on the chip board):
 *
 *   Signal        Header  MCU   Dir   Function
 *   ------------  ------  ----  ----  ----------------------------------------------
 *   DAC_HI        A2      PA4   out   DAC ch1, comparator HIGH level   (1600 mV default,
 *                                     limited to DAC_MAX_MV = 1800 mV)
 *   DAC_LO        D13     PA5   out   DAC ch2, comparator LOW level    (200 mV default,
 *                                     shares the pin with LED LD2)
 *   PI_E_SHIFT    D6      PB10  out   Early PI  SHIFT (one step per rising edge)
 *   PI_E_DIR      D7      PA8   out   Early PI  DIR   (high = down, low = up)
 *   PI_L_SHIFT    D8      PA9   out   Late PI   SHIFT
 *   PI_L_DIR      D9      PC7   out   Late PI   DIR
 *   (SHIFT/DIR are open-drain, see PI_OUTPUT_MODE: pull each up to 1.8 V externally)
 *   EARLY_ERR     A0      PA0   in    TIM2_ETR  edge counter  (1 edge = 16 errors)
 *   LATE_ERR      A1      PA1   in    TIM5_CH2  edge counter  (1 edge = 16 errors)
 *   Host UART     -       PA2/3       USART2 -> ST-LINK virtual COM port, 115200 8N1
 *
 * PI 1 = Early, PI 2 = Late.   DAC A = comparator High, DAC B = comparator Low.
 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32l1xx_hal.h"
#include <stdint.h>

/* ---- firmware identity (reported by ID) ---- */
#define FW_NAME             "CHIPS-CTRL"
#define FW_VERSION          "2.2"

/* ---- clocks ---- */
#define SYSCLK_HZ           32000000u    /* HSI 16 MHz x6 /3 */

/* ---- DAC (internal 12-bit, VREF+ = VDDA on LQFP64) ---- */
#define VDDA_MV             3300u
#define DAC_CODE_MAX        4095u
#define DAC_MAX_MV          1800u        /* safety limit: the chip takes at most 1.8 V */
#define DAC_HI_DEFAULT_MV   1600u
#define DAC_LO_DEFAULT_MV   200u
#define DAC_PORT            GPIOA
#define DAC_HI_PIN          GPIO_PIN_4   /* DAC_CHANNEL_1 */
#define DAC_LO_PIN          GPIO_PIN_5   /* DAC_CHANNEL_2 */

/* ---- phase interpolators ---- */
#define PI_COUNT            2
#define PI_EARLY            1
#define PI_LATE             2
#define PI_STEPS            8            /* positions per PI: 0 .. PI_STEPS-1 */
#define PI_POS_MAX          (PI_STEPS - 1)
#define PI_RESET_PULSES     8u           /* down steps on reset (spec: at least 8) */
#define PI_WIDTH_DEFAULT_NS 500u
#define PI_WIDTH_MIN_NS     100u
#define PI_WIDTH_MAX_NS     1000000u
#define CHIP_STARTUP_MS     10u          /* let the chip's clock start before reset */

#define PI_OUTPUT_MODE      GPIO_MODE_OUTPUT_OD  /* SHIFT/DIR are open-drain: the MCU only pulls low.
                                          Each line needs an external pull-up (1-2.2 kOhm) to the
                                          chip's 1.8 V supply. GPIO_MODE_OUTPUT_PP = 3.3 V push-pull. */
#define PI_DIR_DOWN_LEVEL   1            /* DIR level that makes SHIFT step DOWN (chip: high = down) */
#define PI_E_SHIFT_PORT     GPIOB
#define PI_E_SHIFT_PIN      GPIO_PIN_10  /* D6 */
#define PI_E_DIR_PORT       GPIOA
#define PI_E_DIR_PIN        GPIO_PIN_8   /* D7 */
#define PI_L_SHIFT_PORT     GPIOA
#define PI_L_SHIFT_PIN      GPIO_PIN_9   /* D8 */
#define PI_L_DIR_PORT       GPIOC
#define PI_L_DIR_PIN        GPIO_PIN_7   /* D9 */

/* ---- EOM error counters ---- */
#define EOM_ERR_DIV         16u          /* errors per error-output cycle */
#define EOM_DEFAULT_MS      100u
#define EOM_MAX_MS          60000u
#define EOM_PORT            GPIOA
#define EOM_EARLY_PIN       GPIO_PIN_0   /* A0, TIM2_ETR (AF1) */
#define EOM_LATE_PIN        GPIO_PIN_1   /* A1, TIM5_CH2 (AF2) */

/* ---- host link ---- */
#define HOST_BAUD           115200u
#define HOST_PORT           GPIOA
#define HOST_TX_PIN         GPIO_PIN_2
#define HOST_RX_PIN         GPIO_PIN_3

/* ---- interrupt priorities (lower = more urgent) ---- */
#define IRQ_PRIO_EOM        0            /* TIM2 overflow: must never be missed */
#define IRQ_PRIO_HOST_RX    1

void board_init(void);                   /* HAL, clocks, cycle counter */
void board_delay_ns(uint32_t ns);        /* busy-wait on the DWT cycle counter */
uint32_t board_cycles(void);             /* DWT->CYCCNT */
void Error_Handler(void);

#endif
