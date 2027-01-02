#pragma once
// StorageManager.h — app-local folders and removable USB drive watcher.
// - Isolated storage: ApplicationData::Current().LocalFolder() for saves/config.
// - RemovableDevices DeviceWatcher sets a rescan flag when a USB drive is
//   inserted or removed; the UI thread polls it (no UI work on the watcher thread).
#include <string>
#include <vector>
#include <atomic>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Enumeration.h>

namespace nb {

class StorageManager
{
public:
    ~StorageManager() { Shutdown(); }

    void Initialize();
    void Shutdown();

    // Canonical locations
    std::wstring SystemDir() const;      // BIOS/firmware: <local>\system
    std::wstring SavesDir()  const;      // SRAM/states:  <local>\saves
    std::wstring LocalDir()  const;

    // Every ROM root that exists: <local>\roms, then D:\roms .. G:\roms.
    std::vector<std::wstring> RomRoots() const;

    // True once after a USB drive was inserted or removed.
    bool TakeRescanRequest() { return m_rescan.exchange(false); }

private:
    void StartDeviceWatcher();

    std::wstring m_localDir;
    winrt::Windows::Devices::Enumeration::DeviceWatcher m_watcher{ nullptr };
    std::atomic<bool> m_rescan{ false };
};

} // namespace nb
