#define UI_DEFINE_MESSAGES
#include "ui_locale.h"

#include <stdio.h>
#include <string.h>

static int language = UI_LANG_ENGLISH_US;

void ui_set_language(int system_language)
{
    language = system_language >= 0 && system_language < UI_LANGUAGE_COUNT
               ? system_language : UI_LANG_ENGLISH_US;
}

const char *ui_text(enum ui_message message)
{
    return ui_messages[language][message];
}

unsigned ui_font_face(void)
{
    switch (language) {
    case UI_LANG_KOREAN: return 1;
    case UI_LANG_CHINESE_S: return 2;
    case UI_LANG_CHINESE_T: return 3;
    default: return 0;
    }
}

static const char *after_prefix(const char *line, const char *prefix)
{
    size_t n = strlen(prefix);
    return strncmp(line, prefix, n) == 0 ? line + n : NULL;
}

static enum ui_message report_error(const char *reason)
{
    if (strstr(reason, "No buffer space") || strstr(reason, "socket buffer size"))
        return UI_BUFFER_ERROR;
    if (strstr(reason, "timed out") || strstr(reason, "timeout"))
        return UI_TIMEOUT_ERROR;
    if (strstr(reason, "Connection reset") || strstr(reason, "closed unexpectedly") ||
        strstr(reason, "Broken pipe") || strstr(reason, "has terminated"))
        return UI_CLOSED_ERROR;
    if (after_prefix(reason, "unable to start listener") || strstr(reason, "Address already in use"))
        return UI_LISTEN_ERROR;
    if (after_prefix(reason, "unable to connect to server"))
        return UI_CONNECT_ERROR;
    return UI_REPORT_ERROR;
}

/* The disk log and output sent back to the client retain iperf's original
 * text. The console translates the headings and markers in its own copy. */
void ui_format_report(const char *line, char *output, size_t size)
{
    const char *rest;
    unsigned port, test;
    if ((rest = after_prefix(line, "iperf3: "))) {
        snprintf(output, size, "%s", ui_text(report_error(rest)));
        return;
    }
    if (after_prefix(line, "Server listening on ") &&
        sscanf(line, "Server listening on %u (test #%u)", &port, &test) == 2) {
        snprintf(output, size, "%s %u (#%u)", ui_text(UI_LISTENING), port, test);
        return;
    }
    static const struct {
        const char *prefix;
        enum ui_message message;
        int show_address;
    } events[] = {
        {"Connecting to host ", UI_CONNECTING, 1},
        {"Accepted connection from ", UI_ACCEPTED, 1},
        {"Reverse mode, ", UI_REVERSE, 0},
        {"Finished omit period,", UI_OMITTED, 0},
        {"Test Complete. Summary Results:", UI_SUMMARY, 0},
        {"iperf Done.", UI_COMPLETE, 0},
    };
    for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); ++i) {
        rest = after_prefix(line, events[i].prefix);
        if (!rest)
            continue;
        char address[48];
        if (events[i].show_address &&
            sscanf(rest, "%47[^,], port %u", address, &port) == 2)
            snprintf(output, size, "%s %s:%u", ui_text(events[i].message), address, port);
        else if (events[i].show_address)
            snprintf(output, size, "%s — %s", ui_text(events[i].message), rest);
        else
            snprintf(output, size, "%s", ui_text(events[i].message));
        return;
    }
    if (after_prefix(line, "[ ID]")) {
        const char *interval = strstr(line, "Interval");
        if (interval) {
            const char *separator = "  ·  ";
            const char *extra = strstr(line, "Lost/Total") ? ui_text(UI_LOSS)
                                : strstr(line, "Datagrams") ? ui_text(UI_DATAGRAMS) : "";
            snprintf(output, size, "[ID]  %s  ·  %s  ·  %s%s%s%s%s",
                     ui_text(UI_INTERVAL), ui_text(UI_TRANSFER), ui_text(UI_BITRATE),
                     strstr(line, "Jitter") ? separator : "",
                     strstr(line, "Jitter") ? ui_text(UI_JITTER) : "",
                     *extra ? separator : "", extra);
            return;
        }
    } else if (*line == '[') {
        const char *id_end = strchr(line, ']');
        if (id_end) {
            unsigned local_port;
            char local[48], remote[48];
            if (sscanf(id_end + 1, " local %47s port %u connected to %47s port %u",
                       local, &local_port, remote, &port) == 4) {
                snprintf(output, size, "%.*s %s:%u — %s %s:%u",
                         (int)(id_end + 1 - line), line, local, local_port,
                         ui_text(UI_CONNECTED), remote, port);
                return;
            }
            if (strstr(id_end + 1, "statistics not available")) {
                const char *side = strstr(id_end + 1, "sender") ? ui_text(UI_SENDER) : ui_text(UI_RECEIVER);
                snprintf(output, size, "%.*s %s — %s",
                         (int)(id_end + 1 - line), line, side, ui_text(UI_UNAVAILABLE_STATS));
                return;
            }
            size_t length = strlen(line);
            size_t prefix = after_prefix(line, "[SUM]") ? 5 : 0;
            int sender = length >= 7 && strcmp(line + length - 7, " sender") == 0;
            int receiver = length >= 9 && strcmp(line + length - 9, " receiver") == 0;
            int warmup = length >= 9 && strcmp(line + length - 9, "(omitted)") == 0;
            if (sender || receiver || warmup) {
                size_t end = length - (sender ? 7 : 9);
                while (end > prefix && line[end - 1] == ' ')
                    --end;
                enum ui_message label = sender ? UI_SENDER : receiver ? UI_RECEIVER : UI_WARMUP;
                snprintf(output, size, "%s%.*s  ·  %s", prefix ? ui_text(UI_TOTAL) : "",
                         (int)(end - prefix), line + prefix, ui_text(label));
                return;
            }
            if (prefix) {
                snprintf(output, size, "%s%s", ui_text(UI_TOTAL), id_end + 1);
                return;
            }
        }
    }
    snprintf(output, size, "%s", line);
}
