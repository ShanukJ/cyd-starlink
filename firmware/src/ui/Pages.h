#pragma once

// The swipeable pages, in order. Pure C++ (host-tested). The numbers are
// also the arguments of the `page <n>` serial command.
namespace ui::pages {

enum Id : int { kDashboard, kHistory, kAlignment, kPower, kDiagnostics, kCount };

// Any index (e.g. current +/- 1) wrapped onto a page.
constexpr int wrap(int page) { return (page % kCount + kCount) % kCount; }

}  // namespace ui::pages
