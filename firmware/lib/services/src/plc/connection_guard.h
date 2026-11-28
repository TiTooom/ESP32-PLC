// Keeps the few connections of the web server usable: how many one machine may hold, and
// how long one transfer may last.
#pragma once

#include <cstddef>
#include <cstdint>

namespace plc {

inline constexpr size_t kMaxPerMachine = 3;
inline constexpr uint32_t kTransferMs = 10000;  // to receive a request, or to send an answer
// A connection silent for longer starts a new transfer. Well above the wait of the server
// for the next bytes of one under way.
inline constexpr uint32_t kQuietMs = 5000;

// Used by one task.
class ConnectionGuard {
public:
    static constexpr size_t kMaxSockets = 8;

    // False if there is no room. A machine that holds its share gives up the connection
    // left quiet the longest, named in drop (else -1) for the server to close: one may be
    // a connection that its machine lost without closing it.
    bool open(int socket, uint32_t machine, uint32_t nowMs, int& drop)
    {
        drop = -1;
        close(socket);
        Entry* free = nullptr;
        Entry* quietest = nullptr;
        size_t held = 0;
        for (Entry& entry : entries_) {
            if (!entry.used) {
                free = &entry;
            } else if (entry.machine == machine) {
                ++held;
                if (quietest == nullptr ||
                    nowMs - entry.latestMs > nowMs - quietest->latestMs) {
                    quietest = &entry;
                }
            }
        }
        if (held >= kMaxPerMachine) {
            drop = quietest->socket;
            free = quietest;
        }
        if (free == nullptr) return false;
        *free = {};
        free->used = true;
        free->socket = socket;
        free->machine = machine;
        free->latestMs = nowMs;
        return true;
    }

    void close(int socket)
    {
        Entry* entry = find(socket);
        if (entry != nullptr) *entry = {};
    }

    // Before each read or write. False once the transfer under way has lasted too long,
    // and for a socket that is not open.
    bool mayTransfer(int socket, uint32_t nowMs)
    {
        Entry* entry = find(socket);
        if (entry == nullptr) return false;
        if (!entry->busy || nowMs - entry->latestMs > kQuietMs) {
            entry->busy = true;
            entry->startMs = nowMs;
        }
        entry->latestMs = nowMs;
        return nowMs - entry->startMs < kTransferMs;
    }

    // A transfer has ended: the next one starts its own delay.
    void done(int socket)
    {
        Entry* entry = find(socket);
        if (entry != nullptr) entry->busy = false;
    }

private:
    struct Entry {
        bool used = false;
        bool busy = false;
        int socket = 0;
        uint32_t machine = 0;
        uint32_t startMs = 0;
        uint32_t latestMs = 0;
    };

    Entry* find(int socket)
    {
        for (Entry& entry : entries_) {
            if (entry.used && entry.socket == socket) return &entry;
        }
        return nullptr;
    }

    Entry entries_[kMaxSockets];
};

}  // namespace plc
