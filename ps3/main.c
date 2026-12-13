#include <iperf_config.h>

#include <io/pad.h>
#include <lv2/systime.h>
#include <net/netctl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sysutil/sysutil.h>
#include <unistd.h>

#include "iperf.h"
#include "iperf_api.h"
#include "screen.h"
#include "build_info.h"
#include "ui_font.h"
#include "ui_locale.h"

enum { LOG_ROWS = 7, LOG_LINE_BYTES = 384, CONTROLLERS = 7 };
enum field { DESTINATION, PORT_NUMBER, PROTOCOL, DURATION_SETTING, DIRECTION, LOG_SETTING, FIELD_COUNT };
enum status { READY, CLIENT, SERVER, STOPPING, COMPLETE, STOPPED, FAILED };

static const unsigned durations[] = {5, 10, 15, 30, 60};
static const char *const log_levels[] = { NULL, "INFO", "DEBUG", "TRACE" };
static const uint32_t background = 0x0c1421;
static const uint32_t panel = 0x172436;
static const uint32_t ink = 0xe4edf9;
static const uint32_t muted = 0xa8b8cc;
static const uint32_t accent = 0x60edbd;
static const uint32_t selected = 0x244b4c;
static const uint32_t error_color = 0xffb18b;
static const uint32_t face_blue = 0x9dbfff;
static const uint32_t face_pink = 0xf4afe0;
static const uint32_t face_red = 0xff969c;
static const uint32_t face_green = 0x77e8bc;
static const uint32_t button_fill = 0x263850;
static const uint32_t inactive = 0x8192ab;

static struct {
    char address[16];
    unsigned port;
    unsigned duration;
    bool udp;
    bool reverse;
    char role;
} settings = { "192.168.001.002", 5201, 1, false, false, 'c' };

static struct ps3_thread worker;
static atomic_bool worker_finished;
static atomic_int status = READY;
static bool worker_started, exit_requested, pad_connected;
static enum field field = DESTINATION;
static int digit;
static char local_ip[INET_ADDRSTRLEN] = "";
static uint16_t buttons[CONTROLLERS];
static enum ps3_log_level log_level = PS3_LOG_DEFAULT;
static int network_result, netctl_result;

static void log_environment(void)
{
    ps3_log(PS3_LOG_INFO, "%s build=%s revision=%s netInitialize=0x%08x netCtlInit=0x%08x local=%s port=%u",
            PACKAGE_STRING, PS3_BUILD_TYPE, PS3_BUILD_REV, (unsigned)network_result,
            (unsigned)netctl_result, local_ip[0] ? local_ip : "unavailable", settings.port);
    ps3_log_network_pool();
}

static sys_lwmutex_t log_mutex;
static char log_rows[LOG_ROWS][LOG_LINE_BYTES];
static char current_line[LOG_LINE_BYTES];
static int line_length, lines_written;
static unsigned log_revision;

static void commit_line(void)
{
    if (line_length && strspn(current_line, " -") != (size_t)line_length) {
        ui_format_report(current_line, log_rows[lines_written % LOG_ROWS], LOG_LINE_BYTES);
        lines_written++;
        log_revision++;
    }
    line_length = 0;
    current_line[0] = '\0';
}

static int log_write(void *cookie, const char *text, int size)
{
    (void)cookie;
    int saved_errno = errno;
    ps3_log_output(text, size);
    sysLwMutexLock(&log_mutex, 0);
    for (int pos = 0; pos < size; pos++) {
        if (text[pos] == '\n') {
            commit_line();
        } else if ((unsigned char)text[pos] >= ' ' && line_length < LOG_LINE_BYTES - 1) {
            current_line[line_length++] = text[pos];
            current_line[line_length] = '\0';
        }
    }
    sysLwMutexUnlock(&log_mutex);
    errno = saved_errno;
    return size;
}

static void log_message(const char *text)
{
    log_write(NULL, text, strlen(text));
    log_write(NULL, "\n", 1);
}

