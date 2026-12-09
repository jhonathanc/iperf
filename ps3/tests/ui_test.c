#include "ui_font.h"
#include "ui_locale.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

struct painted {
    int width, rows, runs;
};

static void check_run(void *arg, int x, int y, int width, unsigned coverage)
{
    struct painted *painted = arg;
    assert(x >= 0 && x + width <= painted->width);
    assert(y >= -2 && y < painted->rows + 3);
    assert(width > 0 && coverage >= 1 && coverage <= 3);
    ++painted->runs;
}

static void check_widgets(void)
{
    static const struct {
        enum ui_message message;
        int size, width;
    } widgets[] = {
        {UI_SUBTITLE, 12, 320}, {UI_READY, 15, 252}, {UI_CLIENT_ACTIVE, 15, 252},
        {UI_SERVER_ACTIVE, 15, 252}, {UI_STOPPING, 15, 252}, {UI_COMPLETE, 15, 252},
        {UI_STOPPED, 15, 252}, {UI_FAILED, 15, 252},
        {UI_DESTINATION, 10, 236}, {UI_PORT, 10, 93}, {UI_PROTOCOL, 10, 191},
        {UI_DURATION, 10, 130}, {UI_DIRECTION, 10, 280}, {UI_DISK_LOG, 10, 110},
        {UI_RECEIVE, 15, 280}, {UI_SEND, 15, 280}, {UI_OFF, 15, 110}, {UI_DISK_ERROR, 15, 110},
        {UI_CLIENT, 15, 98}, {UI_SERVER, 15, 98}, {UI_START, 10, 98}, {UI_STOP, 15, 98},
        {UI_EXIT, 15, 98}, {UI_FIELD, 10, 77}, {UI_DIGIT, 10, 90}, {UI_EDIT, 10, 90},
    };
    for (size_t i = 0; i < sizeof(widgets) / sizeof(widgets[0]); ++i) {
        const char *text = ui_text(widgets[i].message);
        int size = ui_fit_size(text, widgets[i].size, widgets[i].width, ui_font_face());
        assert(ui_text_width(text, size, ui_font_face()) <= widgets[i].width);
    }
    char local[160];
    snprintf(local, sizeof(local), "%s  ·  %s", ui_text(UI_LOCAL_IP), ui_text(UI_UNAVAILABLE));
    assert(ui_text_width(local, ui_fit_size(local, 12, 252, ui_font_face()), ui_font_face()) <= 252);
}

int main(void)
{
    assert(UI_LANGUAGE_COUNT == 20);
    for (int lang = 0; lang < UI_LANGUAGE_COUNT; ++lang) {
        ui_set_language(lang);
        check_widgets();
        for (int msg = 0; msg < UI_MESSAGE_COUNT; ++msg) {
            struct painted result = {564, 10, 0};
            const char *text = ui_text(msg);
            assert(*text);
            assert(ui_text_width(text, 10, ui_font_face()) <= result.width);
            ui_paint_text(text, 10, ui_font_face(), result.width, check_run, &result);
            assert(result.runs > 0);
        }

        char line[384];
        ui_format_report("Server listening on 5201 (test #12)", line, sizeof(line));
        assert(strstr(line, ui_text(UI_LISTENING)) && strstr(line, "5201 (#12)"));
        ui_format_report("iperf3: unable to set socket buffer size: No buffer space available", line, sizeof(line));
        assert(strcmp(line, ui_text(UI_BUFFER_ERROR)) == 0);
        ui_format_report("[ ID] Interval Transfer Bitrate Jitter Lost/Total Datagrams", line, sizeof(line));
        assert(strstr(line, ui_text(UI_BITRATE)) && strstr(line, ui_text(UI_LOSS)));
        ui_format_report("[SUM] 0.00-1.00 sec 52.2 MBytes 438 Mbits/sec   sender", line, sizeof(line));
        assert(strstr(line, "438") && strstr(line, ui_text(UI_SENDER)));
        ui_format_report("[ 4] 0.00-1.00 sec 52.2 MBytes 438 Mbits/sec   receiver", line, sizeof(line));
        assert(strstr(line, "438") && strstr(line, ui_text(UI_RECEIVER)));
        ui_format_report("[ 4] local 192.168.1.1 port 5201 connected to 192.168.1.2 port 59999", line, sizeof(line));
        assert(strstr(line, "192.168.1.1:5201") && strstr(line, "192.168.1.2:59999"));
    }

    ui_set_language(UI_LANG_PORTUGUESE_BR);
    assert(strcmp(ui_text(UI_LOG_TITLE), "Registro do teste") == 0);
    ui_set_language(UI_LANG_PORTUGUESE_PT);
    assert(strcmp(ui_text(UI_LOG_TITLE), "Registo do teste") == 0);
    ui_set_language(UI_LANG_ENGLISH_GB);
    assert(strstr(ui_text(UI_VIDEO_ERROR), "initialise"));
    ui_set_language(999);
    assert(strstr(ui_text(UI_VIDEO_ERROR), "initialize"));
    struct painted clipped = {11, 10, 0};
    ui_paint_text("\xE4" "abcd", 10, 0, clipped.width, check_run, &clipped);
    assert(clipped.runs > 0);
    assert(ui_text_width("\xF0\x80\x80\x80", 10, 0) == ui_text_width("????", 10, 0));
    puts("PS3 UI: 20 languages, glyphs, layout, UTF-8 and report formatting passed");
    return 0;
}
