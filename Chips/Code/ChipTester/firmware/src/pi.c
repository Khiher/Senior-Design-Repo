/* pi.c - phase-interpolator SHIFT up / down pulse generation. */
#include "pi.h"
#include "board.h"

typedef struct { GPIO_TypeDef *port; uint16_t pin; } pin_t;

static const pin_t up_pin[PI_COUNT] = { { PI_E_UP_PORT, PI_E_UP_PIN },
                                        { PI_L_UP_PORT, PI_L_UP_PIN } };
static const pin_t dn_pin[PI_COUNT] = { { PI_E_DN_PORT, PI_E_DN_PIN },
                                        { PI_L_DN_PORT, PI_L_DN_PIN } };

static int32_t  position[PI_COUNT];
static uint32_t high_ns = PI_WIDTH_DEFAULT_NS;
static uint32_t low_ns  = PI_WIDTH_DEFAULT_NS;

/* Interrupts can only stretch a pulse, which is harmless for an edge-triggered input. */
static void pulse(const pin_t *p, uint32_t n)
{
    while (n--) {
        p->port->BSRR = p->pin;                       /* high */
        board_delay_ns(high_ns);
        p->port->BSRR = (uint32_t)p->pin << 16;       /* low  */
        board_delay_ns(low_ns);
    }
}

int pi_valid(int pi)
{
    return pi >= 1 && pi <= PI_COUNT;
}

void pi_init(void)
{
    GPIO_InitTypeDef g = {0};

    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    for (int i = 0; i < PI_COUNT; i++) {
        HAL_GPIO_WritePin(up_pin[i].port, up_pin[i].pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(dn_pin[i].port, dn_pin[i].pin, GPIO_PIN_RESET);
        g.Pin = up_pin[i].pin; HAL_GPIO_Init(up_pin[i].port, &g);
        g.Pin = dn_pin[i].pin; HAL_GPIO_Init(dn_pin[i].port, &g);
        position[i] = 0;
    }
}

uint32_t pi_up(int pi, uint32_t n)
{
    if (!pi_valid(pi)) return 0;
    uint32_t room = (uint32_t)(PI_POS_MAX - position[pi - 1]);
    if (n > room) n = room;
    pulse(&up_pin[pi - 1], n);
    position[pi - 1] += (int32_t)n;
    return n;
}

uint32_t pi_down(int pi, uint32_t n)
{
    if (!pi_valid(pi)) return 0;
    uint32_t room = (uint32_t)position[pi - 1];
    if (n > room) n = room;
    pulse(&dn_pin[pi - 1], n);
    position[pi - 1] -= (int32_t)n;
    return n;
}

int32_t pi_goto(int pi, int32_t pos)
{
    if (!pi_valid(pi)) return -1;
    if (pos < 0) pos = 0;
    if (pos > PI_POS_MAX) pos = PI_POS_MAX;
    int32_t d = pos - position[pi - 1];
    if (d > 0) pi_up(pi, (uint32_t)d);
    else if (d < 0) pi_down(pi, (uint32_t)(-d));
    return position[pi - 1];
}

void pi_reset(int pi)
{
    if (!pi_valid(pi)) return;
    pulse(&dn_pin[pi - 1], PI_RESET_PULSES);
    position[pi - 1] = 0;
}

int32_t pi_position(int pi)
{
    return pi_valid(pi) ? position[pi - 1] : -1;
}

void pi_set_pin(int pi, int up, int level)
{
    if (!pi_valid(pi)) return;
    const pin_t *p = up ? &up_pin[pi - 1] : &dn_pin[pi - 1];
    p->port->BSRR = level ? p->pin : ((uint32_t)p->pin << 16);
}

int pi_set_width(uint32_t h, uint32_t l)
{
    if (h < PI_WIDTH_MIN_NS || h > PI_WIDTH_MAX_NS ||
        l < PI_WIDTH_MIN_NS || l > PI_WIDTH_MAX_NS) return -1;
    high_ns = h;
    low_ns = l;
    return 0;
}

void pi_get_width(uint32_t *h, uint32_t *l)
{
    *h = high_ns;
    *l = low_ns;
}
