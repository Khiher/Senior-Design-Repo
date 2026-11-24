#include "eom.h"
#include "stm32l1xx_hal.h"

#define TIM6_CLK_HZ   32000000u
#define NOW_SAMPLES   16u          /* pairs averaged by eom_read_now() */
#define NOW_RATE_HZ   50000u

ADC_HandleTypeDef hadc;
DMA_HandleTypeDef hdma_adc;
TIM_HandleTypeDef htim6;

/* Interleaved: buf[2*i] = EOM1, buf[2*i+1] = EOM2 */
static uint16_t buf[EOM_MAX_SAMPLES * 2u];
static volatile eom_state_t state = EOM_IDLE;
static uint32_t count;             /* pairs requested in the current/last capture */

void eom_init(void)
{
    ADC_ChannelConfTypeDef ch = {0};
    TIM_MasterConfigTypeDef master = {0};

    /* ADC: scan IN0, IN1 once per TIM6 trigger, results to DMA */
    hadc.Instance = ADC1;
    hadc.Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV1;          /* HSI 16 MHz */
    hadc.Init.Resolution = ADC_RESOLUTION_12B;
    hadc.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc.Init.ScanConvMode = ADC_SCAN_ENABLE;
    hadc.Init.EOCSelection = ADC_EOC_SEQ_CONV;
    hadc.Init.LowPowerAutoWait = ADC_AUTOWAIT_DISABLE;
    hadc.Init.LowPowerAutoPowerOff = ADC_AUTOPOWEROFF_DISABLE;
    hadc.Init.ChannelsBank = ADC_CHANNELS_BANK_A;
    hadc.Init.ContinuousConvMode = DISABLE;
    hadc.Init.NbrOfConversion = 2;
    hadc.Init.DiscontinuousConvMode = DISABLE;
    hadc.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T6_TRGO;
    hadc.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
    hadc.Init.DMAContinuousRequests = DISABLE;                /* stop after the buffer */
    if (HAL_ADC_Init(&hadc) != HAL_OK) return;

    /* 48 + 12 cycles per channel at 16 MHz = 3.75 us -> 7.5 us per pair (max ~133 kHz) */
    ch.SamplingTime = ADC_SAMPLETIME_48CYCLES;
    ch.Channel = ADC_CHANNEL_0; ch.Rank = ADC_REGULAR_RANK_1;
    HAL_ADC_ConfigChannel(&hadc, &ch);
    ch.Channel = ADC_CHANNEL_1; ch.Rank = ADC_REGULAR_RANK_2;
    HAL_ADC_ConfigChannel(&hadc, &ch);

    /* TIM6: trigger source, period set per capture */
    htim6.Instance = TIM6;
    htim6.Init.Prescaler = 0;
    htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim6.Init.Period = 0xFFFF;
    HAL_TIM_Base_Init(&htim6);
    master.MasterOutputTrigger = TIM_TRGO_UPDATE;
    master.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
    HAL_TIMEx_MasterConfigSynchronization(&htim6, &master);
}

void HAL_ADC_MspInit(ADC_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    g.Pin = GPIO_PIN_0 | GPIO_PIN_1;        /* PA0 ADC_IN0, PA1 ADC_IN1 */
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &g);

    /* ADC1 requests are hard-wired to DMA1 channel 1 (RM0038) */
    hdma_adc.Instance = DMA1_Channel1;
    hdma_adc.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_adc.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_adc.Init.MemInc = DMA_MINC_ENABLE;
    hdma_adc.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdma_adc.Init.Mode = DMA_NORMAL;
    hdma_adc.Init.Priority = DMA_PRIORITY_HIGH;
    HAL_DMA_Init(&hdma_adc);
    __HAL_LINKDMA(h, DMA_Handle, hdma_adc);
    /* DMA interrupts stay disabled in the NVIC; completion is polled in eom_poll(). */
}

void HAL_TIM_Base_MspInit(TIM_HandleTypeDef *h)
{
    if (h->Instance == TIM6) __HAL_RCC_TIM6_CLK_ENABLE();
}

