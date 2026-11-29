#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "HistoryDecoder.h"

// Incremental decoders for reading power out of get_history as it arrives.
// The response is ~22 KB; holding all of it every few seconds left the WiFi
// stack too little heap to receive it. Pure C++; host-tested in
// test/test_power.

namespace starlink {

// Where decoded bytes go, in pieces of any size.
using ByteSink = void (*)(void* ctx, const uint8_t* data, size_t len);

// Splits a gRPC-Web body: 1 flag byte + 4-byte big-endian length + payload,
// repeated. Data payloads go to the sink; the trailer frame is kept as text.
class GrpcFrameReader {
public:
    GrpcFrameReader(ByteSink sink, void* ctx) : _sink(sink), _ctx(ctx) {}

    void feed(const uint8_t* data, size_t len);
    // True if everything fed so far was whole, uncompressed frames.
    bool complete() const { return !_failed && _headerLen == 0 && _left == 0; }
    // "name: value" lines of the trailer frame, NUL-terminated (truncated if
    // longer than the buffer). "" if none arrived.
    const char* trailer() const { return _trailer; }

private:
    ByteSink _sink;
    void* _ctx;
    uint8_t _header[5] = {};
    size_t _headerLen = 0;
    uint32_t _left = 0;  // payload bytes left in the current frame
    bool _inTrailer = false;
    bool _failed = false;
    char _trailer[160] = "";
    size_t _trailerLen = 0;
};

// Decodes Response { status = 2; dish_get_history = 2006 }, keeping only
// `current` and the power array (power_consumption_w, else power_in).
class PowerStream {
public:
    static constexpr size_t kMaxSamples = 900;  // the dish's ring length
    static constexpr size_t kStorageBytes = kMaxSamples * 4;

    // `storage`: kStorageBytes, which must outlive the DishHistory.
    explicit PowerStream(uint8_t* storage) : _storage(storage) {}

    void feed(const uint8_t* data, size_t len);
    static void sink(void* ctx, const uint8_t* data, size_t len) { static_cast<PowerStream*>(ctx)->feed(data, len); }

    // Call after the last byte. Same results as decodeGetHistory(); `out`
    // gets `current` and `powerW` only. An array longer than kMaxSamples is
    // ignored.
    DecodeResult finish(DishHistory& out, int32_t* apiErrorCode = nullptr) const;

private:
    enum class State : uint8_t { Tag, VarintValue, Length, Skip, Capture };
    enum class Level : uint8_t { Response, Status, History };

    void onVarint(uint64_t v);
    void onLength(uint64_t n);
    void endField();

    uint8_t* _storage;
    State _state = State::Tag;
    Level _level = Level::Response;
    uint64_t _varint = 0;
    unsigned _shift = 0;
    uint32_t _field = 0;
    uint64_t _left = 0;     // bytes left to skip or capture
    uint64_t _subLeft = 0;  // bytes left in the current submessage
    size_t _captured = 0;   // bytes written by the current Capture

    bool _failed = false;
    bool _haveHistory = false;
    bool _haveCurrent = false;
    uint64_t _current = 0;
    int32_t _apiError = 0;
    uint32_t _source = 0;  // field number the stored array came from; 0 = none
    size_t _count = 0;
};

}  // namespace starlink
