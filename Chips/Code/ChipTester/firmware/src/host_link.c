/* host_link.c - USART2 line I/O with an interrupt-driven receive buffer. */
#include "host_link.h"
#include "board.h"
#include <stdarg.h>
#include <stdio.h>

#define RX_SIZE 256u                    /* power of two */

static UART_HandleTypeDef huart2;
static volatile uint8_t  rx_buf[RX_SIZE];
static volatile uint32_t rx_head, rx_tail;

static char   line[HOST_LINE_MAX];
static size_t line_len;
static int    line_overflow;

void HAL_UART_MspInit(UART_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};

    if (h->Instance != USART2) return;
    __HAL_RCC_USART2_CLK_ENABLE();
    g.Pin = HOST_TX_PIN | HOST_RX_PIN;
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF7_USART2;
    HAL_GPIO_Init(HOST_PORT, &g);
}

void USART2_IRQHandler(void)
{
    uint32_t sr = USART2->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t c = (uint8_t)(USART2->DR & 0xFF);   /* reading DR clears RXNE and ORE */
        uint32_t next = (rx_head + 1u) & (RX_SIZE - 1u);
        if (next != rx_tail) {                      /* drop the byte if the buffer is full */
            rx_buf[rx_head] = c;
            rx_head = next;
        }
    }
}

void host_init(void)
{
    huart2.Instance = USART2;
    huart2.Init.BaudRate = HOST_BAUD;
    huart2.Init.WordLength = UART_WORDLENGTH_8B;
    huart2.Init.StopBits = UART_STOPBITS_1;
    huart2.Init.Parity = UART_PARITY_NONE;
    huart2.Init.Mode = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart2) != HAL_OK) Error_Handler();

    rx_head = rx_tail = 0;
    USART2->CR1 |= USART_CR1_RXNEIE;
    HAL_NVIC_SetPriority(USART2_IRQn, IRQ_PRIO_HOST_RX, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

int host_rx_pending(void)
{
    return (int)((rx_head - rx_tail) & (RX_SIZE - 1u));
}

static int rx_get(char *c)
{
    if (rx_tail == rx_head) return 0;
    *c = (char)rx_buf[rx_tail];
    rx_tail = (rx_tail + 1u) & (RX_SIZE - 1u);
    return 1;
}

int host_read_line(char *buf, size_t size)
{
    char c;
    while (rx_get(&c)) {
        if (c == '\r' || c == '\n') {
            if (line_overflow) {
                line_overflow = 0;
                line_len = 0;
                return -1;
            }
            if (line_len == 0) continue;           /* blank line / CRLF pair */
            size_t n = line_len < size - 1 ? line_len : size - 1;
            for (size_t i = 0; i < n; i++) buf[i] = line[i];
            buf[n] = '\0';
            line_len = 0;
            return 1;
        }
        if (line_len < HOST_LINE_MAX - 1) line[line_len++] = c;
        else line_overflow = 1;
    }
    return 0;
}

void host_printf(const char *fmt, ...)
{
    char buf[128];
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
