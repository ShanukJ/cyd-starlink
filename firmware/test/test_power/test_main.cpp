// Host tests for dish power: decoding, summary, freshness, history merging,
// formatting and page order.

#include <math.h>
#include <string.h>
#include <unity.h>

#include <vector>

#include "../support/ProtoWriter.h"
#include "starlink/HistoryBuffer.h"
#include "starlink/HistoryDecoder.h"
#include "starlink/Power.h"
#include "starlink/PowerStream.h"
#include "starlink/StarlinkSnapshot.h"
#include "ui/Format.h"
#include "ui/Pages.h"

using namespace starlink;

void setUp() {}
void tearDown() {}

static constexpr size_t kLast = HistoryBuffer::kSlots - 1;

static void packed(ProtoWriter& w, uint32_t field, const std::vector<float>& v) {
    w.bytes(field, reinterpret_cast<const uint8_t*>(v.data()), v.size() * 4);
}

// A response whose DishHistory views point into `bytes`.
struct Decoded {
    std::vector<uint8_t> bytes;
    DishHistory h;
};

static void decode(Decoded& d, const ProtoWriter& history) {
    ProtoWriter r;
    r.u(3, 45).msg(2006, history);
    d.bytes = r.b;
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(decodeGetHistory(d.bytes.data(), d.bytes.size(), d.h)));
}

// `oldestFirst` are the samples taken since boot (ring not yet wrapped).
static void decodePower(Decoded& d, const std::vector<float>& oldestFirst) {
    std::vector<float> ring(900, 0);
    for (size_t i = 0; i < oldestFirst.size(); ++i) ring[i] = oldestFirst[i];
    ProtoWriter h;
    h.u(1, oldestFirst.size());
    packed(h, 1012, ring);
    decode(d, h);
}

void test_valid_readings() {
    Decoded d;
    decodePower(d, {20.0f, 80.0f, 35.0f});
    const PowerSummary s = summarizePower(d.h);
    TEST_ASSERT_EQUAL_FLOAT(35.0f, *s.nowW);
    TEST_ASSERT_EQUAL_FLOAT(20.0f, *s.minW);
    TEST_ASSERT_EQUAL_FLOAT(45.0f, *s.meanW);
    TEST_ASSERT_EQUAL_FLOAT(80.0f, *s.maxW);
    TEST_ASSERT_EQUAL_UINT16(3, s.windowS);
}

void test_wrapped_ring() {
    std::vector<float> ring(900, 30.0f);
    ring[(5000 - 1) % 900] = 61.0f;  // newest
    ProtoWriter h;
    h.u(1, 5000);
    packed(h, 1012, ring);
    Decoded d;
    decode(d, h);
    const PowerSummary s = summarizePower(d.h);
    TEST_ASSERT_EQUAL_FLOAT(61.0f, *s.nowW);
    TEST_ASSERT_EQUAL_UINT16(900, s.windowS);
}

void test_field_precedence_and_fallback() {
    ProtoWriter both;
    both.u(1, 1);
    packed(both, 1010, {11.0f});
    packed(both, 1012, {22.0f});
    Decoded a;
    decode(a, both);
    TEST_ASSERT_EQUAL_FLOAT(22.0f, *summarizePower(a.h).nowW);

    ProtoWriter older;  // only power_in
    older.u(1, 1);
    packed(older, 1010, {11.0f});
    Decoded b;
    decode(b, older);
    TEST_ASSERT_EQUAL_FLOAT(11.0f, *summarizePower(b.h).nowW);
}

void test_missing_power() {
    ProtoWriter h;
    h.u(1, 3);
    packed(h, 1003, {1, 2, 3});
    Decoded d;
    decode(d, h);
    TEST_ASSERT_EQUAL_size_t(0, d.h.powerW.count);
    const PowerSummary s = summarizePower(d.h);
    TEST_ASSERT_FALSE(s.nowW.has_value());
    TEST_ASSERT_FALSE(s.meanW.has_value());
}

void test_zero_negative_and_invalid_are_not_readings() {
    TEST_ASSERT_FALSE(validPowerW(0.0f));
    TEST_ASSERT_FALSE(validPowerW(-5.0f));
    TEST_ASSERT_FALSE(validPowerW(NAN));
    TEST_ASSERT_FALSE(validPowerW(INFINITY));
    TEST_ASSERT_FALSE(validPowerW(kMaxPlausiblePowerW + 1));
    TEST_ASSERT_TRUE(validPowerW(0.5f));

    Decoded d;
    decodePower(d, {40.0f, -3.0f, NAN, 5000.0f, 60.0f, 0.0f});  // newest is 0
    const PowerSummary s = summarizePower(d.h);
    TEST_ASSERT_FALSE(s.nowW.has_value());  // never an older value instead
    TEST_ASSERT_EQUAL_FLOAT(40.0f, *s.minW);
    TEST_ASSERT_EQUAL_FLOAT(50.0f, *s.meanW);
    TEST_ASSERT_EQUAL_FLOAT(60.0f, *s.maxW);

    Decoded zeros;
    decodePower(zeros, {0.0f, 0.0f});
    TEST_ASSERT_FALSE(summarizePower(zeros.h).meanW.has_value());
}

