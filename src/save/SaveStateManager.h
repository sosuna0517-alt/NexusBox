#pragma once
// SaveStateManager.h — save states with the built-in LZ77 codec, async auto-save, rewind ring buffer.
// All heavy work (compression, disk IO) runs on a worker pool: the emulation
// thread only memcpy-snaps state into a staging arena (lock-free handoff).
#include <cstdint>
#include <memory>
#include <atomic>
#include <thread>
#include <vector>
#include <deque>
#include <mutex>
#include <chrono>

#include <windows.h>
#include <string>

#include "core/RetroCoreLoader.h"   // MemoryMap (complete type for the member)

namespace nb {

class SaveStateManager
{
public:
    SaveStateManager();
    ~SaveStateManager();

    // stateDir is the game's save folder (created when missing). It holds
    // sram.nxs (auto-saved SRAM) and state.slotN.nxs (save-state slots).
    bool Initialize(const MemoryMap& mem, const std::wstring& stateDir);
    void Shutdown();                    // stop the worker thread

    bool Save(int slot, std::vector<uint8_t> state);       // synchronous, user-invoked
    std::unique_ptr<std::vector<uint8_t>> Load(int slot);  // returns null if absent

    // SRAM persistence.
    void LoadSram();                    // restore sram.nxs into core memory, if present
    void FlushNow();                    // synchronous SRAM write; worker keeps running
    void FlushAll();                    // synchronous SRAM write, then stop the worker

    void CaptureRewind();               // emulation thread: snap current state
    bool RewindStep();                  // pops the newest rewind frame (deserialize)
    void SetRewindBudgetMB(size_t mb)   { m_rewindBudgetBytes = mb << 20; }

    void SetAutoSaveIntervalSec(float s){ m_autoSaveInterval = s; }

private:
    void WorkerLoop();
    void QueueAutoSave();
    void PersistSram(bool onlyIfChanged);
    void SnapshotSram(std::vector<uint8_t>& out);
    void RestoreSram(const std::vector<uint8_t>& in);
    bool WriteStateFile(const std::wstring& path, const std::vector<uint8_t>& packed);
    std::wstring SlotPath(int slot) const;

    struct MemoryMap m_mem{};
    std::vector<uint8_t> m_sramLast;              // dirty-detection baseline

    struct RewindEntry { std::vector<uint8_t> state; };
    std::deque<RewindEntry> m_rewind;             // newest at the back
    size_t m_rewindBudgetBytes = 64u << 20;       // default 64MB ring
    size_t m_rewindBytes = 0;

    std::vector<uint8_t> m_staging;               // emulation thread writes here
    std::atomic<bool>    m_stagingReady{ false };

    std::thread       m_worker;
    std::atomic<bool> m_run{ false };
    float             m_autoSaveInterval = 30.0f;
    std::chrono::steady_clock::time_point m_lastAutoSave{};
    std::wstring      m_stateDir;
    std::mutex        m_ioMutex;                  // serializes state-file writes
};

} // namespace nb
