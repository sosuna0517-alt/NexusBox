# NexusBox

A high-performance, fully native C++ emulator frontend and multi-core runtime for
**Xbox Series X|S** running in **Developer Mode (UWP / WinRT)**.

## Highlights

| Subsystem | Implementation |
|---|---|
| Language | C++20, `/await`, WinRT (`C++/WinRT`), no managed code |
| Rendering | D3D12 flip-discard swapchain at 1920x1080, V-synced present, hardware scaling (Bilinear / Integer / Nearest), optional tearing present when disabled |
| Audio | XAudio2, lock-free SPSC ring buffer, low-latency stream flags |
| Input | `Windows.Gaming.Input` polling thread, radial deadzones, triggers, positional controller mapping |
| Cores | Libretro-compatible loader (`LoadPackagedLibrary`, x64 software-rendered cores with UWP-safe imports in the package `cores` folder, e.g. `parallel_n64_libretro.dll` for N64) |
| Core options | libretro variables (SET_VARIABLES, core options v1 and v2), saved per core to `LocalState\config\<core>.cfg`, editable in game |
| States | LZ77-compressed (pure C++) save states, async SRAM auto-save, per-game folder `saves\<GameTitle>\` |
| Library | Scans `LocalState\roms` and `D:`-`G:\roms` (USB), gamelist.xml / gamelist.json titles and box art, rescan on USB mount |
| UI | 10-foot ImGui dashboard and in-game menu (save/load state, core options, fast forward, reset, quit) |
| Profiler | Frame-time OSD, memory reporting through `Windows.System.MemoryManager` |
| Netplay | UDP socket scaffold; not built and not connected to the app yet |

## Layout

```
CMakeLists.txt                    # UWP-aware CMake (VS2022 / VS2026 generator)
Package.appxmanifest              # capabilities: broadFileSystemAccess, extendedExecutionUnconstrained, removableStorage
Assets/                           # app tile, splash and store images
cores/                            # x64 libretro core DLLs: list in cores/cores.txt, DLLs not committed (packaged by CMake)
src/
  App.h / App.cpp                 # WinRT lifecycle, suspend/resume, swapchain bootstrap
  CoreEngine.h / CoreEngine.cpp   # deterministic frame-rate emulation dispatch loop
  InputManager.h / .cpp           # controller polling thread, deadzones, buttons
  render/Renderer.*               # D3D12 pipeline, scaling, ImGui, box-art textures
  audio/AudioEngine.*             # XAudio2 ring-buffer voice
  core/RetroCoreLoader.*          # libretro callbacks, core options, memory map
  save/SaveStateManager.*         # LZ77 states, SRAM autosave, per-game folder
  storage/StorageManager.*        # LocalState folders, USB drive watcher, ROM roots
  ui/Dashboard.*                  # library, settings, in-game menu, core options
  ui/Scraper.*                    # gamelist.xml / gamelist.json titles and box art
  util/LzCpp.*                    # LZ77 codec
  util/Profiler.*                 # frametime/memory counters
  util/MemoryBudget.h             # Dev Mode RAM budget guard
  net/Netplay.*                   # rollback netplay foundation (not built)
```

## Building

1. Visual Studio 2022 (17.9+) with **Universal Windows Platform** workload and
   the Xbox One / Series X|S platform (Gaming SDK).
2. Place x64 libretro cores in `cores/` (see `cores/README.md`). They are
   packaged into the app; the app loads cores only from its package folder.
   To download the current cores listed in `cores/cores.txt` automatically, run
   `pwsh tools/update-cores.ps1`.
3. `cmake --preset win-x64` (VS 2026; VS 2022 fallback: `--preset win-x64-vs2022`)
   then `cmake --build --preset win-x64 --config Release`. ARM64: preset `win-arm64`.
   The generated solution is `build\win-x64\NexusBox.sln` (re-run CMake after
   adding or removing source files or cores).
4. Deploy in **Dev Mode**: right-click `NexusBox` in Visual Studio -> Deploy.
   The GitHub Actions workflow also builds a signed `.appx` package for
   `win-x64` and `win-arm64` and uploads it as an artifact.
   See `docs/BUILD_XBOX.md`.

## Legal note

The NexusBox source repository ships **no cores, no BIOS, no copyrighted
content**. The CI workflow downloads the open-source cores listed in
`cores/cores.txt` from the libretro buildbot into the `.appx` package; remove
names there to leave cores out. Users supply their own ROMs. See
`docs/LEGAL.md`.