static StarlinkSnapshot snapshotWith(std::optional<float> watts, uint32_t okMs) {
    StarlinkSnapshot s;
    s.state = LinkState::Online;
    s.power.last = PowerFetch::Ok;
    s.power.hasSummary = true;
    s.power.summary.nowW = watts;
    s.power.okMs = okMs;
    return s;
}

static void expect(PowerStatus want, const StarlinkSnapshot& s, uint32_t now) {
    const PowerReading r = currentPower(s, now);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(want), static_cast<int>(r.status));
    TEST_ASSERT_EQUAL(want == PowerStatus::Ok, r.watts.has_value());
}

void test_freshness_and_status() {
    StarlinkSnapshot s = snapshotWith(42.0f, 1000);
    expect(PowerStatus::Ok, s, 1000 + kPowerStaleMs);
    expect(PowerStatus::Stale, s, 1001 + kPowerStaleMs);
    expect(PowerStatus::Ok, snapshotWith(42.0f, 0xFFFFFF00u), 100);  // millis wrap

    expect(PowerStatus::Invalid, snapshotWith(std::nullopt, 1000), 1500);

    s.power.last = PowerFetch::Failed;  // one failure, reading still fresh
    expect(PowerStatus::Ok, s, 6000);
    expect(PowerStatus::Failed, s, 60000);
    s.power.last = PowerFetch::LowMemory;
    expect(PowerStatus::LowMemory, s, 60000);
    s.power.last = PowerFetch::NotReported;
    expect(PowerStatus::NotReported, s, 1000);

    s = snapshotWith(42.0f, 1000);
    s.state = LinkState::Unreachable;  // fresh data, but the dish is gone
    expect(PowerStatus::Unreachable, s, 1500);
    s.state = LinkState::Connecting;
    expect(PowerStatus::Waiting, s, 1500);

    StarlinkSnapshot never;
    never.state = LinkState::Online;
    expect(PowerStatus::Waiting, never, 1500);
}

void test_merge_power_leaves_link_history_alone() {
    HistoryBuffer b;
    b.record(100000, {1e6f, 2e5f, 40.0f});

    ProtoWriter h;
    h.u(1, 4);
    packed(h, 1002, {99, 99, 99, 99});
    packed(h, 1003, {9e8f, 9e8f, 9e8f, 9e8f});  // would raise the dashboard peak
    packed(h, 1012, {10.0f, 20.0f, 30.0f, 50.0f});
    Decoded d;
    decode(d, h);
    b.mergePower(100000, d.h);

    TEST_ASSERT_EQUAL_FLOAT(40.0f, b.at(kLast).powerW);  // mean of the 2 newest
    TEST_ASSERT_EQUAL_FLOAT(15.0f, b.at(kLast - 1).powerW);
    TEST_ASSERT_TRUE(b.at(kLast - 2).empty());  // dish had no data: a gap
    TEST_ASSERT_EQUAL_FLOAT(1e6f, b.at(kLast).downBps);
    TEST_ASSERT_EQUAL_FLOAT(40.0f, b.at(kLast).latencyMs);
    TEST_ASSERT_TRUE(b.at(kLast - 1).linkEmpty());
    TEST_ASSERT_EQUAL_FLOAT(1e6f, *b.stats(Series::Down).max);
}

void test_status_poll_and_backfill_keep_power() {
    HistoryBuffer b;
    ProtoWriter h;
    h.u(1, 4);
    packed(h, 1003, {5, 6, 7, 8});
    packed(h, 1012, {10.0f, 20.0f, 30.0f, 50.0f});
    Decoded d;
    decode(d, h);

    b.mergePower(100000, d.h);
    // A power-only slot still gets its link data from a later backfill.
    TEST_ASSERT_EQUAL_size_t(2, b.backfill(100000, d.h));
    TEST_ASSERT_EQUAL_FLOAT(7.5f, b.at(kLast).downBps);
    TEST_ASSERT_EQUAL_FLOAT(40.0f, b.at(kLast).powerW);

    b.record(100500, {1.0f, 2.0f, 3.0f});  // same slot
    TEST_ASSERT_EQUAL_FLOAT(1.0f, b.at(kLast).downBps);
    TEST_ASSERT_EQUAL_FLOAT(40.0f, b.at(kLast).powerW);

    b.record(102000, {1.0f, 2.0f, 3.0f});  // next slot: no power yet
    TEST_ASSERT_TRUE(isnan(b.at(kLast).powerW));
}

