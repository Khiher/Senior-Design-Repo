/* pi.c - phase-interpolator stepping: SHIFT pulses with a DIR level per PI. */
#include "pi.h"
#include "board.h"

typedef struct { GPIO_TypeDef *port; uint16_t pin; } pin_t;

static const pin_t shift_pin[PI_COUNT] = { { PI_E_SHIFT_PORT, PI_E_SHIFT_PIN },
                                           { PI_L_SHIFT_PORT, PI_L_SHIFT_PIN } };
static const pin_t dir_pin[PI_COUNT]   = { { PI_E_DIR_PORT, PI_E_DIR_PIN },
                                           { PI_L_DIR_PORT, PI_L_DIR_PIN } };

static int32_t  position[PI_COUNT];
static uint32_t high_ns = PI_WIDTH_DEFAULT_NS;
static uint32_t low_ns  = PI_WIDTH_DEFAULT_NS;

static void write(const pin_t *p, int level)
{
    p->port->BSRR = level ? p->pin : ((uint32_t)p->pin << 16);
}

/* Set DIR, wait one low time (DIR setup before the first rising edge), then send n
 * SHIFT pulses. DIR is left at the "up" level afterwards so the idle state is fixed.
 * Interrupts can only stretch a pulse, which is harmless for an edge-triggered input. */
static void step(int pi, int down, uint32_t n)
{
    const pin_t *sh = &shift_pin[pi - 1], *dir = &dir_pin[pi - 1];
    if (n == 0) return;
    write(sh, 0);
    write(dir, down ? PI_DIR_DOWN_LEVEL : !PI_DIR_DOWN_LEVEL);
    board_delay_ns(low_ns);
    while (n--) {
        write(sh, 1);
        board_delay_ns(high_ns);
        write(sh, 0);
        board_delay_ns(low_ns);
    }
    write(dir, !PI_DIR_DOWN_LEVEL);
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
        HAL_GPIO_WritePin(shift_pin[i].port, shift_pin[i].pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(dir_pin[i].port, dir_pin[i].pin,
                          PI_DIR_DOWN_LEVEL ? GPIO_PIN_RESET : GPIO_PIN_SET);   /* "up" */
        g.Pin = shift_pin[i].pin; HAL_GPIO_Init(shift_pin[i].port, &g);
        g.Pin = dir_pin[i].pin;   HAL_GPIO_Init(dir_pin[i].port, &g);
        position[i] = 0;
    }
}

uint32_t pi_up(int pi, uint32_t n)
{
    if (!pi_valid(pi)) return 0;
    uint32_t room = (uint32_t)(PI_POS_MAX - position[pi - 1]);
    if (n > room) n = room;
    step(pi, 0, n);
    position[pi - 1] += (int32_t)n;
    return n;
}

uint32_t pi_down(int pi, uint32_t n)
{
    if (!pi_valid(pi)) return 0;
    uint32_t room = (uint32_t)position[pi - 1];
    if (n > room) n = room;
    step(pi, 1, n);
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
    step(pi, 1, PI_RESET_PULSES);
    position[pi - 1] = 0;
}

int32_t pi_position(int pi)
{
    return pi_valid(pi) ? position[pi - 1] : -1;
}

void pi_set_pin(int pi, int shift, int level)
{
    if (!pi_valid(pi)) return;
    write(shift ? &shift_pin[pi - 1] : &dir_pin[pi - 1], level);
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