static void clear_log(void)
{
    sysLwMutexLock(&log_mutex, 0);
    lines_written = 0;
    line_length = 0;
    current_line[0] = '\0';
    log_revision++;
    sysLwMutexUnlock(&log_mutex);
}

static bool retry_listener(int error)
{
    return error == ENOBUFS || error == ENOMEM || error == EMFILE ||
           error == ENFILE || error == EAGAIN || error == EINTR ||
           error == ECONNABORTED || error == EBADF;
}

static void *run_iperf(void *arg)
{
    (void)arg;
    FILE *output = fwopen(NULL, log_write);
    struct iperf_test *test = NULL;
    int result = -1;
    if (!output) {
        log_message(ui_text(UI_OUTPUT_ERROR));
        goto finish;
    }
    setvbuf(output, NULL, _IONBF, 0);

    test = iperf_new_test();
    if (!test || iperf_defaults(test) != 0) {
        log_message(ui_text(UI_SETUP_ERROR));
        goto finish;
    }
    test->outfile = output;
    test->settings->domain = AF_INET;
    test->forceflush = 1;
    iperf_set_test_role(test, settings.role);
    iperf_set_test_server_port(test, settings.port);

    if (settings.role == 'c') {
        ps3_log_session();
        iperf_set_test_server_hostname(test, settings.address);
        iperf_set_test_duration(test, durations[settings.duration]);
        iperf_set_test_reverse(test, settings.reverse);
        if (settings.udp) {
            set_protocol(test, Pudp);
            iperf_set_test_blksize(test, 1200);
            iperf_set_test_rate(test, UDP_RATE);
        }
        ps3_log(PS3_LOG_INFO, "session start role=client peer=%s:%u protocol=%s streams=1 reverse=%d duration=%u block=%d window=%d mss=%d",
                settings.address, settings.port, settings.udp ? "UDP" : "TCP",
                settings.reverse, durations[settings.duration], test->settings->blksize,
                test->settings->socket_bufsize, test->settings->mss);
        result = iperf_run_client(test);
        if (result < 0 && !ps3_stop_requested())
            iperf_err(test, "%s", iperf_strerror(i_errno));
        ps3_log(PS3_LOG_INFO, "session end role=client result=%d stopped=%d", result, ps3_stop_requested());
    } else {
        unsigned consecutive_errors = 0;
        do {
            int64_t started = sysGetSystemTime();
            i_errno = 0;
            errno = 0;
            result = iperf_run_server(test);
            int error = errno;
            if (ps3_stop_requested())
                break;
            if (result < 0)
                iperf_err(test, "%s", iperf_strerror(i_errno));
            ps3_log_flush();
            if (result < -1) {
                if (!retry_listener(error) || ++consecutive_errors > 3)
                    break;
                ps3_log(PS3_LOG_INFO, "retry listener attempt=%u errno=%d i_errno=%d",
                        consecutive_errors, error, i_errno);
            } else {
                consecutive_errors = 0;
            }
            /* Keep the UI output open while resetting per-client state. */
            int listener = test->listener;
            test->outfile = stdout;
            iperf_reset_test(test);
            test->outfile = output;
            test->listener = listener;
            if (result < 0 && (result < -1 || sysGetSystemTime() - started < 250000)) {
                for (int i = 0; i < 5 && !ps3_stop_requested(); ++i)
                    usleep(50000);
            }
        } while (!ps3_stop_requested());
    }

finish:
    if (test) {
        if (test->listener >= 0)
            close(test->listener);
        iperf_free_test(test);
    }
    if (output)
        fclose(output);
    tmr_destroy();
    ps3_log_flush();
    atomic_store(&status, ps3_stop_requested() ? STOPPED : result < 0 ? FAILED : COMPLETE);
    atomic_store(&worker_finished, true);
    return NULL;
}

static bool refresh_local_ip(bool netctl_ready)
{
    char address[INET_ADDRSTRLEN] = "";
    union net_ctl_info info;
    if (netctl_ready && netCtlGetInfo(NET_CTL_INFO_IP_ADDRESS, &info) == 0)
        snprintf(address, sizeof(address), "%s", info.ip_address);
    bool changed = strcmp(address, local_ip) != 0;
    memcpy(local_ip, address, sizeof(local_ip));
    return changed;
}

