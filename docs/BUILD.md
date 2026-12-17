# Building ManagerC

Run `make help` for the full target list.

## Linux (native)

Requirements: `clang`/`gcc`, `make`, `libsdl2-dev`, OpenGL dev headers, and `libclang` runtime (`libclang-14` or override `LIBCLANG_PATH=...`).

```bash
make -j$(nproc)          # Build bin/{introspect,viewer,mc_dump,diff_contracts,mc_prof_dump}
make -j$(nproc) test     # Full gate: fixtures, contracts, profiler, ASan/UBSan stress & controls
make bench               # Benchmark ManagerC (set RAMSHACKLE=/path to include a second repo)
```

## Windows 64-bit (cross-compiled from Linux)

Requirements: `x86_64-w64-mingw32-gcc-posix` / `g++-posix` (`g++-mingw-w64-x86-64-posix`), `curl`, `tar`, `7z` (`p7zip-full`), and optionally `wine64` for `make win-test`.

```bash
make -j$(nproc) win      # Auto-fetches SDL2 + LLVM 14 libclang into build/win64/deps/
                         # Produces self-contained portable bundle in bin/win64/
make win-test            # Smoke-tests introspect, mc_dump, diff_contracts, viewer under wine64
```

`bin/win64/` is self-contained (static `libgcc`, `libstdc++`, and `libwinpthread`, with `SDL2.dll`, `libclang.dll`, and Clang's built-in headers bundled alongside the `.exe`s).

## Windows 64-bit (native MSYS2 MinGW64)

In an MSYS2 MinGW64 shell with `mingw-w64-x86_64-gcc`, `make`, `curl`, and `p7zip` (or preinstalled SDL2/LLVM):

```bash
make -j$(nproc)          # Auto-detects Windows_NT and builds bin/win64/*.exe
```

Override preinstalled Windows dependencies instead of downloading:

```bash
make win WIN_SDL2=/mingw64 WIN_LLVM="C:/Program Files/LLVM"
```

## Cleanup

- `make clean` removes compiled objects and `bin/` while keeping cached `build/win64/deps/`.
- `make distclean` removes all build outputs, caches, and downloaded Win64 dependencies.
