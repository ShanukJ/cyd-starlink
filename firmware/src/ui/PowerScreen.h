#pragma once

#include <lvgl.h>

#include "../starlink/Power.h"
#include "../starlink/StarlinkService.h"
#include "HistoryCopy.h"
#include "TimeSeriesPlot.h"

namespace ui {

// Dish power draw: the current watts, the 15-minute average / minimum /
// maximum and a graph. Values that aren't current show as "--".
class PowerScreen {
public:
    explicit PowerScreen(HistoryCopy& history) : _history(history) {}

    void build();
    void update(const starlink::StarlinkService& service, const starlink::StarlinkSnapshot& snapshot,
                uint32_t nowMs);
    lv_obj_t* screen() const { return _screen; }
    bool built() const { return _screen != nullptr; }

private:
    struct Stat {
        lv_obj_t* box;
        lv_obj_t* value;
    };

    static Stat makeStat(lv_obj_t* parent, const char* caption);
    void applyLayout();
    void showReading(const starlink::StarlinkSnapshot& snapshot, uint32_t nowMs);
    void refreshPlot();
    void onDeleted() {
        _screen = nullptr;
        _layoutLandscape = -1;
    }

    lv_obj_t* _screen = nullptr;
    lv_obj_t* _top = nullptr;
    lv_obj_t* _current = nullptr;
    lv_obj_t* _value = nullptr;
    lv_obj_t* _note = nullptr;
    lv_obj_t* _stats = nullptr;
    lv_obj_t* _window = nullptr;
    Stat _mean{}, _min{}, _max{};
    TimeSeriesPlot _plot;

    HistoryCopy& _history;
    uint32_t _shownVersion = UINT32_MAX;
    uint32_t _lastPlotMs = 0;
    int _layoutLandscape = -1;  // -1 = not applied yet
};

}  // namespace ui