static void request_stop(void)
{
    if (worker_started) {
        atomic_store(&status, STOPPING);
        ps3_set_stop(true);
    }
}

static void start_or_stop(char role)
{
    if (worker_started) {
        request_stop();
        return;
    }

    clear_log();
    log_environment();
    struct in_addr address;
    if (role == 'c' &&
        (!ps3_parse_ipv4(settings.address, &address) ||
         address.s_addr == htonl(INADDR_ANY) || address.s_addr == htonl(INADDR_BROADCAST))) {
        atomic_store(&status, FAILED);
        log_message(ui_text(UI_IPV4_ERROR));
        return;
    }
    if (settings.port == 0 || settings.port > 65535) {
        atomic_store(&status, FAILED);
        log_message(ui_text(UI_PORT_ERROR));
        return;
    }

    settings.role = role;
    ps3_set_stop(false);
    atomic_store(&worker_finished, false);
    atomic_store(&status, role == 'c' ? CLIENT : SERVER);
    if (ps3_thread_create(&worker, run_iperf, NULL, "iperf session") != 0) {
        atomic_store(&status, FAILED);
        log_message(ui_text(UI_THREAD_ERROR));
        return;
    }
    worker_started = true;
}

static int cycle(int value, int delta, int count)
{
    return (value + delta + count) % count;
}

static int digit_index(void)
{
    return field == DESTINATION ? digit + digit / 3 : digit;
}

static void edit_setting(int delta)
{
    struct in_addr address;
    char port[6];
    switch (field) {
    case DESTINATION: {
        int index = digit_index();
        char previous = settings.address[index];
        do {
            settings.address[index] = '0' + cycle(settings.address[index] - '0', delta, 10);
        } while (settings.address[index] != previous && !ps3_parse_ipv4(settings.address, &address));
        break;
    }
    case PORT_NUMBER:
        snprintf(port, sizeof(port), "%05u", settings.port);
        do {
            port[digit] = '0' + cycle(port[digit] - '0', delta, 10);
            unsigned value = strtoul(port, NULL, 10);
            if (value <= 65535) {
                settings.port = value;
                break;
            }
        } while (true);
        break;
    case PROTOCOL:
        settings.udp = !settings.udp;
        break;
    case DURATION_SETTING:
        settings.duration = cycle(settings.duration, delta, sizeof(durations) / sizeof(durations[0]));
        break;
    case DIRECTION:
        settings.reverse = !settings.reverse;
        break;
    case LOG_SETTING:
        log_level = cycle(log_level, delta, sizeof(log_levels) / sizeof(log_levels[0]));
        ps3_log_set_level(log_level);
        log_environment();
        break;
    default:
        break;
    }
}

static uint16_t poll_buttons(void)
{
    padInfo info;
    uint16_t pressed = 0;
    pad_connected = false;
    if (ioPadGetInfo(&info) != 0)
        return 0;
    for (unsigned port = 0; port < CONTROLLERS; port++) {
        if (!(info.status[port] & 1)) {
            buttons[port] = 0;
            continue;
        }
        pad_connected = true;
        padData data;
        if (ioPadGetData(port, &data) != 0 || data.len < 4)
            continue;
        uint16_t now = data.button[PAD_BUTTON_OFFSET_DIGITAL1] |
                       (data.button[PAD_BUTTON_OFFSET_DIGITAL2] << 8);
        pressed |= now & ~buttons[port];
        buttons[port] = now;
    }
    return pressed;
}

