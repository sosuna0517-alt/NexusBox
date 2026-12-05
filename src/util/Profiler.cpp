// Profiler.cpp
#include "Profiler.h"
// windows.h must come first: it defines the target architecture (_ARM64_/_AMD64_)
// that profileapi.h / synchapi.h require.
#include <windows.h>
#include <winrt/Windows.System.h>
#include <profileapi.h>
#include <synchapi.h>

namespace nb {

double Profiler::NowUs()
{
    LARGE_INTEGER f{}, now{};
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1'000'000.0 / (double)f.QuadPart;
}

double Profiler::MemMB()
{
    // UWP AppMemoryReport: usage vs the Dev Mode budget. Series X|S Dev Mode
    // builds get far more RAM than retail; we still guard against termination.
    auto report = winrt::Windows::System::MemoryManager::GetAppMemoryReport();
    const uint64_t usage = report.TotalCommitUsage();
    const uint64_t limit = report.TotalCommitLimit();
    (void)limit;
    return (double)usage / (1024.0 * 1024.0);
}

} // namespace nb
