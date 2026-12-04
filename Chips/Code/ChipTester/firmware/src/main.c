/**
 * NUCLEO-L152RE chip tester firmware (CHIPS-CTRL 2.2).
 *
 *   board.h      pinout, defaults, clocks          dac.c   comparator levels
 *   pi.c         Early/Late PI SHIFT + DIR         eom.c   Early/Late error counters
 *   host_link.c  serial line I/O                   commands.c  protocol
 *
 * Startup: clocks -> PI outputs low -> wait for the chip -> 8 down steps on each PI
 *          -> DAC defaults -> EOM counters -> serial link -> "READY".
 */
#include "board.h"
#include "commands.h"
#include "dac.h"
#include "eom.h"
#include "host_link.h"
#include "pi.h"

int main(void)
{
    board_init();

    pi_init();                       /* SHIFT outputs low before anything else */
    HAL_Delay(CHIP_STARTUP_MS);
    dac_init();
    cmd_apply_defaults();            /* PI resets + DAC_HI 1.6 V / DAC_LO 0.2 V */

    eom_init();
    host_init();
    host_printf("READY");

    char line[HOST_LINE_MAX];
    while (1) {
        int r = host_read_line(line, sizeof line);
        if (r > 0)      cmd_execute(line);
        else if (r < 0) host_printf("ERR LINE_TOO_LONG");
    }
}
