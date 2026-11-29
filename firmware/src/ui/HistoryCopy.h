#pragma once

#include <stdint.h>

#include "../starlink/HistoryBuffer.h"

namespace ui {

// The UI task's copy of the service's history, shared by the pages that
// graph it (one copy is ~7 KB).
struct HistoryCopy {
    starlink::HistoryBuffer data;
    uint32_t version = UINT32_MAX;
};

}  // namespace ui
