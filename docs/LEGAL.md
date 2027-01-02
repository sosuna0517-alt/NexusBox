# Legal

NexusBox is a frontend only. The source repository does not bundle:

- Emulator cores protected by third-party licenses unless the license permits it.
- Console BIOS/firmware images.
- Commercial game content.

The GitHub Actions build can download the open-source libretro cores listed in
`cores/cores.txt` from the libretro buildbot into the `.appx` artifact. Those
cores keep their own licenses and source repositories. Edit or empty
`cores/cores.txt` to change what the package includes.

Users must own the games they play. Emulation itself is legal; distribution of
encrypted system files and copyrighted ROMs is not.
