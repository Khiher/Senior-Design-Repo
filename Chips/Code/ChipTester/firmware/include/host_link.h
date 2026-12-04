/* host_link.h - line-based serial link to the host PC (USART2 -> ST-LINK VCP).
 *
 * Received bytes go into an interrupt-driven ring buffer, so nothing is lost while a
 * command (e.g. a long EOM window) is running. Replies are sent blocking, one line at
 * a time, terminated with CR LF.
 */
#ifndef HOST_LINK_H
#define HOST_LINK_H

#include <stddef.h>

#define HOST_LINE_MAX  96

void host_init(void);
int  host_read_line(char *buf, size_t size);   /* 1 = complete line in buf, 0 = not yet,
                                                  -1 = line too long (discarded) */
int  host_rx_pending(void);                    /* bytes waiting */
void host_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
