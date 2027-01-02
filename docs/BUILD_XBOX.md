# Building & deploying to Xbox Dev Mode

> **First-time configure failing with "RC Pass 1: rc ... no such file or
> directory"?** See docs/TROUBLESHOOTING.md — use `cmake --preset win-x64`
> (Visual Studio generator), which does not need the Windows SDK on PATH.

1. Activate **Dev Mode** on the Xbox (retail console, free dev account).
2. Visual Studio 2022/2026 -> UWP workload + **Gaming SDK**; add the Xbox platform.
3. Pair the console: Device Portal or `WebB` remote debugging.
4. Set the appx `Identity.Publisher` to your Partner Center ID (or use the
   dev-mode sideload flow with the test certificate from CI).
5. Deploy: right-click `NexusBox (Universal Windows)` -> **Deploy**. First run
   requires granting `broadFileSystemAccess` in Settings.

## Where files go

| Files | Location | Notes |
|---|---|---|
| Cores (`.dll`) | `cores/` in the repo, **before** CMake configure | Packaged into the app. NexusBox loads cores only from the package folder with `LoadPackagedLibrary`. x64 cores with UWP-safe imports only. |
| ROMs | `LocalState\roms` or `D:\roms` .. `G:\roms` (USB) | Entered via Device Portal > File explorer > LocalAppData > NexusBox > LocalState > roms, or copied to a USB drive. Sub-folders up to 2 levels deep are scanned. |
| BIOS files | `LocalState\system` | Shown in Settings. |
| Saves and SRAM | `LocalState\saves\<GameTitle>\sram.nxs`, `state.slotN.nxs` | Written by the app. |
| Core options | `LocalState\config\<core>.cfg` | Written by the app when you change an option. |

The app does **not** load cores from `D:\nexusbox\cores`. Add new cores to the
package `cores/` folder, re-run CMake, and redeploy.

## Configure commands

```bat
:: VS 2026 (CMake >= 4.2)
cmake --preset win-x64
cmake --build --preset win-x64 --config Release

:: VS 2022 fallback
cmake --preset win-x64-vs2022
```

The generated solution is `build\win-x64\NexusBox.sln`.

## CI package (GitHub Actions)

The **Build** workflow runs on `windows-latest` for `win-x64` and `win-arm64`.
It creates a throwaway self-signed certificate for `CN=NexusBox`, builds, and
packs a signed `.appx` into `AppPackages/` (sideload mode, unsigned store upload
not needed). Both packages are uploaded as workflow artifacts.

To install the CI package on a console in Dev Mode:
1. Download and extract the `NexusBox-win-x64` (or `win-arm64`) artifact.
2. Use Xbox Device Portal -> **Apps** -> **Add App** and select the `.appx` file.
   The console must trust the test certificate, or use Visual Studio Deploy.

For the x64 package, the workflow first runs `tools/update-cores.ps1`. It
downloads the core DLLs listed in `cores/cores.txt` from the libretro buildbot
`windows/x86_64/latest` folder into `cores/`. The ARM64 package gets no
downloaded cores, because the buildbot cores are x64 only.

The package is signed with a temporary CI certificate. For a permanent install,
deploy from Visual Studio or sign with your own certificate whose subject
matches the manifest `Identity.Publisher`.

## Capabilities in `Package.appxmanifest`
- `broadFileSystemAccess` — external ROM drives (`D:`-`G:`).
- `extendedExecutionUnconstrained` — keep autosave/SRAM flush running.
- `removableStorage` — USB auto-mount watcher (rescan on insert/remove).

## Quick start

1. Put x64 libretro cores in `cores/` (see `cores/README.md`). To download
   the cores listed in `cores/cores.txt` automatically, run
   `pwsh tools/update-cores.ps1` before the CMake configure step. For N64 this
   gives `parallel_n64_libretro.dll` (Angrylion software RDP); use a core
   build from 2026-12-28 or later for Diddy Kong Racing (see
   docs/TROUBLESHOOTING.md).
2. `cmake --preset win-x64` then open `build/win-x64/NexusBox.sln`, choose
   **x64 / Remote Machine**, enter the console IP, and deploy.
   (Re-run CMake whenever you add or remove a core so it is packaged.)
3. Copy ROMs to the app's `LocalState\roms` folder with Xbox Device Portal
   (File explorer > LocalAppData > NexusBox_... > LocalState > roms), or to
   `D:\roms` on a USB drive. BIOS files go in `LocalState\system`.
4. Optional: add an EmulationStation `gamelist.xml` (or `gamelist.json`) to the
   ROM folder for display titles and box art (`<image>` paths relative to the
   gamelist, e.g. `./images/game.png`).
5. Launch NexusBox: pick a game with the D-pad and press A.
   In game, press **View + Menu** (or L3 + R3) for the in-game menu
   (save/load state, core options, fast forward, reset, quit).
   Menu on the library opens Settings.

Controller mapping is positional (SNES layout): Xbox A = libretro B,
B = A, X = Y, Y = X, View = Select, Menu = Start, LB/RB = L/R, LT/RT = L2/R2.
