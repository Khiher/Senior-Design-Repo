/* dac.c - comparator level outputs on the internal DAC. */
#include "dac.h"
#include "board.h"

static DAC_HandleTypeDef hdac;
static uint32_t level_mv[2];

void HAL_DAC_MspInit(DAC_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};
    (void)h;

    __HAL_RCC_DAC_CLK_ENABLE();
    g.Pin = DAC_HI_PIN | DAC_LO_PIN;
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(DAC_PORT, &g);
}

void dac_init(void)
{
    DAC_ChannelConfTypeDef ch = {0};

    hdac.Instance = DAC;
    if (HAL_DAC_Init(&hdac) != HAL_OK) Error_Handler();

    ch.DAC_Trigger = DAC_TRIGGER_NONE;
    ch.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
    if (HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_1) != HAL_OK) Error_Handler();
    if (HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_2) != HAL_OK) Error_Handler();

    HAL_DAC_SetValue(&hdac, DAC_CHANNEL_1, DAC_ALIGN_12B_R, 0);
    HAL_DAC_SetValue(&hdac, DAC_CHANNEL_2, DAC_ALIGN_12B_R, 0);
    if (HAL_DAC_Start(&hdac, DAC_CHANNEL_1) != HAL_OK) Error_Handler();
    if (HAL_DAC_Start(&hdac, DAC_CHANNEL_2) != HAL_OK) Error_Handler();
    level_mv[0] = level_mv[1] = 0;
}

uint32_t dac_set_mv(dac_ch_t ch, uint32_t mv)
{
    if (mv > DAC_MAX_MV) mv = DAC_MAX_MV;      /* never exceed the chip's 1.8 V */
    uint32_t code = (mv * DAC_CODE_MAX + VDDA_MV / 2u) / VDDA_MV;
    if (code > DAC_CODE_MAX) code = DAC_CODE_MAX;
    HAL_DAC_SetValue(&hdac, ch == DAC_LO ? DAC_CHANNEL_2 : DAC_CHANNEL_1,
                     DAC_ALIGN_12B_R, code);
    level_mv[ch == DAC_LO ? 1 : 0] = mv;
    return code;
}

uint32_t dac_get_mv(dac_ch_t ch)
{
    return level_mv[ch == DAC_LO ? 1 : 0];
}
