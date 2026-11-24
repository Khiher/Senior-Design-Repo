/**
 * NUCLEO-L152RE chip controller: DAC bias levels, phase-interpolator stepping,
 * EOM error capture (2 analog inputs stored in RAM), and a text command interface
 * for a host GUI.
 *
 * Pinout (Arduino header names; all at 3.3 V, level shifters on the chip board):
 *   DAC_A    PA4  A2    analog out, 1.6 V default
 *   DAC_B    PA5  D13   analog out, 0.2 V default (also LED LD2, which is unused)
 *   PI1_UP   PB10 D6    digital out  (SHIFT up,   PI 1)
 *   PI1_DN   PA8  D7    digital out  (SHIFT down, PI 1)
 *   PI2_UP   PA9  D8    digital out  (SHIFT up,   PI 2)
 *   PI2_DN   PC7  D9    digital out  (SHIFT down, PI 2)
 *   EOM1     PA0  A0    analog in   (ADC_IN0, 0..3.3 V)
 *   EOM2     PA1  A1    analog in   (ADC_IN1, 0..3.3 V)
 *   Host     PA2/PA3    USART2 -> ST-LINK virtual COM port, 115200 8N1
 *
 * Startup: clocks -> PI outputs low -> wait for the chip -> 8 DN pulses on each PI
 *          -> DAC levels -> EOM ADC -> "READY" on the serial port.
 *
 * Commands (one per line, case-insensitive, replies start with OK or ERR):
 *   ID                  OK CHIPS-CTRL 1.0
 *   STATUS              OK PI1=<pos> PI2=<pos> DACA=<mV> DACB=<mV> EOM=<IDLE|BUSY|DONE>
 *                          STREAM=<period_ms, 0 = off>
 *   UP <1|2> [n]        pulse PI up n times (default 1)       -> OK PI<x>=<pos>
 *   DN <1|2> [n]        pulse PI down n times (default 1)     -> OK PI<x>=<pos>
 *   RST [1|2]           8 DN pulses (both PIs if omitted)     -> OK
 *   EOM                 read both EOM inputs now (16-sample average)
 *                                                             -> OK <eom1_mV> <eom2_mV>
 *   CAP <rate_hz> <n>   start storing n sample pairs (n <= 8192, rate <= 100 kHz)
 *                                                             -> OK <actual_rate_hz>
 *   CAP?                capture progress                      -> OK BUSY <done> <n>
 *                                                                OK DONE <n> | OK IDLE
 *   DUMP [start] [cnt]  stored samples in mV: OK <cnt>, then cnt lines
 *                       "<eom1_mV> <eom2_mV>", then END (defaults: all)
 *   STATS               over the stored capture
 *                       -> OK <n> <avg1> <min1> <max1> <avg2> <min2> <max2>  (mV)
 *   DAC <A|B> <mV>      set a DAC output (0..3300 mV)         -> OK <code>
 *
 * Manual GPIO control
 *   PIN <UP1|DN1|UP2|DN2> <0|1>   hold a SHIFT pin low/high (position not tracked)
 *                                                             -> OK
 *   WIDTH <high_ns> [low_ns]      SHIFT pulse width, 100 ns .. 1 ms (low defaults to high)
 *                                                             -> OK <high_ns> <low_ns>
 *   WIDTH?                        -> OK <high_ns> <low_ns>
 *
 * Error counting (a sample is an error when it is above the channel's threshold)
 *   THR <1|2|ALL> <mV>  set the error threshold (default 1650) -> OK <thr1_mV> <thr2_mV>
 *   THR?                -> OK <thr1_mV> <thr2_mV>
 *   ECNT [n] [rate_hz]  one burst (default 1000 @ 100 kHz, n <= 2048)
 *                       -> OK <n> <err1> <err2> <avg1> <min1> <max1> <avg2> <min2> <max2>
 *   STREAM <period_ms> [n] [rate_hz]
 *                       repeat a burst every period_ms and send, unprompted:
 *                       S <seq> <ms> <n> <err1> <err2> <avg1_mV> <avg2_mV>
 *                       Lines start with "S " so a GUI can tell them from replies.
 *                       Other commands keep working while streaming.
 *   STREAM 0            stop                                  -> OK
 *
 *   HELP                command list
 */
