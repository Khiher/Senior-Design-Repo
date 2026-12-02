/* eom.c - hardware edge counting of the Early / Late error outputs. */
#include "eom.h"
#include "board.h"

/* TIM2 (16-bit) counts EARLY_ERR edges and extends itself to 32 bits with an overflow
 * interrupt. TIM5 is 32-bit, so LATE_ERR edges can't wrap within the longest window. */
static volatile uint32_t early_wraps;

void TIM2_IRQHandler(void)
{
    if (TIM2->SR & TIM_SR_UIF) {
        TIM2->SR = ~TIM_SR_UIF;
        early_wraps++;
    }
}

void eom_init(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_TIM2_CLK_ENABLE();
    __HAL_RCC_TIM5_CLK_ENABLE();

    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_PULLDOWN;                   /* defined level if the chip isn't connected */
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;

    g.Pin = EOM_EARLY_PIN;                    /* PA0 TIM2_ETR <- EARLY_ERR */
    g.Alternate = GPIO_AF1_TIM2;
    HAL_GPIO_Init(EOM_PORT, &g);

    g.Pin = EOM_LATE_PIN;                     /* PA1 TIM5_CH2 <- LATE_ERR */
    g.Alternate = GPIO_AF2_TIM5;
    HAL_GPIO_Init(EOM_PORT, &g);

    /* TIM2: EARLY_ERR edge counter, external clock mode 2 on ETR */
    TIM2->CR1  = TIM_CR1_URS;                 /* only overflows set UIF */
    TIM2->PSC  = 0;
    TIM2->ARR  = 0xFFFF;
    TIM2->SMCR = TIM_SMCR_ECE;                /* ETR, no prescaler, rising edges, no filter */
    TIM2->DIER = TIM_DIER_UIE;
    TIM2->SR   = 0;
    HAL_NVIC_SetPriority(TIM2_IRQn, IRQ_PRIO_EOM, 0);
    HAL_NVIC_EnableIRQ(TIM2_IRQn);

    /* TIM5: LATE_ERR edge counter, external clock mode 1 on TI2 */
    TIM5->CR1   = 0;
    TIM5->PSC   = 0;
    TIM5->ARR   = 0xFFFFFFFF;
    TIM5->CCMR1 = TIM_CCMR1_CC2S_0;           /* IC2 <- TI2, no filter */
    TIM5->CCER  = 0;                          /* rising edges */
    TIM5->SMCR  = (TIM_SMCR_TS_2 | TIM_SMCR_TS_1)   /* TS = 110: TI2FP2 */
                | TIM_SMCR_SMS;                     /* SMS = 111: external clock 1 */
    TIM5->SR    = 0;
}

void eom_measure(uint32_t ms, eom_result_t *r)
{
    if (ms == 0) ms = 1;

    __disable_irq();
    early_wraps = 0;
    TIM2->CNT = 0;  TIM5->CNT = 0;
    TIM2->SR = 0;   TIM5->SR = 0;
    /* start and stop in the same order so the few-instruction skew cancels */
    uint32_t t0 = board_cycles();
    TIM2->CR1 |= TIM_CR1_CEN;
    TIM5->CR1 |= TIM_CR1_CEN;
    __enable_irq();

    HAL_Delay(ms - 1u);                       /* HAL_Delay(n) waits n..n+1 ms */

    __disable_irq();
    TIM2->CR1 &= ~TIM_CR1_CEN;
    TIM5->CR1 &= ~TIM_CR1_CEN;
    uint32_t t1 = board_cycles();
    uint32_t wraps = early_wraps;
    if (TIM2->SR & TIM_SR_UIF) {              /* wrapped just before the stop */
        TIM2->SR = ~TIM_SR_UIF;
        wraps++;
    }
    uint32_t early = TIM2->CNT, late = TIM5->CNT;
    __enable_irq();

    r->early_errors = ((uint64_t)wraps * 65536u + early) * EOM_ERR_DIV;
    r->late_errors  = (uint64_t)late * EOM_ERR_DIV;
    r->window_us    = (uint32_t)(((uint64_t)(t1 - t0) * 1000000u) / SystemCoreClock);
}

int eom_early_level(void)
{
    return (EOM_PORT->IDR & EOM_EARLY_PIN) ? 1 : 0;   /* IDR still reads in AF mode */
}

int eom_late_level(void)
{
    return (EOM_PORT->IDR & EOM_LATE_PIN) ? 1 : 0;
}
