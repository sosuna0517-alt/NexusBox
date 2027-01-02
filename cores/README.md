# cores

Put x64 libretro core DLLs here (for example `snes9x_libretro.dll`,
`fceumm_libretro.dll`, `parallel_n64_libretro.dll`), then re-run CMake and
redeploy. They are packaged into the app's `cores` folder, which is the only
place Xbox lets NexusBox load DLLs from.

A core must load in a UWP package: it must not import desktop-only DLLs such as
`opengl32.dll`, `shell32.dll` or the VC++ runtime. The x64 cores on the libretro
buildbot (folder `nightly/windows/x86_64/latest`) use only `kernel32`, `msvcrt`
and `ws2_32`, so they work. Only software-rendered cores are supported.

## Automatic update

Run `pwsh tools/update-cores.ps1` (or `powershell -File tools\update-cores.ps1`).
The script reads `cores/cores.txt`, downloads `<name>_libretro.dll.zip` from
`https://buildbot.libretro.com/nightly/windows/x86_64/latest`, and writes
`cores/<name>_libretro.dll`. Re-run CMake configure afterwards so the new
DLLs are packaged.

The GitHub Actions workflow runs the same script for the x64 package. Edit
`cores/cores.txt` to add or remove cores. The core DLLs stay untracked (the
`.gitignore` excludes them), so they are never committed.

For Nintendo 64 use `parallel_n64_libretro.dll` (Angrylion software RDP). Use a
build from 2026-12-28 or later: older builds draw Diddy Kong Racing's F3DDKR
microcode as broken triangles. See docs/TROUBLESHOOTING.md.
