// A buffer placed just before an inaccessible page: reading past its end crashes the test.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

class GuardedBuffer {
public:
    static constexpr size_t kCapacity = 128 * 1024;  // multiple of the page size

    GuardedBuffer()
    {
#ifdef _WIN32
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        const size_t page = info.dwPageSize;
        void* memory = VirtualAlloc(nullptr, kCapacity + page, MEM_RESERVE | MEM_COMMIT,
                                    PAGE_READWRITE);
        DWORD previous = 0;
        if (memory == nullptr ||
            VirtualProtect(static_cast<uint8_t*>(memory) + kCapacity, page, PAGE_NOACCESS,
                           &previous) == 0) {
            fail();
        }
#else
        const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        void* memory = mmap(nullptr, kCapacity + page, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory == MAP_FAILED ||
            mprotect(static_cast<uint8_t*>(memory) + kCapacity, page, PROT_NONE) != 0) {
            fail();
        }
#endif
        base_ = static_cast<uint8_t*>(memory);
    }

    GuardedBuffer(const GuardedBuffer&) = delete;
    GuardedBuffer& operator=(const GuardedBuffer&) = delete;

    // Copies the bytes so that they end `slack` bytes before the guard page.
    // The rest of the buffer is filled with a non-zero pattern.
    uint8_t* assign(const uint8_t* source, size_t size, size_t slack = 0)
    {
        if (size + slack > kCapacity) {
            fail();
        }
        std::memset(base_, 0xA5, kCapacity);
        uint8_t* start = base_ + kCapacity - slack - size;
        if (size != 0) {
            std::memcpy(start, source, size);
        }
        return start;
    }

    // Same as assign, without refilling the rest of the buffer (for long random runs).
    uint8_t* assignFast(const uint8_t* source, size_t size)
    {
        if (size > kCapacity) {
            fail();
        }
        uint8_t* start = base_ + kCapacity - size;
        if (size != 0) {
            std::memcpy(start, source, size);
        }
        return start;
    }

private:
    [[noreturn]] static void fail()
    {
        std::fputs("GuardedBuffer: setup failed\n", stderr);
        std::exit(70);
    }

    uint8_t* base_ = nullptr;  // released when the test process exits
};