/* Program TIM6 for rate_hz and arm the ADC/DMA into dst (n pairs). 0 = ok. */
static int arm(uint16_t *dst, uint32_t rate_hz, uint32_t n, uint32_t *actual_hz)
{
    /* Pick PSC/ARR for the closest rate with a 16-bit ARR */
    uint32_t ticks = (TIM6_CLK_HZ + rate_hz / 2u) / rate_hz;
    uint32_t psc = (ticks - 1u) / 65536u;
    uint32_t arr = (ticks + psc / 2u) / (psc + 1u) - 1u;
    __HAL_TIM_SET_PRESCALER(&htim6, psc);
    __HAL_TIM_SET_AUTORELOAD(&htim6, arr);
    __HAL_TIM_SET_COUNTER(&htim6, 0);
    htim6.Instance->EGR = TIM_EGR_UG;        /* load PSC now */
    __HAL_TIM_CLEAR_FLAG(&htim6, TIM_FLAG_UPDATE);
    if (actual_hz) *actual_hz = TIM6_CLK_HZ / ((psc + 1u) * (arr + 1u));

    if (HAL_ADC_Start_DMA(&hadc, (uint32_t *)dst, n * 2u) != HAL_OK) return -1;
    HAL_TIM_Base_Start(&htim6);
    return 0;
}

static void disarm(void)
{
    HAL_TIM_Base_Stop(&htim6);
    HAL_ADC_Stop_DMA(&hadc);
}

int eom_start(uint32_t rate_hz, uint32_t n, uint32_t *actual_hz)
{
    if (state == EOM_BUSY) return -1;
    if (rate_hz == 0 || rate_hz > EOM_MAX_RATE_HZ) return -2;
    if (n == 0 || n > EOM_MAX_SAMPLES) return -3;

    count = n;
    state = EOM_BUSY;
    if (arm(buf, rate_hz, n, actual_hz) != 0) { state = EOM_IDLE; count = 0; return -4; }
    return 0;
}

eom_state_t eom_poll(uint32_t *done)
{
    if (state == EOM_BUSY) {
        uint32_t left = hdma_adc.Instance->CNDTR;       /* halfwords still to transfer */
        if (done) *done = (count * 2u - left) / 2u;
        if (left == 0) {
            disarm();
            state = EOM_DONE;
        }
    } else if (done) {
        *done = (state == EOM_DONE) ? count : 0;
    }
    return state;
}

uint32_t eom_requested(void)
{
    return count;
}

uint32_t eom_count(void)
{
    return (state == EOM_DONE) ? count : 0;
}

void eom_sample(uint32_t i, uint16_t *ch1, uint16_t *ch2)
{
    if (i >= count) { *ch1 = *ch2 = 0; return; }
    *ch1 = buf[2u * i];
    *ch2 = buf[2u * i + 1u];
}

/* Uses its own buffer, so a stored capture is left untouched. 0 = ok. */
int eom_burst(uint32_t n, uint32_t rate_hz, const uint16_t thr_code[2], eom_burst_t *out)
{
    static uint16_t bbuf[EOM_BURST_MAX * 2u];
    uint32_t sum[2] = {0, 0};

    if (state == EOM_BUSY) return -1;
    if (n == 0 || n > EOM_BURST_MAX || rate_hz == 0 || rate_hz > EOM_MAX_RATE_HZ) return -2;
    if (arm(bbuf, rate_hz, n, NULL) != 0) return -3;

    uint32_t timeout_ms = (n * 1000u) / rate_hz + 10u;
    uint32_t t0 = HAL_GetTick();
    while (hdma_adc.Instance->CNDTR != 0) {
        if (HAL_GetTick() - t0 > timeout_ms) { disarm(); return -4; }
    }
    disarm();

    out->n = n;
    for (int k = 0; k < 2; k++) {
        out->errors[k] = 0; out->min[k] = 0xFFFF; out->max[k] = 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        for (int k = 0; k < 2; k++) {
            uint16_t v = bbuf[2u * i + (uint32_t)k];
            sum[k] += v;
            if (v < out->min[k]) out->min[k] = v;
            if (v > out->max[k]) out->max[k] = v;
            if (thr_code && v > thr_code[k]) out->errors[k]++;
        }
    }
    for (int k = 0; k < 2; k++) out->avg[k] = (uint16_t)((sum[k] + n / 2u) / n);
    return 0;
}

int eom_read_now(uint16_t *ch1, uint16_t *ch2)
{
    eom_burst_t b;
    if (eom_burst(NOW_SAMPLES, NOW_RATE_HZ, NULL, &b) != 0) return -1;
    *ch1 = b.avg[0];
    *ch2 = b.avg[1];
    return 0;
}
