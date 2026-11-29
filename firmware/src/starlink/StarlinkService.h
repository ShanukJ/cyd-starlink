#pragma once

#include <atomic>
#include <mutex>

#include "GrpcWebTransport.h"
#include "HistoryBuffer.h"
#include "StarlinkClient.h"
#include "StarlinkSnapshot.h"
#include "StarlinkStatus.h"

namespace starlink {

// Polls the dish on the network task with retry/backoff and publishes
// thread-safe snapshots.
class StarlinkService {
public:
    StarlinkService() : _client(_transport) {}

    // Network task only. `networkUp`: station connected and not in setup.
    void loop(uint32_t now, bool networkUp, const char* host, uint32_t pollMs);

    StarlinkSnapshot snapshot() const;  // any task

    // Copies the history into `out` if it changed since `version` (any task).
    // Returns true if `out` was updated.
    bool copyHistory(HistoryBuffer& out, uint32_t& version) const;

    // While true, power is refetched every kPowerPollMs (any task). Off
    // otherwise: the dish sends its whole ~22 KB history each time.
    void setPowerWanted(bool wanted) { _powerWanted = wanted; }

private:
    void poll(uint32_t now);
    void backfillHistory();  // after a (re)connection
    void fetchPower(uint32_t now);
    void storePower(const DishHistory& h);
    void powerFailed(PowerFetch why, const char* reason);
    void publish();  // also re-evaluates health and logs changes

    GrpcWebTransport _transport;
    StarlinkClient _client;

    // Network-task state
    LinkState _state = LinkState::Waiting;
    char _host[16] = "";
    uint32_t _nextPoll = 0;
    uint32_t _pollMs = 2000;
    uint16_t _failures = 0;
    const char* _lastError = "";
    ClientResult _lastResult = ClientResult::Ok;
    Health _health;
    StarlinkStatus _last;
    bool _hasStatus = false;
    uint32_t _lastOkMs = 0;
    uint32_t _lastRttMs = 0;
    uint32_t _lastSummaryMs = 0;
    uint32_t _pollsSinceSummary = 0;

    bool _wantBackfill = false;  // fetch the dish's history after (re)connecting

    std::atomic<bool> _powerWanted{false};
    PowerTelemetry _power;
    uint32_t _lastPowerMs = 0;
    bool _powerFetched = false;  // _lastPowerMs is meaningful

    mutable std::mutex _historyMutex;
    HistoryBuffer _history;  // guarded by _historyMutex

    mutable std::mutex _mutex;
    StarlinkSnapshot _snapshot;  // guarded by _mutex
};

}  // namespace starlink
