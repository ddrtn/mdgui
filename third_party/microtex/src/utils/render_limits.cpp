#include "render_limits.h"

namespace tex {
// A single definition also avoids duplicate TLS initialization thunks on MinGW 14.
thread_local bool RenderLimits::active = false;
thread_local unsigned RenderLimits::remaining = 0;
thread_local unsigned RenderLimits::depth = 0;
thread_local std::function<bool()> RenderLimits::cancelled;
thread_local std::chrono::steady_clock::time_point RenderLimits::deadline;
} // namespace tex