#include "stm32l1xx_hal.h"
#include "pi.h"
#include "eom.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define VDDA_MV             3300u
#define DAC_A_DEFAULT_MV    1600u
#define DAC_B_DEFAULT_MV    200u
#define CHIP_STARTUP_MS     10u      /* let the chip's clock start before resetting PIs */
#define PI_MAX_PULSES       1000u    /* per command */
#define LINE_MAX            64
#define RX_BUF_SIZE         256u     /* power of two */
#define THR_DEFAULT_MV      1650u
#define ECNT_DEFAULT_N      1000u
#define ECNT_DEFAULT_RATE   100000u
#define STREAM_MIN_GAP_MS   5u       /* extra time per period for sending the line */

DAC_HandleTypeDef  hdac;
UART_HandleTypeDef huart2;

static uint32_t dac_mv[2];
static uint32_t thr_mv[2] = { THR_DEFAULT_MV, THR_DEFAULT_MV };

/* Serial RX ring buffer, filled by USART2_IRQHandler */
static volatile uint8_t  rx_buf[RX_BUF_SIZE];
static volatile uint32_t rx_head, rx_tail;

/* Streaming */
static struct {
    uint32_t period_ms, n, rate, seq, next, t0;
} stream;

static void clock_init(void);
static void dac_init(void);
static uint32_t dac_set_mv(int ch, uint32_t mv);
static void uart_init(void);
static void reply(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void handle_line(char *line);
static uint32_t code_to_mv(uint32_t code) { return (code * VDDA_MV + 2047u) / 4095u; }
static uint16_t mv_to_code(uint32_t mv)   { uint32_t c = (mv * 4095u + VDDA_MV / 2u) / VDDA_MV;
                                            return (uint16_t)(c > 4095u ? 4095u : c); }
static void stream_tick(void);
void Error_Handler(void);

int main(void)
{
    HAL_Init();
    clock_init();

    pi_init();                       /* outputs low before anything else */
    HAL_Delay(CHIP_STARTUP_MS);
    pi_reset(1);
    pi_reset(2);

    dac_init();
    dac_set_mv(0, DAC_A_DEFAULT_MV);
    dac_set_mv(1, DAC_B_DEFAULT_MV);

    eom_init();
    uart_init();
    reply("READY");

    char line[LINE_MAX];
    size_t len = 0;

    while (1) {
        eom_poll(NULL);                           /* finishes captures in the background */
        stream_tick();
        if (rx_head == rx_tail) continue;
        char c = (char)rx_buf[rx_tail];
        rx_tail = (rx_tail + 1u) & (RX_BUF_SIZE - 1u);

        if (c == '\r' || c == '\n') {
            if (len) {
                line[len] = '\0';
                handle_line(line);
                len = 0;
            }
        } else if (len < LINE_MAX - 1) {
            line[len++] = c;
        } else {
            len = 0;                              /* overlong line: drop it */
            reply("ERR LINE_TOO_LONG");
        }
    }
}

/* ------------------------------------------------------------- commands */

static int parse_pi(const char *s)
{
    if (!s) return 0;
    int v = atoi(s);
    return (v >= 1 && v <= PI_COUNT) ? v : 0;
}

static void handle_line(char *line)
{
    for (char *p = line; *p; p++) *p = (char)toupper((unsigned char)*p);

    char *cmd = strtok(line, " \t");
    char *a1  = strtok(NULL, " \t");
    char *a2  = strtok(NULL, " \t");
    char *a3  = strtok(NULL, " \t");
    if (!cmd) return;

    if (!strcmp(cmd, "ID")) {
        reply("OK CHIPS-CTRL 1.0");

    } else if (!strcmp(cmd, "STATUS")) {
        static const char *const st_name[] = { "IDLE", "BUSY", "DONE" };
        reply("OK PI1=%ld PI2=%ld DACA=%lu DACB=%lu EOM=%s STREAM=%lu",
              (long)pi_position(1), (long)pi_position(2),
              (unsigned long)dac_mv[0], (unsigned long)dac_mv[1], st_name[eom_poll(NULL)],
              (unsigned long)stream.period_ms);

    } else if (!strcmp(cmd, "UP") || !strcmp(cmd, "DN")) {
        int pi = parse_pi(a1);
        uint32_t n = a2 ? strtoul(a2, NULL, 10) : 1u;
        if (!pi)                         { reply("ERR BAD_PI"); return; }
        if (n == 0 || n > PI_MAX_PULSES) { reply("ERR BAD_COUNT"); return; }
        if (cmd[0] == 'U') pi_up(pi, n); else pi_down(pi, n);
        reply("OK PI%d=%ld", pi, (long)pi_position(pi));

    } else if (!strcmp(cmd, "RST")) {
        if (a1) {
            int pi = parse_pi(a1);
            if (!pi) { reply("ERR BAD_PI"); return; }
            pi_reset(pi);
        } else {
            pi_reset(1);
            pi_reset(2);
        }
        reply("OK");

    } else if (!strcmp(cmd, "EOM")) {
        uint16_t c1, c2;
        if (eom_read_now(&c1, &c2) != 0) { reply("ERR BUSY"); return; }
        reply("OK %lu %lu", (unsigned long)code_to_mv(c1), (unsigned long)code_to_mv(c2));

    } else if (!strcmp(cmd, "CAP")) {
        uint32_t rate = a1 ? strtoul(a1, NULL, 10) : 0;
        uint32_t n    = a2 ? strtoul(a2, NULL, 10) : 0;
        uint32_t actual;
        int r = eom_start(rate, n, &actual);
        if      (r == -1) reply("ERR BUSY");
        else if (r == -2) reply("ERR BAD_RATE");
        else if (r == -3) reply("ERR BAD_COUNT");
        else if (r != 0)  reply("ERR ADC");
        else              reply("OK %lu", (unsigned long)actual);

    } else if (!strcmp(cmd, "CAP?")) {
        uint32_t done;
        eom_state_t st = eom_poll(&done);
        if (st == EOM_BUSY) {
            reply("OK BUSY %lu %lu", (unsigned long)done, (unsigned long)eom_requested());
        } else if (st == EOM_DONE) {
            reply("OK DONE %lu", (unsigned long)eom_count());
        } else {
            reply("OK IDLE");
        }

    } else if (!strcmp(cmd, "DUMP")) {
        uint32_t n = eom_count();
        uint32_t start = a1 ? strtoul(a1, NULL, 10) : 0;
        uint32_t cnt   = a2 ? strtoul(a2, NULL, 10) : n;
        if (!n)                       { reply("ERR NO_DATA"); return; }
        if (start >= n)               { reply("ERR BAD_START"); return; }
        if (cnt > n - start) cnt = n - start;
        reply("OK %lu", (unsigned long)cnt);
        for (uint32_t i = start; i < start + cnt; i++) {
            uint16_t c1, c2;
            eom_sample(i, &c1, &c2);
            reply("%lu %lu", (unsigned long)code_to_mv(c1), (unsigned long)code_to_mv(c2));
        }
        reply("END");

    } else if (!strcmp(cmd, "STATS")) {
        uint32_t n = eom_count();
        uint32_t sum[2] = {0, 0};
        uint16_t mn[2] = {0xFFFF, 0xFFFF}, mx[2] = {0, 0};
        if (!n) { reply("ERR NO_DATA"); return; }
        for (uint32_t i = 0; i < n; i++) {
            uint16_t c[2];
            eom_sample(i, &c[0], &c[1]);
            for (int k = 0; k < 2; k++) {
                sum[k] += c[k];
                if (c[k] < mn[k]) mn[k] = c[k];
                if (c[k] > mx[k]) mx[k] = c[k];
            }
        }
        reply("OK %lu %lu %lu %lu %lu %lu %lu", (unsigned long)n,
              (unsigned long)code_to_mv((sum[0] + n / 2) / n),
              (unsigned long)code_to_mv(mn[0]), (unsigned long)code_to_mv(mx[0]),
              (unsigned long)code_to_mv((sum[1] + n / 2) / n),
              (unsigned long)code_to_mv(mn[1]), (unsigned long)code_to_mv(mx[1]));

    } else if (!strcmp(cmd, "DAC")) {
        int ch = (a1 && a1[0] == 'A' && !a1[1]) ? 0 : (a1 && a1[0] == 'B' && !a1[1]) ? 1 : -1;
        if (ch < 0 || !a2) { reply("ERR USAGE: DAC <A|B> <mV>"); return; }
        uint32_t mv = strtoul(a2, NULL, 10);
        if (mv > VDDA_MV)  { reply("ERR BAD_MV"); return; }
        reply("OK %lu", (unsigned long)dac_set_mv(ch, mv));

    } else if (!strcmp(cmd, "PIN")) {
        static const char *const names[] = { "UP1", "DN1", "UP2", "DN2" };
        int idx = -1;
        for (int i = 0; i < 4 && a1; i++) if (!strcmp(a1, names[i])) idx = i;
        if (idx < 0 || !a2 || (strcmp(a2, "0") && strcmp(a2, "1"))) {
            reply("ERR USAGE: PIN <UP1|DN1|UP2|DN2> <0|1>"); return;
        }
        pi_set_pin(idx / 2 + 1, (idx % 2) == 0, a2[0] == '1');
        reply("OK");

    } else if (!strcmp(cmd, "WIDTH") || !strcmp(cmd, "WIDTH?")) {
        uint32_t h, l;
        if (cmd[5] != '?') {
            if (!a1) { reply("ERR USAGE: WIDTH <high_ns> [low_ns]"); return; }
            h = strtoul(a1, NULL, 10);
            l = a2 ? strtoul(a2, NULL, 10) : h;
            if (pi_set_width(h, l) != 0) { reply("ERR BAD_WIDTH"); return; }
        }
        pi_get_width(&h, &l);
        reply("OK %lu %lu", (unsigned long)h, (unsigned long)l);

    } else if (!strcmp(cmd, "THR") || !strcmp(cmd, "THR?")) {
        if (cmd[3] != '?') {
            int ch = !a1 ? -1 : !strcmp(a1, "1") ? 0 : !strcmp(a1, "2") ? 1 : !strcmp(a1, "ALL") ? 2 : -1;
            if (ch < 0 || !a2) { reply("ERR USAGE: THR <1|2|ALL> <mV>"); return; }
            uint32_t mv = strtoul(a2, NULL, 10);
            if (mv > VDDA_MV)  { reply("ERR BAD_MV"); return; }
            if (ch != 1) thr_mv[0] = mv;
            if (ch != 0) thr_mv[1] = mv;
        }
        reply("OK %lu %lu", (unsigned long)thr_mv[0], (unsigned long)thr_mv[1]);

    } else if (!strcmp(cmd, "ECNT")) {
        uint32_t n    = a1 ? strtoul(a1, NULL, 10) : ECNT_DEFAULT_N;
        uint32_t rate = a2 ? strtoul(a2, NULL, 10) : ECNT_DEFAULT_RATE;
        uint16_t thr[2] = { mv_to_code(thr_mv[0]), mv_to_code(thr_mv[1]) };
        eom_burst_t b;
        int r = eom_burst(n, rate, thr, &b);
        if      (r == -1) reply("ERR BUSY");
        else if (r == -2) reply("ERR BAD_ARGS");
        else if (r != 0)  reply("ERR ADC");
        else reply("OK %lu %lu %lu %lu %lu %lu %lu %lu %lu", (unsigned long)b.n,
                   (unsigned long)b.errors[0], (unsigned long)b.errors[1],
                   (unsigned long)code_to_mv(b.avg[0]), (unsigned long)code_to_mv(b.min[0]),
                   (unsigned long)code_to_mv(b.max[0]),
                   (unsigned long)code_to_mv(b.avg[1]), (unsigned long)code_to_mv(b.min[1]),
                   (unsigned long)code_to_mv(b.max[1]));

    } else if (!strcmp(cmd, "STREAM")) {
        uint32_t period = (a1 && strcmp(a1, "OFF")) ? strtoul(a1, NULL, 10) : 0;
        uint32_t n      = a2 ? strtoul(a2, NULL, 10) : ECNT_DEFAULT_N;
        uint32_t rate   = a3 ? strtoul(a3, NULL, 10) : ECNT_DEFAULT_RATE;
        if (period == 0) { stream.period_ms = 0; reply("OK"); return; }
        if (n == 0 || n > EOM_BURST_MAX || rate == 0 || rate > EOM_MAX_RATE_HZ) {
            reply("ERR BAD_ARGS"); return;
        }
        uint32_t burst_ms = (n * 1000u + rate - 1u) / rate;
        if (period < burst_ms + STREAM_MIN_GAP_MS) {
            reply("ERR PERIOD_TOO_SHORT %lu", (unsigned long)(burst_ms + STREAM_MIN_GAP_MS));
            return;
        }
        stream.n = n; stream.rate = rate; stream.seq = 0;
        stream.t0 = stream.next = HAL_GetTick();
        stream.period_ms = period;
        reply("OK");

    } else if (!strcmp(cmd, "HELP")) {
        reply("OK ID STATUS UP DN RST EOM CAP CAP? DUMP STATS DAC PIN WIDTH THR ECNT STREAM");

    } else {
        reply("ERR UNKNOWN");
    }
}

static void reply(const char *fmt, ...)
{
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';
    HAL_UART_Transmit(&huart2, (uint8_t *)buf, (uint16_t)n, 100);
}

/* --------------------------------------------------------------- stream */

static void stream_tick(void)
{
    if (!stream.period_ms) return;
    uint32_t now = HAL_GetTick();
    if ((int32_t)(now - stream.next) < 0) return;
    stream.next += stream.period_ms;
    if ((int32_t)(now - stream.next) >= 0) stream.next = now + stream.period_ms;  /* fell behind */

    uint16_t thr[2] = { mv_to_code(thr_mv[0]), mv_to_code(thr_mv[1]) };
    eom_burst_t b;
    if (eom_burst(stream.n, stream.rate, thr, &b) != 0) return;   /* CAP running: skip */
    reply("S %lu %lu %lu %lu %lu %lu %lu", (unsigned long)stream.seq++,
          (unsigned long)(now - stream.t0), (unsigned long)b.n,
          (unsigned long)b.errors[0], (unsigned long)b.errors[1],
          (unsigned long)code_to_mv(b.avg[0]), (unsigned long)code_to_mv(b.avg[1]));
}

/* ------------------------------------------------------------------ DAC */

/* VOUT = VDDA * code / 4095 (VREF+ is tied to VDDA on LQFP64).
 * Buffered output range is 0.2 V .. VDDA - 0.2 V. */
static uint32_t dac_set_mv(int ch, uint32_t mv)
{
    uint32_t code = (mv * 4095u + VDDA_MV / 2u) / VDDA_MV;
    if (code > 4095u) code = 4095u;
    HAL_DAC_SetValue(&hdac, ch ? DAC_CHANNEL_2 : DAC_CHANNEL_1, DAC_ALIGN_12B_R, code);
    dac_mv[ch ? 1 : 0] = mv;
    return code;
}

static void dac_init(void)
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
}