void test_history_gaps_and_invalid_samples() {
    HistoryBuffer b;
    Decoded d;
    decodePower(d, {30.0f, 34.0f, 0.0f, -1.0f, NAN, 50.0f});  // slots: 32, gap, 50
    b.mergePower(100000, d.h);
    TEST_ASSERT_EQUAL_FLOAT(50.0f, b.at(kLast).powerW);
    TEST_ASSERT_TRUE(isnan(b.at(kLast - 1).powerW));
    TEST_ASSERT_EQUAL_FLOAT(32.0f, b.at(kLast - 2).powerW);
    const SeriesStats st = b.stats(Series::Power);
    TEST_ASSERT_EQUAL_FLOAT(50.0f, *st.max);
    TEST_ASSERT_EQUAL_FLOAT(41.0f, *st.mean);
}

void test_formatting() {
    char buf[8];
    ui::fmt::power(64.6f, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("65", buf);
    ui::fmt::power(std::nullopt, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("--", buf);
}

void test_page_order() {
    using namespace ui::pages;
    TEST_ASSERT_EQUAL_INT(0, kDashboard);
    TEST_ASSERT_EQUAL_INT(1, kHistory);
    TEST_ASSERT_EQUAL_INT(2, kAlignment);
    TEST_ASSERT_EQUAL_INT(3, kPower);  // fourth page
    TEST_ASSERT_EQUAL_INT(4, kDiagnostics);
    // To and from the power page, and around both ends.
    TEST_ASSERT_EQUAL_INT(kPower, wrap(kAlignment + 1));
    TEST_ASSERT_EQUAL_INT(kPower, wrap(kDiagnostics - 1));
    TEST_ASSERT_EQUAL_INT(kAlignment, wrap(kPower - 1));
    TEST_ASSERT_EQUAL_INT(kDiagnostics, wrap(kPower + 1));
    TEST_ASSERT_EQUAL_INT(kDashboard, wrap(kDiagnostics + 1));
    TEST_ASSERT_EQUAL_INT(kDiagnostics, wrap(kDashboard - 1));
}

// Feeds `bytes` in pieces of `step` and returns the result.
static DecodeResult stream(const std::vector<uint8_t>& bytes, size_t step, uint8_t* storage, DishHistory& out) {
    PowerStream s(storage);
    for (size_t i = 0; i < bytes.size(); i += step) {
        s.feed(bytes.data() + i, bytes.size() - i < step ? bytes.size() - i : step);
    }
    return s.finish(out);
}

// A response shaped like the dish's: other arrays, a status, both power
// arrays and an event log.
static std::vector<uint8_t> fullResponse() {
    std::vector<float> other(900, 1.0f), in(900, 11.0f), watts(900, 22.0f);
    for (size_t i = 0; i < 900; ++i) watts[i] = 20.0f + i % 50;
    ProtoWriter h, log, status, r;
    log.u(1, 123456789012ULL).str(2, "event");
    h.u(1, 5000);
    packed(h, 1001, other);
    packed(h, 1010, in);
    h.msg(1011, log);
    packed(h, 1012, watts);
    r.msg(2, status).u(3, 45).msg(2006, h);
    return r.b;
}

void test_stream_matches_buffered_decoder() {
    const std::vector<uint8_t> bytes = fullResponse();
    DishHistory want;
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(decodeGetHistory(bytes.data(), bytes.size(), want)));
    const PowerSummary w = summarizePower(want);

    std::vector<uint8_t> storage(PowerStream::kStorageBytes);
    for (size_t step : {size_t(1), size_t(7), size_t(256), bytes.size()}) {
        DishHistory got;
        TEST_ASSERT_EQUAL_INT(0, static_cast<int>(stream(bytes, step, storage.data(), got)));
        TEST_ASSERT_EQUAL_UINT64(*want.current, *got.current);
        TEST_ASSERT_EQUAL_size_t(900, got.powerW.count);
        const PowerSummary g = summarizePower(got);
        TEST_ASSERT_EQUAL_FLOAT(*w.nowW, *g.nowW);
        TEST_ASSERT_EQUAL_FLOAT(*w.minW, *g.minW);
        TEST_ASSERT_EQUAL_FLOAT(*w.meanW, *g.meanW);
        TEST_ASSERT_EQUAL_FLOAT(*w.maxW, *g.maxW);
    }
}

void test_stream_fallback_missing_and_errors() {
    std::vector<uint8_t> storage(PowerStream::kStorageBytes);
    DishHistory out;
    auto run = [&](const ProtoWriter& r) { return static_cast<int>(stream(r.b, 3, storage.data(), out)); };

    ProtoWriter h, older;
    h.u(1, 1);
    packed(h, 1010, {11.0f});
    older.msg(2006, h);
    TEST_ASSERT_EQUAL_INT(0, run(older));
    TEST_ASSERT_EQUAL_FLOAT(11.0f, *summarizePower(out).nowW);

    ProtoWriter none, noneResp;
    none.u(1, 1);
    noneResp.msg(2006, none);
    TEST_ASSERT_EQUAL_INT(0, run(noneResp));
    TEST_ASSERT_EQUAL_size_t(0, out.powerW.count);

    ProtoWriter longer, longerResp;  // more samples than the buffer holds
    longer.u(1, 1);
    packed(longer, 1012, std::vector<float>(901, 30.0f));
    longerResp.msg(2006, longer);
    TEST_ASSERT_EQUAL_INT(0, run(longerResp));
    TEST_ASSERT_EQUAL_size_t(0, out.powerW.count);

    ProtoWriter status, error;
    status.u(1, 7);
    error.msg(2, status);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::ApiError), run(error));

    ProtoWriter notHistory;
    notHistory.u(3, 45).msg(2004, ProtoWriter{});
    TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::NotADish), run(notHistory));
}

