# Vendored dependencies

## Marshall (`marshal/`)
Copied 2026-12-12 from sibling project `FastC_DevTest/third_party/unravel`
(Eskil Steenberg's Marshall — see license header in `marshal/marshal.h`).
File set = exactly what FastC's Makefile builds into `libunravel.a`:
`marshal_*.c` minus test/demo/deprecated/old/generated/main/micro/orderd,
plus `marshal_generated_{convert,convert2,access_api}.c`,
`marshal_code_gen_test.c`, `f_text.c`, and the headers
`marshal.h`, `marshal_internal.h`, `marshal_transform_internal.h`,
`marshal_generated.h`, `marshal_generated_access_api.h`, `dependable_c.h`, `forge.h`.
To update: copy the same set again from FastC_DevTest.

## libclang header (`clang-c/Index.h`)
Official LLVM `clang/include/clang-c/Index.h`, branch `release/14.x`
(https://raw.githubusercontent.com/llvm/llvm-project/release/14.x/clang/include/clang-c/Index.h),
vendored because `libclang-14-dev` (which ships it) is not installed on the
dev box; only the runtime `libclang.so.1` is. Linking needs `-lclang`
(found under `/usr/lib/llvm-14/lib/`). If you install `libclang-14-dev`,
you can delete this copy and use the system header instead.

## stb_truetype (`stb/stb_truetype.h`)
Copied 2026-12-12 from sibling project `FastC_DevTest/third_party/stb`
(public-domain stb libraries). Used single-header implementation-only in
`src/viewer.c` to bake a multi-size monospace atlas at startup from a
system TTF (Liberation Mono preferred, DejaVu Sans Mono fallback). Also
vendored `stb_image_write.h` for future PNG screenshot export.
