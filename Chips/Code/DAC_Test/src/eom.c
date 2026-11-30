#include "eom.h"
#include "stm32l1xx_hal.h"

/* TIM2 (16-bit) counts EOM_CLK / 8 and extends itself to 32 bits with an
 * overflow interrupt (at most ~120 per second). TIM5 is 32-bit, so EOM_ERR
 * edges can't wrap within the longest window. */
static volatile uint32_t clk_wraps;

void TIM2_IRQHandler(void)
{
    if (TIM2->SR & TIM_SR_UIF) {
        TIM2->SR = ~TIM_SR_UIF;
        clk_wraps++;
    }
}

void eom_init(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_TIM2_CLK_ENABLE();
    __HAL_RCC_TIM5_CLK_ENABLE();

    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_PULLDOWN;      /* defined level if the board isn't connected */
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;

    g.Pin = GPIO_PIN_0;                       /* PA0 TIM2_ETR <- EOM_CLK */
    g.Alternate = GPIO_AF1_TIM2;
    HAL_GPIO_Init(GPIOA, &g);

    g.Pin = GPIO_PIN_1;                       /* PA1 TIM5_CH2 <- EOM_ERR */
    g.Alternate = GPIO_AF2_TIM5;
    HAL_GPIO_Init(GPIOA, &g);

    /* ---- TIM2: clock-cycle counter, external clock mode 2 on ETR / 8 ---- */
    TIM2->CR1  = TIM_CR1_URS;                 /* only overflows set UIF */
    TIM2->PSC  = 0;
    TIM2->ARR  = 0xFFFF;
    TIM2->SMCR = TIM_SMCR_ECE | TIM_SMCR_ETPS;   /* ETPS = 11: /8, rising edges, no filter */
    TIM2->DIER = TIM_DIER_UIE;
    TIM2->SR   = 0;
    HAL_NVIC_SetPriority(TIM2_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(TIM2_IRQn);

    /* ---- TIM5: error-edge counter, external clock mode 1 on TI2 = EOM_ERR ---- */
    TIM5->CR1   = 0;
    TIM5->PSC   = 0;
    TIM5->ARR   = 0xFFFFFFFF;
    TIM5->CCMR1 = TIM_CCMR1_CC2S_0;           /* IC2 <- TI2, no filter */
    TIM5->CCER  = 0;                          /* rising edges */
    TIM5->SMCR  = (TIM_SMCR_TS_2 | TIM_SMCR_TS_1)   /* TS = 110: TI2FP2 */
                | TIM_SMCR_SMS;                     /* SMS = 111: external clock 1 */
    TIM5->SR    = 0;
}

eom_status_t eom_measure(uint32_t ms, uint64_t *errors, uint64_t *cycles)
{
    if (ms == 0) ms = 1;

    __disable_irq();
    clk_wraps = 0;
    TIM2->CNT = 0;  TIM5->CNT = 0;
    TIM2->SR = 0;   TIM5->SR = 0;
    /* start and stop in the same order so the few-instruction skew cancels */
    TIM2->CR1 |= TIM_CR1_CEN;
    TIM5->CR1 |= TIM_CR1_CEN;
    __enable_irq();

    HAL_Delay(ms - 1u);                       /* HAL_Delay(n) waits n..n+1 ms */

    __disable_irq();
    TIM2->CR1 &= ~TIM_CR1_CEN;
    TIM5->CR1 &= ~TIM_CR1_CEN;
    uint32_t wraps = clk_wraps;
    if (TIM2->SR & TIM_SR_UIF) {              /* wrapped just before the stop */
        TIM2->SR = ~TIM_SR_UIF;
        wraps++;
    }
    uint32_t clk = TIM2->CNT, edges = TIM5->CNT;
    __enable_irq();

    *cycles = ((uint64_t)wraps * 65536u + clk) * EOM_CLK_DIV;
    *errors = (uint64_t)edges * EOM_ERR_DIV;
    return *cycles ? EOM_OK : EOM_NO_CLOCK;
}

int eom_err_level(void)
{
    return (GPIOA->IDR & GPIO_PIN_1) ? 1 : 0;      /* IDR still reads in AF mode */
}
