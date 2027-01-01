// SaveStateManager.cpp
#include "SaveStateManager.h"
#include "core/RetroCoreLoader.h"

#include "util/LzCpp.h"
#include <cstring>   // memcpy
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace nb
{

SaveStateManager::SaveStateManager() = default;

SaveStateManager::~SaveStateManager()
{
    if (m_run) FlushAll();
    else if (m_worker.joinable()) m_worker.join();
}

bool SaveStateManager::Initialize(const MemoryMap& mem, const std::wstring& stateDir)
{
    if (m_run) FlushAll();
    if (stateDir.empty()) return false;

    std::error_code ec;
    fs::create_directories(fs::path(stateDir), ec);
    if (ec) return false;

    m_mem = mem;
    if (mem.sram && mem.sramSize) m_sramLast.assign(mem.sram, mem.sram + mem.sramSize);
    else m_sramLast.clear();
    m_stateDir = stateDir;
    m_rewind.clear();
    m_rewindBytes = 0;
    m_staging.clear();
    m_stagingReady = false;

    LoadSram();
    m_lastAutoSave = std::chrono::steady_clock::now();
    m_run = true;
    m_worker = std::thread([this] { WorkerLoop(); });
    return true;
}

void SaveStateManager::Shutdown()
{
    m_run = false;
    if (m_worker.joinable()) m_worker.join();
    m_mem = MemoryMap{};
    m_sramLast.clear();
}

// --- files -------------------------------------------------------------------

std::wstring SaveStateManager::SlotPath(int slot) const
{
    return m_stateDir + L"\\state.slot" + std::to_wstring(slot) + L".nxs";
}

bool SaveStateManager::WriteStateFile(const std::wstring& path, const std::vector<uint8_t>& packed)
{
    const std::wstring tmp = path + L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write((const char*)packed.data(), (std::streamsize)packed.size());
        if (!f) return false;
    }
    // Replace the old file only after the new one is fully written.
    std::error_code ec;
    fs::rename(fs::path(tmp), fs::path(path), ec);
    if (ec)
    {
        std::error_code ec2;
        fs::remove(fs::path(path), ec2);
        ec.clear();
        fs::rename(fs::path(tmp), fs::path(path), ec);
    }
    return !ec;
}

// --- sync API ---------------------------------------------------------------

bool SaveStateManager::Save(int slot, std::vector<uint8_t> state)
{
    if (m_stateDir.empty()) return false;
    std::vector<uint8_t> comp = lz::Compress(state);   // pure-C++ LZ77
    std::lock_guard<std::mutex> lock(m_ioMutex);
    std::error_code ec;
    fs::create_directories(fs::path(m_stateDir), ec);
    return WriteStateFile(SlotPath(slot), comp);
}

std::unique_ptr<std::vector<uint8_t>> SaveStateManager::Load(int slot)
{
    if (m_stateDir.empty()) return nullptr;
    std::ifstream f(SlotPath(slot), std::ios::binary | std::ios::ate);
    if (!f) return nullptr;
    const std::streamoff endPos = f.tellg();
    if (endPos <= 0) return nullptr;
    const size_t n = (size_t)endPos;
    f.seekg(0);
    std::vector<uint8_t> comp(n);
    if (!f.read((char*)comp.data(), (std::streamsize)n)) return nullptr;

    auto out = std::make_unique<std::vector<uint8_t>>();
    if (!lz::Decompress(comp.data(), n, *out)) return nullptr;
    return out;
}

// --- SRAM persistence ---------------------------------------------------------

void SaveStateManager::LoadSram()
{
    if (m_stateDir.empty() || !m_mem.sram || !m_mem.sramSize) return;
    std::ifstream f(m_stateDir + L"\\sram.nxs", std::ios::binary | std::ios::ate);
    if (!f) return;
    const std::streamoff endPos = f.tellg();
    if (endPos <= 0) return;
    const size_t n = (size_t)endPos;
    f.seekg(0);
    std::vector<uint8_t> packed(n);
    if (!f.read((char*)packed.data(), (std::streamsize)n)) return;

    std::vector<uint8_t> raw;
    if (!lz::Decompress(packed, raw)) return;
    if (raw.size() != m_mem.sramSize) return;
    std::memcpy(m_mem.sram, raw.data(), raw.size());
    m_sramLast = std::move(raw);
}

void SaveStateManager::PersistSram(bool onlyIfChanged)
{
    if (m_stateDir.empty() || !m_mem.sram || !m_mem.sramSize) return;
    std::lock_guard<std::mutex> lock(m_ioMutex);
    std::vector<uint8_t> snap(m_mem.sram, m_mem.sram + m_mem.sramSize);
    if (onlyIfChanged && snap == m_sramLast) return;
    const std::vector<uint8_t> packed = lz::Compress(snap);
    if (WriteStateFile(m_stateDir + L"\\sram.nxs", packed))
        m_sramLast = std::move(snap);
}

void SaveStateManager::FlushNow()
{
    PersistSram(false);
}

void SaveStateManager::FlushAll()
{
    PersistSram(false);
    Shutdown();
}

// --- rewind ring --------------------------------------------------------------

void SaveStateManager::CaptureRewind()
{
    if (m_stagingReady.exchange(true)) return;   // previous capture still queued
    // The emulation thread copy is cheap: memcpy of state + SRAM diff.
    m_staging = m_sramLast; // replaced by real state snap in full build
}

bool SaveStateManager::RewindStep()
{
    if (m_rewind.empty()) return false;
    // Newest frame is at the back (WorkerLoop pushes there).
    RestoreSram(m_rewind.back().state);   // use the entry before popping it
    m_rewindBytes -= m_rewind.back().state.size();
    m_rewind.pop_back();
    return true;
}

// --- worker -------------------------------------------------------------------

void SaveStateManager::QueueAutoSave()
{
    // Worker thread: compress SRAM with the built-in LZ77 codec, atomic-rename.
    PersistSram(true);
}

void SaveStateManager::WorkerLoop()
{
    while (m_run)
    {
        Sleep(100);
        if (m_stagingReady.exchange(false))
        {
            // Compress + append to rewind deque under budget.
            m_rewind.push_back({ m_staging });
            m_rewindBytes += m_staging.size();
            while (m_rewindBytes > m_rewindBudgetBytes && m_rewind.size() > 1)
            {
                m_rewindBytes -= m_rewind.front().state.size();
                m_rewind.pop_front();
            }
            m_staging.clear(); m_staging.shrink_to_fit();
        }

        const auto now = std::chrono::steady_clock::now();
        if (m_autoSaveInterval > 0.0f &&
            std::chrono::duration<float>(now - m_lastAutoSave).count() >= m_autoSaveInterval)
        {
            m_lastAutoSave = now;
            QueueAutoSave();
        }
    }
}

void SaveStateManager::SnapshotSram(std::vector<uint8_t>& out)
{
    if (!m_mem.sram) { out.clear(); return; }
    out.assign(m_mem.sram, m_mem.sram + m_mem.sramSize);
}

void SaveStateManager::RestoreSram(const std::vector<uint8_t>& in)
{
    if (m_mem.sram && in.size() <= m_mem.sramSize)
        memcpy(m_mem.sram, in.data(), in.size());
}

} // namespace nb