void HAL_DAC_MspInit(DAC_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_DAC_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();

    g.Pin = GPIO_PIN_4 | GPIO_PIN_5;
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &g);
}

/* ----------------------------------------------------------------- UART */

static void uart_init(void)
{
    huart2.Instance = USART2;
    huart2.Init.BaudRate = 115200;
    huart2.Init.WordLength = UART_WORDLENGTH_8B;
    huart2.Init.StopBits = UART_STOPBITS_1;
    huart2.Init.Parity = UART_PARITY_NONE;
    huart2.Init.Mode = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart2) != HAL_OK) Error_Handler();

    /* RX by interrupt into the ring buffer; TX stays blocking (HAL_UART_Transmit) */
    __HAL_UART_ENABLE_IT(&huart2, UART_IT_RXNE);
    HAL_NVIC_SetPriority(USART2_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

void USART2_IRQHandler(void)
{
    uint32_t sr = USART2->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t c = (uint8_t)USART2->DR;            /* SR then DR read clears ORE too */
        uint32_t next = (rx_head + 1u) & (RX_BUF_SIZE - 1u);
        if (next != rx_tail) { rx_buf[rx_head] = c; rx_head = next; }  /* drop if full */
    }
}

void HAL_UART_MspInit(UART_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};

    if (h->Instance != USART2) return;
    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();

    g.Pin = GPIO_PIN_2 | GPIO_PIN_3;     /* PA2 TX, PA3 RX -> ST-LINK VCP */
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF7_USART2;
    HAL_GPIO_Init(GPIOA, &g);
}

/* --------------------------------------------------------------- clocks */

static void clock_init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    while (__HAL_PWR_GET_FLAG(PWR_FLAG_VOS) != RESET) { }  /* required, see RM0038 */

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;
    osc.PLL.PLLMUL = RCC_PLL_MUL6;   /* 96 MHz VCO */
    osc.PLL.PLLDIV = RCC_PLL_DIV3;   /* 32 MHz SYSCLK */
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_1) != HAL_OK) Error_Handler();
}

void Error_Handler(void)
{
    __disable_irq();
    while (1) { }
}