void test_stream_truncated_and_corrupted_input() {
    const std::vector<uint8_t> bytes = fullResponse();
    std::vector<uint8_t> storage(PowerStream::kStorageBytes);  // exact size: ASan guards it
    DishHistory out;
    // Inside dish_get_history every truncation must be rejected.
    for (size_t len = 100; len < bytes.size(); len += 89) {
        const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + len);
        TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::Malformed),
                              static_cast<int>(stream(cut, 64, storage.data(), out)));
        TEST_ASSERT_EQUAL_size_t(0, out.powerW.count);
    }
    uint32_t seed = 1;
    for (int i = 0; i < 3000; ++i) {  // must not crash or overrun
        std::vector<uint8_t> bad = bytes;
        for (int k = 0; k < 4; ++k) {
            seed = seed * 1103515245u + 12345u;
            const size_t at = (k < 3 ? seed % 40 : seed % bad.size());  // mostly headers
            bad[at] = static_cast<uint8_t>(seed >> 16);
        }
        stream(bad, 1 + seed % 300, storage.data(), out);
    }
}

void test_grpc_frames() {
    const uint8_t body[] = {0, 0, 0, 0, 3, 'a', 'b', 'c', 0x80, 0, 0, 0, 4, 'x', ':', ' ', '1'};
    for (size_t step : {size_t(1), size_t(4), sizeof(body)}) {
        std::vector<uint8_t> got;
        GrpcFrameReader f(
            [](void* ctx, const uint8_t* d, size_t n) {
                static_cast<std::vector<uint8_t>*>(ctx)->insert(static_cast<std::vector<uint8_t>*>(ctx)->end(), d,
                                                                d + n);
            },
            &got);
        for (size_t i = 0; i < sizeof(body); i += step) {
            f.feed(body + i, sizeof(body) - i < step ? sizeof(body) - i : step);
        }
        TEST_ASSERT_TRUE(f.complete());
        TEST_ASSERT_EQUAL_size_t(3, got.size());
        TEST_ASSERT_EQUAL_STRING("x: 1", f.trailer());
    }
    GrpcFrameReader cut([](void*, const uint8_t*, size_t) {}, nullptr);
    cut.feed(body, 7);
    TEST_ASSERT_FALSE(cut.complete());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_valid_readings);
    RUN_TEST(test_wrapped_ring);
    RUN_TEST(test_field_precedence_and_fallback);
    RUN_TEST(test_missing_power);
    RUN_TEST(test_zero_negative_and_invalid_are_not_readings);
    RUN_TEST(test_freshness_and_status);
    RUN_TEST(test_merge_power_leaves_link_history_alone);
    RUN_TEST(test_status_poll_and_backfill_keep_power);
    RUN_TEST(test_history_gaps_and_invalid_samples);
    RUN_TEST(test_formatting);
    RUN_TEST(test_page_order);
    RUN_TEST(test_stream_matches_buffered_decoder);
    RUN_TEST(test_stream_fallback_missing_and_errors);
    RUN_TEST(test_stream_truncated_and_corrupted_input);
    RUN_TEST(test_grpc_frames);
    return UNITY_END();
}
