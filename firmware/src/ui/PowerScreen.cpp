#include "PowerScreen.h"

#include <stdio.h>
#include <string.h>

#include "Format.h"
#include "Theme.h"
#include "fonts/Fonts.h"

namespace ui {

using namespace theme;
using starlink::PowerReading;
using starlink::PowerStatus;
using starlink::Series;

namespace {

constexpr float kPowerFloorW = 50.0f;  // axis never below this

void setText(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

void setColor(lv_obj_t* obj, uint32_t color) {
    if (!lv_color_eq(lv_obj_get_style_text_color(obj, LV_PART_MAIN), lv_color_hex(color))) {
        lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    }
}

lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    return l;
}

lv_obj_t* container(lv_obj_t* parent, lv_flex_flow_t flow) {
    lv_obj_t* c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_flex_flow(c, flow);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);  // let swipes reach the screen
    return c;
}

// A full-width row with its ends pushed apart.
lv_obj_t* spreadRow(lv_obj_t* parent) {
    lv_obj_t* row = container(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return row;
}

}  // namespace

PowerScreen::Stat PowerScreen::makeStat(lv_obj_t* parent, const char* caption) {
    Stat s{};
    s.box = container(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(s.box, lv_color_hex(kCard), 0);
    lv_obj_set_style_bg_opa(s.box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s.box, 8, 0);
    lv_obj_set_style_pad_ver(s.box, 3, 0);
    lv_obj_set_style_pad_hor(s.box, 6, 0);
    s.value = label(s.box, &lv_font_montserrat_14, kText, fmt::kUnavailable);
    label(s.box, &lv_font_montserrat_12, kMuted, caption);
    return s;
}

void PowerScreen::build() {
    _screen = lv_obj_create(nullptr);
    // Screens are built on demand and deleted when not shown (saves heap);
    // drop every pointer into the LVGL tree when that happens.
    lv_obj_add_event_cb(
        _screen, [](lv_event_t* e) { static_cast<PowerScreen*>(lv_event_get_user_data(e))->onDeleted(); },
        LV_EVENT_DELETE, this);
    lv_obj_set_style_bg_color(_screen, lv_color_hex(kBg), 0);
    lv_obj_set_style_bg_opa(_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(_screen, 10, 0);
    lv_obj_set_style_pad_bottom(_screen, 14, 0);  // room for the page dots
    lv_obj_set_style_pad_row(_screen, 4, 0);
    lv_obj_set_flex_flow(_screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(_screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* header = spreadRow(_screen);
    lv_obj_t* title = label(header, &lv_font_montserrat_14, kText, "POWER");
    lv_obj_set_style_text_letter_space(title, 3, 0);
    // The router and power supply losses are not part of the reading.
    label(header, &lv_font_montserrat_12, kMuted, "dish only");

    // Current draw and the window statistics. Arranged by applyLayout().
    _top = container(_screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(_top, LV_PCT(100), LV_SIZE_CONTENT);

    _current = container(_top, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_current, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t* caption = label(_current, &lv_font_montserrat_12, kAccentPower, "CURRENT POWER DRAW");
    lv_obj_set_style_text_letter_space(caption, 1, 0);
    lv_obj_t* row = container(_current, LV_FLEX_FLOW_ROW);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, 6, 0);
    _value = label(row, &sm_font_num_48, kText, fmt::kUnavailable);
    lv_obj_t* unit = label(row, &lv_font_montserrat_20, kMuted, "W");
    lv_obj_set_style_pad_bottom(unit, 6, 0);  // share the digits' baseline
    _note = label(_current, &lv_font_montserrat_12, kMuted, "");

    _stats = container(_top, LV_FLEX_FLOW_ROW);
    _mean = makeStat(_stats, "AVG");
    _min = makeStat(_stats, "MIN");
    _max = makeStat(_stats, "MAX");

    lv_obj_t* history = spreadRow(_screen);
    label(history, &lv_font_montserrat_12, kMuted, "HISTORY");
    _window = label(history, &lv_font_montserrat_12, kMuted, "");
    _plot.create(_screen);
    lv_obj_set_width(_plot.obj(), LV_PCT(100));
    lv_obj_set_flex_grow(_plot.obj(), 1);

    lv_obj_t* axis = spreadRow(_screen);
    char window[16];
    snprintf(window, sizeof(window), "-%lu min", (unsigned long)(starlink::HistoryBuffer::kWindowS / 60));
    label(axis, &lv_font_montserrat_12, kMuted, window);
    label(axis, &lv_font_montserrat_12, kMuted, "now");

    applyLayout();
    refreshPlot();
}

void PowerScreen::applyLayout() {
    const int landscape =
        lv_display_get_horizontal_resolution(nullptr) > lv_display_get_vertical_resolution(nullptr) ? 1 : 0;
    if (landscape == _layoutLandscape) return;
    _layoutLandscape = landscape;
    // Portrait: the big value with three tiles in a row below it.
    // Landscape: tiles stacked beside it, leaving height for the graph.
    lv_obj_set_flex_flow(_top, landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_top, 6, 0);
    lv_obj_set_size(_current, landscape ? LV_PCT(66) : LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_size(_stats, landscape ? LV_PCT(32) : LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(_stats, landscape ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_row(_stats, 3, 0);
    lv_obj_set_style_pad_column(_stats, 6, 0);
    for (const Stat* s : {&_mean, &_min, &_max}) {
        // Landscape: "27 W   AVG" on one line. Portrait: value over caption.
        lv_obj_set_flex_flow(s->box, landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s->box, landscape ? LV_FLEX_ALIGN_SPACE_BETWEEN : LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_size(s->box, landscape ? LV_PCT(100) : LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(s->box, landscape ? 0 : 1);
    }
}

void PowerScreen::showReading(const starlink::StarlinkSnapshot& snapshot, uint32_t nowMs) {
    const PowerReading r = starlink::currentPower(snapshot, nowMs);

    char buf[24];
    fmt::power(r.watts, buf, sizeof(buf));
    setText(_value, buf);
    setColor(_value, r.ok() ? kText : kMuted);
    setText(_note, starlink::powerStatusText(r.status));
    const bool waiting = r.status == PowerStatus::Waiting || r.status == PowerStatus::Stale;
    setColor(_note, r.ok() || waiting ? kMuted : kWarn);

    // The statistics are as old as the reading: shown together or not at all.
    // An unusable newest sample still leaves the rest of the window valid.
    const bool fresh = r.ok() || r.status == PowerStatus::Invalid;
    const starlink::PowerSummary& s = snapshot.power.summary;
    const struct {
        const Stat& stat;
        const std::optional<float>& watts;
    } rows[] = {{_mean, s.meanW}, {_min, s.minW}, {_max, s.maxW}};
    for (const auto& row : rows) {
        if (fresh && row.watts) {
            snprintf(buf, sizeof(buf), "%.0f W", *row.watts);
        } else {
            snprintf(buf, sizeof(buf), "%s", fmt::kUnavailable);
        }
        setText(row.stat.value, buf);
    }

    // Less than the full window right after the dish has booted.
    if (fresh) {
        if (s.windowS >= 60) {
            snprintf(buf, sizeof(buf), "stats: last %u min", (unsigned)(s.windowS / 60));
        } else {
            snprintf(buf, sizeof(buf), "stats: last %u s", (unsigned)s.windowS);
        }
    } else {
        buf[0] = '\0';
    }
    setText(_window, buf);
}

void PowerScreen::refreshPlot() {
    const starlink::SeriesStats st = _history.data.stats(Series::Power);
    const float top = fmt::niceCeil(st.max.value_or(0.0f), kPowerFloorW);
    char buf[16];
    snprintf(buf, sizeof(buf), "%.0f W", top);
    const TimeSeriesPlot::Line lines[] = {{Series::Power, kAccentPower}};
    _plot.set(&_history.data, lines, 1, top, buf);
}

void PowerScreen::update(const starlink::StarlinkService& service, const starlink::StarlinkSnapshot& snapshot,
                         uint32_t nowMs) {
    if (!built()) return;
    applyLayout();
    showReading(snapshot, nowMs);
    // Redraw the graph at most once per history slot (as on the History page).
    if (nowMs - _lastPlotMs < starlink::HistoryBuffer::kPeriodMs - 100) return;
    service.copyHistory(_history.data, _history.version);
    if (_history.version != _shownVersion) {
        _shownVersion = _history.version;
        _lastPlotMs = nowMs;
        refreshPlot();
    }
}

}  // namespace ui
