#pragma once
// MemoryBudget.h — Dev Mode RAM budget guard.
// Dev Mode grants a much larger commit than retail, but exceeding the budget
// still terminates the sandbox. We track our own usage and proactively shed
// rewind buffer / shader cache when pressure rises.
#include <winrt/Windows.System.h>
#include <cstdint>

namespace nb {

class MemoryBudget
{
public:
    // AppMemoryReport is a winrt struct obtained from MemoryManager; its
    // properties are TotalCommitUsage / TotalCommitLimit.
    static uint64_t Usage()
    {
        return winrt::Windows::System::MemoryManager::GetAppMemoryReport().TotalCommitUsage();
    }
    static uint64_t Budget()
    {
        return winrt::Windows::System::MemoryManager::GetAppMemoryReport().TotalCommitLimit();
    }

    static bool Pressure()
    {
        const uint64_t budget = Budget();
        return budget > 0 && Usage() > budget * 85 / 100;
    }
};

} // namespace nb
