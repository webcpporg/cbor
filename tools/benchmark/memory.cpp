// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// Linked only into the allocation run. There is one thread and exactly one active operation.
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>

namespace {
struct allocation {
    void* base;
    std::size_t bytes;
    bool measured;
};

struct counters {
    std::size_t count;
    std::size_t live;
    std::size_t peak;
    bool enabled;
};

counters heap{};

void* reserve(std::size_t bytes, std::size_t alignment) {
    alignment = (std::max)(alignment, alignof(allocation));
    const auto payload = (std::max)(bytes, std::size_t{1});
    const auto overhead = sizeof(allocation) + alignment - 1;
    if (payload > (std::numeric_limits<std::size_t>::max)() - overhead) {
        std::abort();
    }
    auto* base = static_cast<std::byte*>(std::malloc(payload + overhead));
    if (!base)
        std::abort();
    void* pointer = base + sizeof(allocation);
    auto space = payload + alignment - 1;
    if (!std::align(alignment, payload, pointer, space))
        std::abort();
    auto* metadata = static_cast<std::byte*>(pointer) - sizeof(allocation);
    ::new (metadata) allocation{base, bytes, heap.enabled};
    if (heap.enabled) {
        ++heap.count;
        heap.live += bytes;
        heap.peak = (std::max)(heap.peak, heap.live);
    }
    return pointer;
}

void release(void* pointer) noexcept {
    if (!pointer)
        return;
    auto* metadata = static_cast<std::byte*>(pointer) - sizeof(allocation);
    auto* block = static_cast<allocation*>(static_cast<void*>(metadata));
    if (block->measured) {
        if (!heap.enabled || heap.live < block->bytes)
            std::abort();
        heap.live -= block->bytes;
    }
    std::free(block->base);
}
}  // namespace

void begin_counting() noexcept {
    heap = {0, 0, 0, true};
}

void report_allocations() noexcept {
    heap.enabled = false;
    if (heap.live != 0) {
        std::fprintf(stderr, "Operation retained %zu requested bytes after destruction\n",
                     heap.live);
        std::abort();
    }
    std::printf("%zu,%zu\n", heap.count, heap.peak);
}

void* operator new(std::size_t n) {
    return reserve(n, alignof(std::max_align_t));
}

void* operator new[](std::size_t n) {
    return ::operator new(n);
}

void* operator new(std::size_t n, std::align_val_t alignment) {
    return reserve(n, static_cast<std::size_t>(alignment));
}

void* operator new[](std::size_t n, std::align_val_t alignment) {
    return ::operator new(n, alignment);
}

void operator delete(void* p) noexcept {
    release(p);
}

void operator delete[](void* p) noexcept {
    release(p);
}

void operator delete(void* p, std::size_t) noexcept {
    release(p);
}

void operator delete[](void* p, std::size_t) noexcept {
    release(p);
}

void operator delete(void* p, std::align_val_t) noexcept {
    release(p);
}

void operator delete[](void* p, std::align_val_t) noexcept {
    release(p);
}

void operator delete(void* p, std::size_t, std::align_val_t) noexcept {
    release(p);
}

void operator delete[](void* p, std::size_t, std::align_val_t) noexcept {
    release(p);
}