static void handle_buttons(uint16_t pressed)
{
    if (pressed & (PAD_CTRL_TRIANGLE << 8)) {
        exit_requested = true;
        request_stop();
    } else if (pressed & (PAD_CTRL_CIRCLE << 8)) {
        request_stop();
    } else if (pressed & (PAD_CTRL_SQUARE << 8)) {
        if (!worker_started || settings.role == 's')
            start_or_stop('s');
    } else if (pressed & (PAD_CTRL_CROSS << 8)) {
        if (!worker_started || settings.role == 'c')
            start_or_stop('c');
    } else if (!worker_started) {
        if (pressed & ((PAD_CTRL_L1 | PAD_CTRL_R1) << 8)) {
            field = cycle(field, pressed & (PAD_CTRL_R1 << 8) ? 1 : -1, FIELD_COUNT);
            digit = 0;
        }
        if (pressed & (PAD_CTRL_LEFT | PAD_CTRL_RIGHT)) {
            int digits = field == DESTINATION ? 12 : field == PORT_NUMBER ? 5 : 1;
            digit = cycle(digit, pressed & PAD_CTRL_RIGHT ? 1 : -1, digits);
        }
        if (pressed & (PAD_CTRL_UP | PAD_CTRL_DOWN))
            edit_setting(pressed & PAD_CTRL_UP ? 1 : -1);
    }
}

static void system_event(uint64_t event, uint64_t param, void *arg)
{
    (void)param;
    (void)arg;
    if (event == SYSUTIL_EXIT_GAME) {
        exit_requested = true;
        request_stop();
    }
}

static void draw_text(int x, int y, int width, int size, uint32_t color, const char *text)
{
    screen_text(x, y, width, size, color, ui_font_face(), text);
}

static void draw_field(enum field index, int x, int y, int width,
                       const char *label, const char *value)
{
    bool focused = index == field && !worker_started;
    screen_rect(x, y, width, 35, focused ? selected : panel);
    draw_text(x + 8, y + 4, width - 16, 10, focused ? accent : muted, label);
    draw_text(x + 8, y + 16, width - 16, 15, ink, value);
    if (focused) {
        screen_rect(x, y, 2, 35, accent);
        if (index == DESTINATION || index == PORT_NUMBER) {
            char prefix[sizeof(settings.address)];
            size_t count = digit_index();
            memcpy(prefix, value, count);
            prefix[count] = '\0';
            int offset = ui_text_width(prefix, 15, ui_font_face());
            screen_rect(x + 8 + offset, y + 32, ui_text_width("0", 15, ui_font_face()), 1, accent);
        }
    }
}

static void draw_rounded_box(int x, int y, int width, int height, uint32_t color)
{
    screen_rect(x + 2, y, width - 4, height, color);
    screen_rect(x, y + 2, width, height - 4, color);
    screen_rect(x + 1, y + 1, width - 2, height - 2, color);
}

static void draw_action(int x, enum screen_pad_symbol symbol, uint32_t tint,
                        const char *label, const char *detail, bool available, bool active)
{
    const int y = 286;
    static const uint8_t insets[] = {6, 4, 3, 2, 1, 1, 0, 0, 0};
    draw_rounded_box(x, y, 140, 33, active ? selected : panel);
    uint32_t cap = available ? button_fill : background;
    for (int row = 0; row < 18; row++) {
        int inset = insets[row < 9 ? row : 17 - row];
        screen_rect(x + 8 + inset, y + 7 + row, 18 - 2 * inset, 1, cap);
    }
    screen_pad_icon(x + 11, y + 10, symbol, available ? tint : inactive, cap);
    draw_text(x + 34, y + (detail ? 4 : 9), 98, 15, available ? ink : inactive, label);
    if (detail)
        draw_text(x + 34, y + 20, 98, 10, active ? accent : available ? muted : inactive, detail);
}

static void draw_edit_hint(int x, enum screen_pad_symbol first, enum screen_pad_symbol second,
                           const char *text)
{
    draw_rounded_box(x, 326, 16, 14, button_fill);
    draw_rounded_box(x + 19, 326, 16, 14, button_fill);
    screen_pad_icon(x + 2, 327, first, ink, button_fill);
    screen_pad_icon(x + 21, 327, second, ink, button_fill);
    draw_text(x + 43, 327, 90, 10, muted, text);
}

