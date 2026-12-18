# Building ManagerC

Run `make help` for the full target list.

## Linux (native)

Requirements: `clang`/`gcc`, `make`, `libsdl2-dev`, `libfreetype-dev`, OpenGL dev headers.
For C/C++ indexing, `libclang` (`libclang1-14` or newer) is loaded dynamically at runtime via `dlopen` (not required to build or to index Python/Java/C#/ASM repos; set `LIBCLANG_PATH` to override).

```bash
make -j$(nproc)          # Build single executable: bin/ManagerC
make -j$(nproc) test     # Full gate: fixtures, contracts, profiler, ASan/UBSan stress & controls
make bench               # Benchmark ManagerC (set RAMSHACKLE=/path to include a second repo)
```

CLI subcommands built into `ManagerC`:
- `ManagerC [project_dir | index.mcidx]` — launch GUI viewer
- `ManagerC --introspect --dir <repo> --out <out.mcidx>` — index a repository
- `ManagerC --dump <index.mcidx> [--fn NAME]` — inspect an index
- `ManagerC --diff-contracts <prev.mcidx> <curr.mcidx> <out.mcdiff>` — structural diff
- `ManagerC --prof-dump <trace.spall> [--spikes MS]` — inspect profiler traces

## Windows 64-bit (cross-compiled from Linux)

Requirements: `x86_64-w64-mingw32-gcc-posix` / `g++-posix` (`g++-mingw-w64-x86-64-posix`), `curl`, `tar`, `7z` (`p7zip-full`), and optionally `wine64` for `make win-test`.

```bash
make -j$(nproc) win      # Auto-fetches SDL2 + FreeType + LLVM 14 libclang into build/win64/deps/
                         # Produces self-contained portable bundle in bin/win64/
make win-test            # Smoke-tests ManagerC.exe under wine64
```

`bin/win64/` contains a single executable (`ManagerC.exe`, statically linked against `libgcc`, `libstdc++`, `libwinpthread`, and `libfreetype`) alongside third-party runtime files (`SDL2.dll`, `libclang.dll`, and Clang's built-in headers).

## Windows 64-bit (native MSYS2 MinGW64)

In an **MSYS2 MinGW64** shell (not `cmd.exe` or PowerShell):

```bash
pacman -S mingw-w64-x86_64-gcc make curl p7zip
make -j$(nproc) win      # Auto-fetches SDL2 + FreeType + LLVM 14 libclang and builds bin/win64/ManagerC.exe
make win-test            # Runs smoke tests natively
```

Or use preinstalled MSYS2/LLVM packages instead of downloading:

```bash
make -j$(nproc) win WIN_SDL2=/mingw64 WIN_LLVM="C:/Program Files/LLVM"
```

## Cleanup

- `make clean` removes compiled objects and `bin/` while keeping cached `build/win64/deps/`.
- `make distclean` removes all build outputs, caches, and downloaded Win64 dependencies.
