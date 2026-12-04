/* commands.c - parse and execute host commands (protocol in commands.h). */
#include "commands.h"
#include "board.h"
#include "dac.h"
#include "eom.h"
#include "host_link.h"
#include "pi.h"
#include <ctype.h>
#include <string.h>

#define MAX_ARGS 6

typedef void (*handler_t)(int argc, char **argv);

typedef struct {
    const char *name;
    handler_t   fn;
} command_t;

/* ------------------------------------------------------------ parsing */

/* Strict unsigned decimal: the whole token must be digits. */
static int parse_u32(const char *s, uint32_t *out)
{
    if (!s || !*s) return 0;
    uint64_t v = 0;
    for (; *s; s++) {
        if (!isdigit((unsigned char)*s)) return 0;
        v = v * 10u + (uint64_t)(*s - '0');
        if (v > 0xFFFFFFFFu) return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

/* "1"/"E"/"EARLY" -> 1, "2"/"L"/"LATE" -> 2, else 0 */
static int parse_pi(const char *s)
{
    if (!s) return 0;
    if (!strcmp(s, "1") || !strcmp(s, "E") || !strcmp(s, "EARLY")) return PI_EARLY;
    if (!strcmp(s, "2") || !strcmp(s, "L") || !strcmp(s, "LATE"))  return PI_LATE;
    return 0;
}

/* "A"/"HI"/"HIGH" -> DAC_HI, "B"/"LO"/"LOW" -> DAC_LO, else -1 */
static int parse_dac(const char *s)
{
    if (!s) return -1;
    if (!strcmp(s, "A") || !strcmp(s, "HI") || !strcmp(s, "HIGH")) return DAC_HI;
    if (!strcmp(s, "B") || !strcmp(s, "LO") || !strcmp(s, "LOW"))  return DAC_LO;
    return -1;
}

/* newlib-nano printf has no %llu */
static char *u64_str(char *buf, uint64_t v)
{
    char tmp[21];
    int n = 0;
    do { tmp[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
    return buf;
}

static void reply_pi(int pi)
{
    host_printf("OK PI%d=%ld", pi, (long)pi_position(pi));
}

/* ----------------------------------------------------------- handlers */

static void do_id(int argc, char **argv)
{
    (void)argc; (void)argv;
    host_printf("OK " FW_NAME " " FW_VERSION);
}

static void do_status(int argc, char **argv)
{
    uint32_t wh, wl;
    (void)argc; (void)argv;
    pi_get_width(&wh, &wl);
    host_printf("OK PI1=%ld PI2=%ld DACA=%lu DACB=%lu EARLY=%d LATE=%d WH=%lu WL=%lu",
                (long)pi_position(PI_EARLY), (long)pi_position(PI_LATE),
                (unsigned long)dac_get_mv(DAC_HI), (unsigned long)dac_get_mv(DAC_LO),
                eom_early_level(), eom_late_level(),
                (unsigned long)wh, (unsigned long)wl);
}

static void do_dac(int argc, char **argv)
{
    int ch = parse_dac(argc > 1 ? argv[1] : NULL);
    uint32_t mv;
    if (ch < 0 || argc < 3)          { host_printf("ERR USAGE DAC <A|B> <mV>"); return; }
    if (!parse_u32(argv[2], &mv) || mv > DAC_MAX_MV) { host_printf("ERR BAD_MV"); return; }
    host_printf("OK %lu", (unsigned long)dac_set_mv((dac_ch_t)ch, mv));
}

static void do_step(int argc, char **argv)          /* UP / DN */
{
    int pi = parse_pi(argc > 1 ? argv[1] : NULL);
    uint32_t n = 1;
    if (!pi)                                         { host_printf("ERR BAD_PI"); return; }
    if (argc > 2 && (!parse_u32(argv[2], &n) || n == 0 || n > PI_STEPS)) {
        host_printf("ERR BAD_COUNT"); return;
    }
    if (argv[0][0] == 'U') pi_up(pi, n); else pi_down(pi, n);
    reply_pi(pi);
}

static void do_goto(int argc, char **argv)
{
    int pi = parse_pi(argc > 1 ? argv[1] : NULL);
    uint32_t pos;
    if (!pi)                                         { host_printf("ERR BAD_PI"); return; }
    if (argc < 3 || !parse_u32(argv[2], &pos) || pos > PI_POS_MAX) {
        host_printf("ERR BAD_POS"); return;
    }
    pi_goto(pi, (int32_t)pos);
    reply_pi(pi);
}

static void do_rst(int argc, char **argv)
{
    if (argc > 1) {
        int pi = parse_pi(argv[1]);
        if (!pi) { host_printf("ERR BAD_PI"); return; }
        pi_reset(pi);
    } else {
        pi_reset(PI_EARLY);
        pi_reset(PI_LATE);
    }
    host_printf("OK");
}

static void do_eom(int argc, char **argv)
{
    uint32_t ms = EOM_DEFAULT_MS;
    eom_result_t r;
    char e[24], l[24];
    if (argc > 1 && (!parse_u32(argv[1], &ms) || ms == 0 || ms > EOM_MAX_MS)) {
        host_printf("ERR BAD_MS"); return;
    }
    eom_measure(ms, &r);
    host_printf("OK %s %s %lu", u64_str(e, r.early_errors), u64_str(l, r.late_errors),
                (unsigned long)r.window_us);
}

static void do_lvl(int argc, char **argv)
{
    (void)argc; (void)argv;
    host_printf("OK %d %d", eom_early_level(), eom_late_level());
}

static void do_pin(int argc, char **argv)
{
    static const char *const names[] = { "SH1", "DIR1", "SH2", "DIR2" };
    int idx = -1;
    for (int i = 0; i < 4 && argc > 1; i++) if (!strcmp(argv[1], names[i])) idx = i;
    if (idx < 0 || argc < 3 || (strcmp(argv[2], "0") && strcmp(argv[2], "1"))) {
        host_printf("ERR USAGE PIN <SH1|DIR1|SH2|DIR2> <0|1>"); return;
    }
    pi_set_pin(idx / 2 + 1, (idx % 2) == 0, argv[2][0] == '1');
    host_printf("OK");
}

static void do_width(int argc, char **argv)
{
    uint32_t h, l;
    if (strcmp(argv[0], "WIDTH?") != 0) {
        if (argc < 2 || !parse_u32(argv[1], &h)) {
            host_printf("ERR USAGE WIDTH <high_ns> [low_ns]"); return;
        }
        l = h;
        if (argc > 2 && !parse_u32(argv[2], &l)) { host_printf("ERR BAD_WIDTH"); return; }
        if (pi_set_width(h, l) != 0)              { host_printf("ERR BAD_WIDTH"); return; }
    }
    pi_get_width(&h, &l);
    host_printf("OK %lu %lu", (unsigned long)h, (unsigned long)l);
}

static void do_defaults(int argc, char **argv)
{
    (void)argc; (void)argv;
    cmd_apply_defaults();
    host_printf("OK");
}

static void do_help(int argc, char **argv);

static const command_t commands[] = {
    { "ID",       do_id },
    { "STATUS",   do_status },
    { "DAC",      do_dac },
    { "UP",       do_step },
    { "DN",       do_step },
    { "GOTO",     do_goto },
    { "RST",      do_rst },
    { "EOM",      do_eom },
    { "LVL",      do_lvl },
    { "PIN",      do_pin },
    { "WIDTH",    do_width },
    { "WIDTH?",   do_width },
    { "DEFAULTS", do_defaults },
    { "HELP",     do_help },
};
#define N_COMMANDS (sizeof commands / sizeof commands[0])

static void do_help(int argc, char **argv)
{
    char buf[120];
    size_t n = 0;
    (void)argc; (void)argv;
    for (size_t i = 0; i < N_COMMANDS && n + 10 < sizeof buf; i++) {
        size_t len = strlen(commands[i].name);
        if (n) buf[n++] = ' ';
        memcpy(buf + n, commands[i].name, len);
        n += len;
    }
    buf[n] = '\0';
    host_printf("OK %s", buf);
}

/* --------------------------------------------------------- public API */

void cmd_apply_defaults(void)
{
    for (int pi = 1; pi <= PI_COUNT; pi++) {
        pi_set_pin(pi, 1, 0);
        pi_set_pin(pi, 0, 0);
    }
    pi_set_width(PI_WIDTH_DEFAULT_NS, PI_WIDTH_DEFAULT_NS);
    pi_reset(PI_EARLY);
    pi_reset(PI_LATE);
    dac_set_mv(DAC_HI, DAC_HI_DEFAULT_MV);
    dac_set_mv(DAC_LO, DAC_LO_DEFAULT_MV);
}

void cmd_execute(char *line)
{
    char *argv[MAX_ARGS];
    int argc = 0;

    for (char *p = line; *p; p++) *p = (char)toupper((unsigned char)*p);
    for (char *tok = strtok(line, " \t"); tok && argc < MAX_ARGS; tok = strtok(NULL, " \t"))
        argv[argc++] = tok;
    if (argc == 0) return;

    for (size_t i = 0; i < N_COMMANDS; i++) {
        if (!strcmp(argv[0], commands[i].name)) {
            commands[i].fn(argc, argv);
            return;
        }
    }
    host_printf("ERR UNKNOWN");
}