static void draw_controls(enum status state)
{
    bool client_active = worker_started && settings.role == 'c';
    bool server_active = worker_started && settings.role == 's';
    bool can_act = pad_connected && state != STOPPING;

    draw_action(28, SCREEN_PAD_CROSS, face_blue, ui_text(UI_CLIENT),
                ui_text(client_active ? UI_STOP : UI_START), can_act && !server_active, client_active);
    draw_action(176, SCREEN_PAD_SQUARE, face_pink, ui_text(UI_SERVER),
                ui_text(server_active ? UI_STOP : UI_START), can_act && !client_active, server_active);
    draw_action(324, SCREEN_PAD_CIRCLE, face_red, ui_text(UI_STOP), NULL,
                can_act && worker_started, false);
    draw_action(472, SCREEN_PAD_TRIANGLE, face_green, ui_text(UI_EXIT), NULL, pad_connected, false);

    if (!pad_connected) {
        draw_text(28, 327, 584, 12, muted, ui_text(UI_CONNECT_PAD));
    } else if (!worker_started) {
        draw_rounded_box(28, 326, 22, 14, button_fill);
        draw_rounded_box(53, 326, 22, 14, button_fill);
        draw_text(33, 327, 16, 10, ink, "L1");
        draw_text(58, 327, 16, 10, ink, "R1");
        draw_text(83, 327, 77, 10, muted, ui_text(UI_FIELD));
        if (field == DESTINATION || field == PORT_NUMBER)
            draw_edit_hint(164, SCREEN_PAD_LEFT, SCREEN_PAD_RIGHT, ui_text(UI_DIGIT));
        draw_edit_hint(302, SCREEN_PAD_UP, SCREEN_PAD_DOWN, ui_text(UI_EDIT));
    }
}

static unsigned draw(enum status state)
{
    static const enum ui_message statuses[] = {
        [READY] = UI_READY, [CLIENT] = UI_CLIENT_ACTIVE, [SERVER] = UI_SERVER_ACTIVE,
        [STOPPING] = UI_STOPPING, [COMPLETE] = UI_COMPLETE, [STOPPED] = UI_STOPPED, [FAILED] = UI_FAILED,
    };
    char text[160];
    screen_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, background);
    draw_text(28, 19, 320, 28, ink, "iperf3");
    draw_text(28, 52, 320, 12, muted, ui_text(UI_SUBTITLE));
    snprintf(text, sizeof(text), "%s  ·  %s", ui_text(UI_LOCAL_IP), local_ip[0] ? local_ip : ui_text(UI_UNAVAILABLE));
    draw_text(360, 25, 252, 12, muted, text);
    draw_text(360, 43, 252, 15, state == FAILED ? error_color : accent, ui_text(statuses[state]));
    screen_rect(28, 72, 584, 1, selected);

    draw_field(DESTINATION, 28, 82, 252, ui_text(UI_DESTINATION), settings.address);
    snprintf(text, sizeof(text), "%05u", settings.port);
    draw_field(PORT_NUMBER, 288, 82, 109, ui_text(UI_PORT), text);
    draw_field(PROTOCOL, 405, 82, 207, ui_text(UI_PROTOCOL), settings.udp ? "UDP 1 Mbit/s" : "TCP");
    snprintf(text, sizeof(text), "%u s", durations[settings.duration]);
    draw_field(DURATION_SETTING, 28, 123, 146, ui_text(UI_DURATION), text);
    draw_field(DIRECTION, 182, 123, 296, ui_text(UI_DIRECTION),
               ui_text(settings.reverse ? UI_RECEIVE : UI_SEND));
    const char *level = log_level == PS3_LOG_OFF ? ui_text(UI_OFF) :
                        ps3_log_disk_error() ? ui_text(UI_DISK_ERROR) : log_levels[log_level];
    draw_field(LOG_SETTING, 486, 123, 126, ui_text(UI_DISK_LOG), level);

    screen_rect(28, 173, 584, 106, panel);
    draw_text(38, 180, 564, 12, accent, ui_text(UI_LOG_TITLE));
    sysLwMutexLock(&log_mutex, 0);
    int first = lines_written > LOG_ROWS ? lines_written - LOG_ROWS : 0;
    for (int i = first; i < lines_written; i++)
        draw_text(38, 197 + (i - first) * 11, 564, 10, ink, log_rows[i % LOG_ROWS]);
    if (!lines_written)
        draw_text(38, 198, 564, 10, muted, ui_text(UI_NO_TEST));
    unsigned revision = log_revision;
    sysLwMutexUnlock(&log_mutex);

    draw_controls(state);
    if (!screen_present())
        fprintf(stderr, "iperf3: %s\n", ui_text(UI_DISPLAY_ERROR));
    return revision;
}

