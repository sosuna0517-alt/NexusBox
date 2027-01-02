// StorageManager.cpp — UWP isolated storage + removable USB ROM drives.
// Note: the desktop-only API surface (CreateDirectoryW, PathFileExistsW,
// FindFirstFileExW) is not present in the UWP compile partition. All file
// enumeration/creation goes through std::filesystem (CRT-backed, UWP-safe)
// and winrt::Windows::Storage for the app-local root.
#include "StorageManager.h"

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;
using winrt::Windows::Devices::Enumeration::DeviceClass;
using winrt::Windows::Devices::Enumeration::DeviceInformation;
using winrt::Windows::Devices::Enumeration::DeviceInformationUpdate;
using winrt::Windows::Devices::Enumeration::DeviceWatcher;

namespace nb
{

static void EnsureDir(std::wstring const& path)
{
    std::error_code ec;
    fs::create_directories(fs::path(path), ec);   // no-op when it exists
}

void StorageManager::Initialize()
{
    if (!m_localDir.empty()) return;
    m_localDir = winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path().c_str();
    EnsureDir(m_localDir + L"\\system");
    EnsureDir(m_localDir + L"\\saves");
    EnsureDir(m_localDir + L"\\roms");
    EnsureDir(m_localDir + L"\\config");
    StartDeviceWatcher();
}

void StorageManager::Shutdown()
{
    if (m_watcher)
    {
        try { m_watcher.Stop(); } catch (...) {}
        m_watcher = nullptr;
    }
}

std::wstring StorageManager::SystemDir() const { return m_localDir + L"\\system"; }
std::wstring StorageManager::SavesDir()  const { return m_localDir + L"\\saves"; }
std::wstring StorageManager::LocalDir()  const { return m_localDir; }

void StorageManager::StartDeviceWatcher()
{
    try
    {
        m_watcher = DeviceInformation::CreateWatcher(DeviceClass::PortableStorageDevice());
        // Watcher events run on a thread-pool thread: only set a flag there.
        m_watcher.Added([this](DeviceWatcher const&, DeviceInformation const&)
        {
            m_rescan = true;
        });
        m_watcher.Removed([this](DeviceWatcher const&, DeviceInformationUpdate const&)
        {
            m_rescan = true;
        });
        m_watcher.Start();
    }
    catch (...)
    {
        // Watcher is not available in every SKU; the Rescan button still works.
        m_watcher = nullptr;
    }
}

std::vector<std::wstring> StorageManager::RomRoots() const
{
    std::vector<std::wstring> roots;
    if (!m_localDir.empty()) roots.push_back(m_localDir + L"\\roms");
    for (wchar_t d : { L'D', L'E', L'F', L'G' })
    {
        const std::wstring root = std::wstring(1, d) + L":\\roms";
        std::error_code ec;
        if (fs::is_directory(root, ec)) roots.push_back(root);
    }
    return roots;
}

} // namespace nb
