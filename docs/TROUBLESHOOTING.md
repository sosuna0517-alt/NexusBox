# Troubleshooting

## "The C++ compiler is not able to compile a simple test program" (`RC Pass 1: rc /fo ... no such file or directory`)

**Symptom** (seen with CMake 4.3 + VS 2026 Community, `x64-Debug` preset):

```
CMake Error at .../CMakeTestCXXCompiler.cmake:73 (message):
  The C++ compiler "cl.exe" is not able to compile a simple test program.
  ...
  RC Pass 1: command "rc /fo CMakeFiles\cmTC_xxx.dir/manifest.res ..." failed
  no such file or directory
  ninja: build stopped: subcommand failed.
```

**Root cause:** the Ninja generator relies on the shell environment having the
Windows SDK tools on PATH. If the Windows SDK is not installed, or the shell is
not a Visual Studio developer environment, `rc.exe` (Resource Compiler) and
`mt.exe` (Manifest Tool, `--mt=CMAKE_MT-NOTFOUND` in the link line) are not
found, and every CMake compiler test fails at the manifest step.

**Fix (pick one):**

1. **Use the Visual Studio generator (recommended).** Run
   `cmake --preset win-x64` — the repo's `CMakePresets.json` selects
   `Visual Studio 18 2026`, which locates the SDK itself and does not depend on
   PATH. In Visual Studio: *Tools → Options → CMake → switch the configuration
   provider to "Visual Studio" presets*, or just pick the `win-x64` preset.

2. **Install the missing VS components.** Visual Studio Installer → Modify →
   under "Desktop development with C++", check:
   - **Windows 11 SDK (latest)**
   - **Universal Windows Platform tools** (required for UWP/Xbox builds)
   - **C++ Universal Windows Platform build tools**

3. **If you must use Ninja**, launch the shell from
   *Start → Visual Studio 2026 → Developer PowerShell* (vcvars64 + vcvarsuwp
   are run for you), not a plain `cmd.exe`/`pwsh`:

   ```powershell
   # Developer PowerShell for VS 2026
   cmake -B out/build/x64-Debug -S . -G Ninja `
     -DCMAKE_SYSTEM_NAME=WindowsStore -DCMAKE_SYSTEM_VERSION=10.0 `
     -DCMAKE_CXX_COMPILER=cl
   ```

## "Could not find any instance of Visual Studio"

- VS 2026 needs **CMake ≥ 4.2** for the `Visual Studio 18 2026` generator.
  Older CMake only knows `Visual Studio 17 2022` — use the `win-x64-vs2022`
  preset instead, or upgrade CMake.

## Linker errors about missing `windowsapp.lib` / WinRT headers

- UWP toolset not selected. Confirm `CMAKE_SYSTEM_NAME=WindowsStore` was set at
  configure time (the presets do this; the top-level `CMakeLists.txt` hard-guards
  it too).

## Xbox Dev Mode deployment fails / capability rejected

- `broadFileSystemAccess` and `extendedExecutionUnconstrained` are restricted
  capabilities; for sideload testing you may need to strip them from
  `Package.appxmanifest` (see docs/BUILD_XBOX.md).

## "Could not load core ... error 126" or "No core installed"

- Cores must be x64 builds that load in a UWP package, placed in the package
  `cores/` folder. The app cannot load DLLs from `D:\nexusbox\cores` or other
  external folders. Run `pwsh tools/update-cores.ps1` to download the cores in
  `cores/cores.txt`.
- After adding a core DLL to `cores/`, re-run CMake configure so the file is
  added to the Visual Studio project, then rebuild and redeploy.
- Cores that import desktop-only DLLs (for example `opengl32.dll`,
  `shell32.dll` or the VC++ runtime) will not load on Xbox.

## A core option change does nothing

- Some cores read an option only at game start or after a reset. Change the
  option, then use **Reset game** in the in-game menu.
- Values are saved to `LocalState\config\<core>.cfg`.

## Diddy Kong Racing draws large broken triangles or flat color shapes

- **Cause:** Diddy Kong Racing uses its own N64 graphics microcode (F3DDKR).
  Old builds of the ParaLLEl N64 core (and its Angrylion software renderer)
  draw this microcode wrong in the fast HLE RSP path. The picture breaks into
  large triangles and color bands, mostly during the intro and transitions.
  The libretro core fixed this on 2026-12-28 (F3DDKR triangle decode, near
  plane clipping, texture coordinates and cull flag).
- **Fix 1 (best): use a newer core build.** Run
  `pwsh tools/update-cores.ps1`. It downloads the newest
  `parallel_n64_libretro.dll` from the libretro buildbot into `cores/`.
  Then re-run CMake configure, rebuild and redeploy. To do it by hand,
  download `parallel_n64_libretro.dll.zip` from
  `https://buildbot.libretro.com/nightly/windows/x86_64/latest/` and extract
  the DLL into `cores/`. Use a build dated **2026-12-28 or later**.
  (The RetroArch UWP `.7z` package does not contain core DLLs.)
- **Fix 2 (no new core): switch the RSP plugin.** In game, press
  **View + Menu**, open **Core options**, set **RSP Plugin** to **Cxd4** (or
  **ParaLLEl** if listed). Then choose **Quit to library** and start the game
  again. This uses accurate LLE emulation of the N64 signal processor. It can
  be slower than **Auto** / **HLE**.
- **Not a frontend fault:** NexusBox only uploads the frame the core sends.
  The colors are correct and other N64 scenes draw cleanly.

## Box art does not show

- Images must exist on disk at the path given in `<image>` in `gamelist.xml`,
  relative to the gamelist folder. PNG and JPEG are supported.
- Press **Rescan** in the library after adding a gamelist.
