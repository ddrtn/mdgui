#pragma once

// MDGUI integration: bounded work, recursive calls, and cooperative cancellation.
#include <chrono>
#include <functional>
#include <stdexcept>

namespace tex {
struct RenderLimits {
    inline static thread_local bool active = false;
    inline static thread_local unsigned remaining = 0;
    inline static thread_local unsigned depth = 0;
    inline static thread_local std::function<bool()> cancelled;
    inline static thread_local std::chrono::steady_clock::time_point deadline;

    static void check(size_t length = 0)
    {
        if (!active) return;
        if (length > 65536 || remaining == 0)
            throw std::runtime_error("MicroTeX: work limit exceeded");
        --remaining;
        if ((remaining % 64) == 0) {
            if (cancelled && cancelled()) throw std::runtime_error("MicroTeX: cancelled");
            if (std::chrono::steady_clock::now() > deadline)
                throw std::runtime_error("MicroTeX: time limit exceeded");
        }
    }
};
struct RenderDepth {
    RenderDepth()
    {
        RenderLimits::check();
        if (RenderLimits::active && RenderLimits::depth >= 128)
            throw std::runtime_error("MicroTeX: recursion limit exceeded");
        if (RenderLimits::active) ++RenderLimits::depth;
    }
    ~RenderDepth() { if (RenderLimits::active) --RenderLimits::depth; }
};
struct RenderScope {
    explicit RenderScope(const std::function<bool()>& cancelled)
    {
        RenderLimits::remaining = 65536;
        RenderLimits::depth = 0;
        RenderLimits::cancelled = cancelled;
        RenderLimits::deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        RenderLimits::active = true;
    }
    ~RenderScope()
    {
        RenderLimits::active = false;
        RenderLimits::cancelled = {};
    }
};
} // namespace tex