int main(void)
{
    int32_t system_language;
    if (sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_LANG, &system_language) == 0)
        ui_set_language(system_language);
    if (ps3_log_init() == 0)
        ps3_log_set_level(log_level);
    if (!screen_init()) {
        fprintf(stderr, "iperf3: %s\n", ui_text(UI_VIDEO_ERROR));
        ps3_log_close();
        return 1;
    }
    if (ps3_mutex_init(&log_mutex) != 0) {
        fprintf(stderr, "iperf3: %s\n", ui_text(UI_LOG_ERROR));
        screen_close();
        ps3_log_close();
        return 1;
    }
    draw(READY);
    bool pad_ready = ioPadInit(CONTROLLERS) == 0;
    bool callback_ready = sysUtilRegisterCallback(0, system_event, NULL) == 0;
    network_result = netInitialize();
    bool net_ready = network_result == 0;
    netctl_result = net_ready ? netCtlInit() : -1;
    bool netctl_ready = net_ready && netctl_result == 0;
    refresh_local_ip(netctl_ready);
    log_environment();
    ps3_log_flush();
    if (!net_ready) {
        atomic_store(&status, FAILED);
        log_message(ui_text(UI_NETWORK_ERROR));
    }

    int64_t next_ip_check = 0;
    int last_status = -1;
    int last_disk_error = 0;
    unsigned last_revision = 0;
    while (!exit_requested || worker_started) {
        sysUtilCheckCallback();
        if (worker_started && atomic_load(&worker_finished)) {
            ps3_thread_join(&worker);
            worker_started = false;
        }

        bool old_pad = pad_connected;
        uint16_t pressed = pad_ready ? poll_buttons() : 0;
        if (!exit_requested) {
            if (!net_ready)
                pressed &= PAD_CTRL_TRIANGLE << 8;
            handle_buttons(pressed);
        }
        int64_t now = sysGetSystemTime();
        bool ip_changed = false;
        if (now >= next_ip_check) {
            next_ip_check = now + 1000000;
            ps3_log_stuck_socket_io();
            if (net_ready && worker_started && ps3_log_enabled(PS3_LOG_TRACE))
                ps3_log_network_memory("tick");
            ip_changed = refresh_local_ip(netctl_ready);
            if (ip_changed)
                log_environment();
            ps3_log_flush();
        }
        sysLwMutexLock(&log_mutex, 0);
        unsigned revision = log_revision;
        sysLwMutexUnlock(&log_mutex);
        int current = atomic_load(&status);
        int disk_error = ps3_log_disk_error();
        if (current != last_status || revision != last_revision ||
            pressed || old_pad != pad_connected || ip_changed || disk_error != last_disk_error) {
            last_revision = draw(current);
            last_status = current;
            last_disk_error = disk_error;
        }
        usleep(16000);
    }

    if (netctl_ready) netCtlTerm();
    if (net_ready) {
        int result = netDeinitialize();
        ps3_log(PS3_LOG_INFO, "netDeinitialize rc=0x%08x", (unsigned)result);
    }
    if (callback_ready) sysUtilUnregisterCallback(0);
    if (pad_ready) ioPadEnd();
    sysLwMutexDestroy(&log_mutex);
    screen_close();
    ps3_log_close();
    return 0;
}
