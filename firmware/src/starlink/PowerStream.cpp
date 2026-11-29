#include "PowerStream.h"

namespace starlink {

namespace {
// Field numbers: see HistoryDecoder.cpp.
constexpr uint32_t kRespStatus = 2, kRespDishGetHistory = 2006;
constexpr uint32_t kStatusCode = 1;
constexpr uint32_t kCurrent = 1, kPowerIn = 1010, kPowerConsumptionW = 1012;
constexpr uint8_t kFrameTrailer = 0x80, kFrameCompressed = 0x01;
}  // namespace

void GrpcFrameReader::feed(const uint8_t* data, size_t len) {
    while (len && !_failed) {
        if (_left == 0) {  // collecting a frame header
            _header[_headerLen++] = *data++;
            len--;
            if (_headerLen < sizeof(_header)) continue;
            _headerLen = 0;
            if (_header[0] & kFrameCompressed) {
                _failed = true;
                return;
            }
            _inTrailer = (_header[0] & kFrameTrailer) != 0;
            _left = (uint32_t(_header[1]) << 24) | (uint32_t(_header[2]) << 16) | (uint32_t(_header[3]) << 8) |
                    _header[4];
            continue;
        }
        const size_t n = len < _left ? len : _left;
        if (_inTrailer) {
            for (size_t i = 0; i < n && _trailerLen + 1 < sizeof(_trailer); ++i) {
                _trailer[_trailerLen++] = static_cast<char>(data[i]);
            }
            _trailer[_trailerLen] = '\0';
        } else {
            _sink(_ctx, data, n);
        }
        data += n;
        len -= n;
        _left -= n;
    }
}

void PowerStream::feed(const uint8_t* data, size_t len) {
    while (len && !_failed) {
        size_t used = 1;
        if (_state == State::Skip || _state == State::Capture) {
            used = len < _left ? len : static_cast<size_t>(_left);
        }
        if (_level != Level::Response) {
            if (used > _subLeft) {  // a field overruns its message
                _failed = true;
                return;
            }
            _subLeft -= used;
        }

        if (_state == State::Skip) {
            _left -= used;
            if (_left == 0) endField();
        } else if (_state == State::Capture) {
            memcpy(_storage + _captured, data, used);
            _captured += used;
            _left -= used;
            if (_left == 0) {
                _count = _captured / 4;
                endField();
            }
        } else {
            const uint8_t byte = *data;
            if (_shift >= 64) {
                _failed = true;
                return;
            }
            _varint |= uint64_t(byte & 0x7F) << _shift;
            _shift += 7;
            if (!(byte & 0x80)) {
                const uint64_t v = _varint;
                _varint = 0;
                _shift = 0;
                if (_state == State::Tag) {
                    _field = static_cast<uint32_t>(v >> 3);
                    const unsigned wire = v & 7;
                    if (_field == 0) {
                        _failed = true;
                    } else if (wire == 0) {
                        _state = State::VarintValue;
                    } else if (wire == 2) {
                        _state = State::Length;
                    } else if (wire == 1 || wire == 5) {
                        _left = wire == 1 ? 8 : 4;
                        _state = State::Skip;
                    } else {
                        _failed = true;
                    }
                } else if (_state == State::VarintValue) {
                    onVarint(v);
                } else {
                    onLength(v);
                }
            }
        }
        data += used;
        len -= used;
        // Leaving a submessage, which must end on a field boundary.
        if (_level != Level::Response && _subLeft == 0) {
            if (_state != State::Tag || _shift != 0) {
                _failed = true;
            } else {
                _level = Level::Response;
            }
        }
    }
}

void PowerStream::onVarint(uint64_t v) {
    if (_level == Level::History && _field == kCurrent) {
        _current = v;
        _haveCurrent = true;
    } else if (_level == Level::Status && _field == kStatusCode) {
        _apiError = static_cast<int32_t>(v);
    }
    endField();
}

void PowerStream::onLength(uint64_t n) {
    if (_level == Level::Response && (_field == kRespStatus || _field == kRespDishGetHistory)) {
        if (_field == kRespDishGetHistory) _haveHistory = true;
        _level = _field == kRespStatus ? Level::Status : Level::History;
        _subLeft = n;
        endField();  // an empty one is left again by feed()
        return;
    }
    // power_consumption_w wins over power_in, whichever comes first.
    const bool power = _level == Level::History &&
                       (_field == kPowerConsumptionW || (_field == kPowerIn && _source != kPowerConsumptionW));
    _left = n;
    if (power && n > 0 && n % 4 == 0 && n <= kStorageBytes) {
        _source = _field;
        _captured = 0;
        _count = 0;  // until the whole array has arrived
        _state = State::Capture;
    } else if (n > 0) {
        _state = State::Skip;
    } else {
        endField();
    }
}

void PowerStream::endField() { _state = State::Tag; }

DecodeResult PowerStream::finish(DishHistory& out, int32_t* apiErrorCode) const {
    out = DishHistory{};
    if (apiErrorCode) *apiErrorCode = _apiError;
    if (_failed || _state != State::Tag || _shift != 0 || _level != Level::Response) return DecodeResult::Malformed;
    if (_apiError != 0) return DecodeResult::ApiError;
    if (!_haveHistory) return DecodeResult::NotADish;
    if (_haveCurrent) out.current = _current;
    if (_count) out.powerW = {_storage, _count};
    return DecodeResult::Ok;
}

}  // namespace starlink
