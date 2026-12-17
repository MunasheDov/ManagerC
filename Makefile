# ManagerC — C codebase introspection & spatial prompting (design doc:
# docs/c_codebase_introspection_spatial_prompting_design_doc.md)
#
# Quick targets (run `make help` for all options):
#   make            -> Linux native binaries in bin/
#   make test       -> Linux semantic fixtures, profiler, and ASan/UBSan gate
#   make win        -> Self-contained Win64 bundle in bin/win64/ (cross-compiled or MSYS2)
#   make win-test   -> Verify Win64 binaries under Wine (or natively on Windows)
#
# Vendored deps (see third_party/VENDORED.md):
#   Marshall  — third_party/marshal (FastC's libunravel source set)
#   libclang  — system runtime /usr/lib/llvm-14/lib/libclang.so.1,
#               vendored header third_party/clang-c/Index.h (override
#               with LIBCLANG_INC=/path/to/clang-c if you install libclang-dev)

ifeq ($(OS),Windows_NT)
TARGET ?= win64
else
TARGET ?= linux
endif

ifeq ($(TARGET),win64)
ifeq ($(OS),Windows_NT)
CC      ?= gcc
CXX     ?= g++
AR      ?= ar
WINDRES ?= windres
else
CC      := $(if $(shell command -v x86_64-w64-mingw32-gcc-posix 2>/dev/null),x86_64-w64-mingw32-gcc-posix,x86_64-w64-mingw32-gcc)
CXX     := $(if $(shell command -v x86_64-w64-mingw32-g++-posix 2>/dev/null),x86_64-w64-mingw32-g++-posix,x86_64-w64-mingw32-g++)
AR      := x86_64-w64-mingw32-ar
WINDRES := x86_64-w64-mingw32-windres
endif
EXE     := .exe
BUILD   := build/win64/obj
BIN     := bin/win64
WIN_DEPS ?= build/win64/deps
WIN_SDL2 ?= $(WIN_DEPS)/sdl2/x86_64-w64-mingw32
WIN_LLVM ?= $(WIN_DEPS)/llvm
WIN_FREETYPE ?= $(WIN_DEPS)/freetype
CFLAGS   := -O2 -g -D_WIN32_WINNT=0x0601 -D__USE_MINGW_ANSI_STDIO=1 -Wall -Wextra -Wno-unused-parameter
CXXFLAGS := -O2 -g -std=c++17 -D_WIN32_WINNT=0x0601 -D__USE_MINGW_ANSI_STDIO=1 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-unused-parameter
LDFLAGS  := -static-libgcc -static-libstdc++ -Wl,--stack,8388608
VIEWER_LDFLAGS := -mwindows
SYS_LIBS := -lm -Wl,-Bstatic,--whole-archive -lwinpthread -Wl,--no-whole-archive,-Bdynamic
SDL_CFLAGS := -I$(WIN_SDL2)/include -I$(WIN_SDL2)/include/SDL2
SDL_LIBS   := $(WIN_SDL2)/lib/libSDL2.dll.a
FT_CFLAGS  := -DIMGUI_ENABLE_FREETYPE -I$(WIN_FREETYPE)/include -I$(WIN_FREETYPE)/include/freetype2
FT_LIBS    := $(if $(wildcard $(WIN_FREETYPE)/lib/libfreetype.a),$(WIN_FREETYPE)/lib/libfreetype.a,$(WIN_FREETYPE)/lib/libfreetype.dll.a)
GL_LIBS    := -lopengl32
LIBCLANG   := $(if $(wildcard $(WIN_LLVM)/lib/libclang.lib),$(WIN_LLVM)/lib/libclang.lib,$(WIN_LLVM)/lib/libclang.dll.a)
LIBCLANG_INC :=
else
CC      ?= clang
CXX     ?= clang++
AR      ?= ar
EXE     :=
BUILD   ?= build
BIN     ?= bin
CFLAGS  ?= -O2 -g -Wall -Wextra -Wno-unused-parameter
CXXFLAGS ?= -O2 -g -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?= -rdynamic
VIEWER_LDFLAGS :=
SYS_LIBS := -lm -lpthread -ldl
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null || echo -lSDL2)
FT_CFLAGS  := -DIMGUI_ENABLE_FREETYPE $(shell pkg-config --cflags freetype2 2>/dev/null || echo -I/usr/include/freetype2)
FT_LIBS    := $(shell pkg-config --libs freetype2 2>/dev/null || echo -lfreetype)
GL_LIBS    := $(shell pkg-config --libs gl 2>/dev/null || echo -lGL)
# Link the system libclang runtime directly (only libclang.so.1 may be
# installed without a -dev symlink). LIBCLANG_PATH is overridable.
LIBCLANG_PATH ?= $(firstword $(wildcard /usr/lib/llvm-14/lib) $(shell llvm-config --libdir 2>/dev/null) /usr/lib/llvm-14/lib)
LIBCLANG := $(firstword $(wildcard $(LIBCLANG_PATH)/libclang.so.1 $(LIBCLANG_PATH)/libclang.so))
ifeq ($(LIBCLANG),)
LIBCLANG := -lclang
endif
LIBCLANG_INC :=
ifeq ($(wildcard third_party/clang-c/Index.h),)
LIBCLANG_INC := -I/usr/lib/llvm-14/include
endif
endif

CFLAGS += -Werror $(INSTRUMENT)
CXXFLAGS += -Werror $(INSTRUMENT)
INC     := -Iinclude -Ithird_party/marshal -Ithird_party -Ithird_party/stb
IMGUI_INC := -Ithird_party/imgui -Ithird_party/imgui/backends -Ithird_party/imgui/misc/freetype
HOST_CC ?= $(if $(filter Windows_NT,$(OS)),gcc,cc)
HOST_EXE := $(if $(filter Windows_NT,$(OS)),.exe,)

MARSHAL_SRCS := $(shell ls third_party/marshal/marshal_*.c | grep -vE '(deprecated|old|orderd)') \
                third_party/marshal/marshal_code_gen_test.c \
                third_party/marshal/f_text.c
# The vendored set above already excludes test/demo/main/micro sources
# (we copied FastC's libunravel build set); filtering is belt-and-braces.
MARSHAL_SRCS := $(filter-out %_demo.c %_main.c %_micro.c, $(MARSHAL_SRCS))
# marshal_code_gen_test.c is required: marshal_pack_struct's test helper
# references marshal_code_gen_rand{i,f} (same reason FastC links it).

CORE_OBJ := $(BUILD)/core.o $(BUILD)/mc_prof.o $(BUILD)/mc_diag.o $(BUILD)/os_proc.o
MARS_OBJ := $(patsubst third_party/marshal/%.c,$(BUILD)/marshal/%.o,$(MARSHAL_SRCS))
LIBMARS := $(BUILD)/libmarshal.a

IMGUI_SRCS := third_party/imgui/imgui.cpp \
              third_party/imgui/imgui_draw.cpp \
              third_party/imgui/imgui_tables.cpp \
              third_party/imgui/imgui_widgets.cpp \
              third_party/imgui/misc/freetype/imgui_freetype.cpp \
              third_party/imgui/backends/imgui_impl_sdl2.cpp \
              third_party/imgui/backends/imgui_impl_opengl3.cpp
IMGUI_OBJ  := $(patsubst third_party/imgui/%.cpp,$(BUILD)/imgui/%.o,$(IMGUI_SRCS))
VIEWER_SRCS := src/viewer/main.cpp src/viewer/graph_layout.cpp src/viewer/canvas.cpp src/viewer/panels.cpp src/viewer/pins.cpp src/viewer/targets.cpp src/viewer/file_dialog.cpp src/viewer/command_palette.cpp src/viewer/git_diff.cpp src/viewer/git_history.cpp src/viewer/sdf_renderer.cpp src/viewer/work_pool.cpp
VIEWER_OBJ  := $(patsubst src/viewer/%.cpp,$(BUILD)/viewer/%.o,$(VIEWER_SRCS)) $(BUILD)/viewer/embedded_fonts.o
ifeq ($(TARGET),win64)
VIEWER_OBJ  += $(BUILD)/viewer/managerc_res.o
endif

.PHONY: all clean test test-stress distclean prof debug help win win-deps win-test
all: $(BIN)/introspect$(EXE) $(BIN)/ManagerC$(EXE) $(BIN)/mc_dump$(EXE) $(BIN)/diff_contracts$(EXE) $(BIN)/mc_prof_dump$(EXE)
ifeq ($(TARGET),win64)
all: $(BIN)/SDL2.dll $(BIN)/libclang.dll $(BIN)/lib/clang/.copied
endif

$(BUILD)/marshal/%.o: third_party/marshal/%.c
	@mkdir -p $(BUILD)/marshal
	$(CC) $(CFLAGS) -w -Ithird_party/marshal -c $< -o $@

$(LIBMARS): $(MARS_OBJ)
	@mkdir -p $(BUILD)
	$(AR) rcs $@ $^

$(BUILD)/core.o: src/core.c include/core.h include/schema.h third_party/marshal/marshal.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(BUILD)/mc_prof.o: src/mc_prof.c include/mc_prof.h third_party/spall.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(BUILD)/mc_diag.o: src/mc_diag.c include/mc_diag.h include/mc_prof.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(BUILD)/os_proc.o: src/os_proc.c include/os_proc.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

FRONTEND_SRCS := src/frontends/fe_asm.c src/frontends/fe_python.c src/frontends/fe_csharp.c src/frontends/fe_java.c
FRONTEND_OBJ  := $(patsubst src/frontends/%.c,$(BUILD)/frontends/%.o,$(FRONTEND_SRCS))

$(BUILD)/frontends/%.o: src/frontends/%.c include/frontend.h include/schema.h
	@mkdir -p $(BUILD)/frontends
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(BIN)/introspect$(EXE): src/introspect.c $(FRONTEND_OBJ) $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(LDFLAGS) $(INC) $(LIBCLANG_INC) -o $@ src/introspect.c $(FRONTEND_OBJ) $(CORE_OBJ) $(LIBMARS) $(LIBCLANG) $(SYS_LIBS)

build/embed_fonts$(HOST_EXE): scripts/embed_fonts.c
	@mkdir -p build
	$(HOST_CC) -O2 -Wall -Wextra -o $@ $<

$(BUILD)/viewer/embedded_fonts.c: assets/fonts/Roboto-Regular.ttf assets/fonts/JetBrainsMono-Regular.ttf assets/icon/managerc_64.rgba build/embed_fonts$(HOST_EXE)
	@mkdir -p $(dir $@)
	./build/embed_fonts$(HOST_EXE) $@ mc_font_roboto_regular_ttf assets/fonts/Roboto-Regular.ttf mc_font_jetbrains_mono_ttf assets/fonts/JetBrainsMono-Regular.ttf mc_icon_64_rgba assets/icon/managerc_64.rgba

$(BUILD)/viewer/embedded_fonts.o: $(BUILD)/viewer/embedded_fonts.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

ifeq ($(TARGET),win64)
$(BUILD)/viewer/managerc_res.o: assets/icon/managerc.rc assets/icon/managerc.ico assets/icon/managerc.manifest
	@mkdir -p $(dir $@)
	$(WINDRES) -Iassets/icon $< -O coff -o $@
endif

$(BUILD)/imgui/%.o: third_party/imgui/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -w $(IMGUI_INC) $(SDL_CFLAGS) $(FT_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/viewer/%.o: src/viewer/%.cpp src/viewer/viewer_state.h src/viewer/git_history.h include/core.h include/schema.h include/mc_prof.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC) $(IMGUI_INC) $(SDL_CFLAGS) $(FT_CFLAGS) -MMD -MP -c $< -o $@

$(BIN)/ManagerC$(EXE): $(VIEWER_OBJ) $(IMGUI_OBJ) $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(VIEWER_LDFLAGS) -o $@ $(VIEWER_OBJ) $(IMGUI_OBJ) $(CORE_OBJ) $(LIBMARS) $(SDL_LIBS) $(FT_LIBS) $(GL_LIBS) $(SYS_LIBS)

$(BIN)/mc_dump$(EXE): src/mc_dump.c $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(LDFLAGS) $(INC) -o $@ src/mc_dump.c $(CORE_OBJ) $(LIBMARS) $(SYS_LIBS)

$(BIN)/diff_contracts$(EXE): src/diff_contracts.c $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(LDFLAGS) $(INC) -o $@ src/diff_contracts.c $(CORE_OBJ) $(LIBMARS) $(SYS_LIBS)

$(BIN)/mc_prof_dump$(EXE): src/mc_prof_dump.c third_party/spall.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(LDFLAGS) $(INC) -o $@ src/mc_prof_dump.c

ifeq ($(TARGET),win64)
$(BIN)/SDL2.dll: $(WIN_SDL2)/bin/SDL2.dll
	@mkdir -p $(BIN)
	cp $< $@

$(BIN)/libclang.dll: $(WIN_LLVM)/bin/libclang.dll
	@mkdir -p $(BIN)
	cp $< $@

$(BIN)/lib/clang/.copied: $(WIN_LLVM)/bin/libclang.dll
	@mkdir -p $(BIN)/lib/clang
	@if [ -d "$(WIN_LLVM)/lib/clang" ]; then cp -r "$(WIN_LLVM)/lib/clang/." "$(BIN)/lib/clang/"; fi
	@touch $@
endif

-include $(CORE_OBJ:.o=.d) $(FRONTEND_OBJ:.o=.d) $(VIEWER_OBJ:.o=.d) $(IMGUI_OBJ:.o=.d)
$(BIN)/introspect$(EXE) $(BIN)/mc_dump$(EXE) $(BIN)/diff_contracts$(EXE): $(wildcard include/*.h)
$(CORE_OBJ) $(FRONTEND_OBJ) $(VIEWER_OBJ) $(BIN)/mc_prof_dump$(EXE): Makefile

$(BIN)/check_graph $(BIN)/index_contract $(BIN)/marshal_review: $(BIN)/%: tests/%.c $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm -lpthread -ldl

$(BIN)/prof_test: tests/prof_test.c $(BUILD)/mc_prof.o $(BUILD)/mc_diag.o
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -g $(INC) $(LDFLAGS) -o $@ $^ -pthread -ldl

$(BIN)/stress_test: tests/stress_test.cpp $(BUILD)/viewer/work_pool.o $(BUILD)/os_proc.o $(BUILD)/mc_prof.o include/mc_base.h
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $(INC) $(SDL_CFLAGS) -o $@ $(filter-out %.h,$^) $(SDL_LIBS) -lpthread

$(BIN)/bench_gate: scripts/bench_gate.c $(BUILD)/os_proc.o
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(INC) -o $@ $^

$(BIN)/check_sanitizers: tests/check_sanitizers.c $(BUILD)/os_proc.o
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(INC) -o $@ $^

.PHONY: gate check stress test-tsan bench prof-coz
# Keep instrumented objects separate; an incremental gate must rerun the tests.
test gate: check
	$(MAKE) test-stress

check: all $(BIN)/check_graph $(BIN)/prof_test $(BIN)/index_contract $(BIN)/marshal_review
	MC_NO_CACHE=1 $(BIN)/check_graph $(BIN) $(BUILD)/test
	timeout 10s $(BIN)/index_contract $(BUILD)/test/packet_demo.marshal $(BUILD)/test
	timeout 10s $(BIN)/marshal_review
	timeout 20s $(BIN)/prof_test $(BIN)/mc_prof_dump

stress: $(BIN)/stress_test
	timeout 30s $(BIN)/stress_test

SAN_FLAGS = -O1 -fno-pie -no-pie -fno-omit-frame-pointer -fno-sanitize-recover=all
test-stress: $(BIN)/check_sanitizers
	$(MAKE) BUILD=build/san BIN=build/san/bin INSTRUMENT="$(SAN_FLAGS) -fsanitize=address,undefined" check stress
	$(BIN)/check_sanitizers build/san/bin/stress_test

test-tsan:
	$(MAKE) BUILD=build/tsan BIN=build/tsan/bin INSTRUMENT="$(SAN_FLAGS) -fsanitize=thread" stress

bench: all $(BIN)/bench_gate
	$(BIN)/bench_gate --build '$(CC) $(CFLAGS)' $(BENCH_ARGS)

prof-coz:
	@command -v coz >/dev/null || { echo 'Requires coz and coz.h'; exit 1; }
	$(MAKE) BUILD=build/coz BIN=build/coz/bin INSTRUMENT=-DMC_COZ all
	coz run --- build/coz/bin/$(or $(PROGRAM),introspect) $(ARGS)

WIN_SDL2_URL ?= https://github.com/libsdl-org/SDL/releases/download/release-2.30.11/SDL2-devel-2.30.11-mingw.tar.gz
WIN_LLVM_URL ?= https://github.com/llvm/llvm-project/releases/download/llvmorg-14.0.6/LLVM-14.0.6-win64.exe
WIN_FREETYPE_URL ?= https://github.com/freetype/freetype/archive/refs/tags/VER-2-13-3.tar.gz
WIN_DEPS_DIR ?= build/win64/deps
WIN_CC := $(if $(filter Windows_NT,$(OS)),gcc,$(if $(shell command -v x86_64-w64-mingw32-gcc-posix 2>/dev/null),x86_64-w64-mingw32-gcc-posix,x86_64-w64-mingw32-gcc))
WIN_AR := $(if $(filter Windows_NT,$(OS)),ar,x86_64-w64-mingw32-ar)
WIN_FT_SRCS := src/base/ftsystem.c src/base/ftinit.c src/base/ftdebug.c src/base/ftbase.c \
               src/base/ftbbox.c src/base/ftbitmap.c src/base/ftglyph.c src/base/ftmm.c src/base/ftsynth.c \
               src/autofit/autofit.c src/cff/cff.c src/gzip/ftgzip.c src/psaux/psaux.c src/pshinter/pshinter.c \
               src/psnames/psnames.c src/raster/raster.c src/sfnt/sfnt.c src/smooth/smooth.c src/truetype/truetype.c

win-deps:
	@if [ ! -f "$(WIN_DEPS_DIR)/sdl2/x86_64-w64-mingw32/bin/SDL2.dll" ]; then \
		echo "Fetching Windows SDL2 MinGW dev bundle..."; \
		mkdir -p "$(WIN_DEPS_DIR)/sdl2"; \
		curl -fL --retry 3 -o "$(WIN_DEPS_DIR)/sdl2.tar.gz" "$(WIN_SDL2_URL)"; \
		tar -xzf "$(WIN_DEPS_DIR)/sdl2.tar.gz" -C "$(WIN_DEPS_DIR)/sdl2" --strip-components=1; \
		rm -f "$(WIN_DEPS_DIR)/sdl2.tar.gz"; \
	fi
	@if [ ! -f "$(WIN_DEPS_DIR)/llvm/bin/libclang.dll" ] || [ ! -f "$(WIN_DEPS_DIR)/llvm/lib/libclang.lib" ] || [ ! -d "$(WIN_DEPS_DIR)/llvm/lib/clang" ]; then \
		echo "Fetching Windows LLVM 14 libclang (dll, import lib, builtin headers)..."; \
		command -v 7z >/dev/null || { echo "Error: 7z is required to extract LLVM win64 archive (sudo apt install p7zip-full)"; exit 1; }; \
		mkdir -p "$(WIN_DEPS_DIR)/llvm"; \
		curl -fL --retry 3 -o "$(WIN_DEPS_DIR)/llvm.exe" "$(WIN_LLVM_URL)"; \
		7z x -y "-o$(WIN_DEPS_DIR)/llvm" "$(WIN_DEPS_DIR)/llvm.exe" bin/libclang.dll lib/libclang.lib lib/clang/14.0.6/include >/dev/null; \
		rm -f "$(WIN_DEPS_DIR)/llvm.exe"; \
	fi
	@if [ ! -f "$(WIN_DEPS_DIR)/freetype/lib/libfreetype.a" ]; then \
		if [ ! -f "$(WIN_DEPS_DIR)/freetype/include/ft2build.h" ]; then \
			echo "Fetching FreeType 2.13.3 source for Win64 static build..."; \
			mkdir -p "$(WIN_DEPS_DIR)/freetype"; \
			curl -fL --retry 3 -o "$(WIN_DEPS_DIR)/freetype.tar.gz" "$(WIN_FREETYPE_URL)"; \
			tar -xzf "$(WIN_DEPS_DIR)/freetype.tar.gz" -C "$(WIN_DEPS_DIR)/freetype" --strip-components=1; \
			rm -f "$(WIN_DEPS_DIR)/freetype.tar.gz"; \
		fi; \
		echo "Building static Win64 libfreetype.a..."; \
		mkdir -p "$(WIN_DEPS_DIR)/freetype/obj" "$(WIN_DEPS_DIR)/freetype/lib"; \
		objs=""; \
		for s in $(WIN_FT_SRCS); do \
			o="$(WIN_DEPS_DIR)/freetype/obj/$$(basename $$s .c).o"; \
			$(WIN_CC) -O2 -w -DFT2_BUILD_LIBRARY -DFT_CONFIG_MODULES_H='<ftmodule.h>' -UFT_CONFIG_OPTION_USE_ZLIB -UFT_CONFIG_OPTION_USE_LZW -Ithird_party/freetype_win_cfg -I"$(WIN_DEPS_DIR)/freetype/include" -c "$(WIN_DEPS_DIR)/freetype/$$s" -o "$$o" || exit 1; \
			objs="$$objs $$o"; \
		done; \
		$(WIN_AR) rcs "$(WIN_DEPS_DIR)/freetype/lib/libfreetype.a" $$objs; \
		rm -rf "$(WIN_DEPS_DIR)/freetype/obj"; \
	fi

win:
	@if [ ! -f "$(or $(WIN_SDL2),$(WIN_DEPS_DIR)/sdl2/x86_64-w64-mingw32)/bin/SDL2.dll" ] || [ ! -f "$(or $(WIN_LLVM),$(WIN_DEPS_DIR)/llvm)/bin/libclang.dll" ] || ( [ ! -f "$(or $(WIN_FREETYPE),$(WIN_DEPS_DIR)/freetype)/lib/libfreetype.a" ] && [ ! -f "$(or $(WIN_FREETYPE),$(WIN_DEPS_DIR)/freetype)/lib/libfreetype.dll.a" ] ); then $(MAKE) win-deps; fi
	$(MAKE) TARGET=win64 all

WINE ?= wine64
win-test: win
	@mkdir -p build/win64/test
	@if [ "$(OS)" = "Windows_NT" ]; then RUN=""; else command -v $(WINE) >/dev/null || { echo "Requires $(WINE)"; exit 1; }; export WINEDEBUG=-all; RUN="$(WINE)"; fi; \
	MC_NO_CACHE=1 $$RUN bin/win64/introspect.exe --files samples/packet_demo/sim.c samples/packet_demo/ui.c --out build/win64/test/packet_demo.marshal --src-root samples/packet_demo -Isamples/packet_demo && \
	$$RUN bin/win64/mc_dump.exe build/win64/test/packet_demo.marshal >/dev/null && \
	$$RUN bin/win64/diff_contracts.exe build/win64/test/packet_demo.marshal build/win64/test/packet_demo.marshal build/win64/test/diff.marshal && \
	$$RUN bin/win64/ManagerC.exe build/win64/test/packet_demo.marshal --headless-check && \
	MC_NO_CACHE=1 $$RUN bin/win64/introspect.exe --files tests/fixtures/java/Counter.java --out build/win64/test/java.marshal --src-root tests/fixtures/java && \
	$$RUN bin/win64/ManagerC.exe build/win64/test/java.marshal --headless-check

help:
	@printf '%s\n' \
	  'ManagerC build targets:' \
	  '  make            Build Linux binaries in bin/ (ManagerC, introspect, mc_dump, diff_contracts, mc_prof_dump)' \
	  '  make test       Run full Linux gate (graph fixtures, contracts, profiler, ASan/UBSan stress & controls)' \
	  '  make win        Cross-compile self-contained Win64 bundle in bin/win64/ (auto-fetches SDL2 + libclang)' \
	  '  make win-deps   Download/cache Win64 SDL2 & LLVM 14 libclang into build/win64/deps/' \
	  '  make win-test   Build Win64 and smoke-test ManagerC, introspect, mc_dump, diff_contracts under Wine' \
	  '  make bench      Run ManagerC (and optional RAMSHACKLE=path) performance benchmarks' \
	  '  make debug      Build Linux binaries with ASan + UBSan' \
	  '  make clean      Remove compiled objects and bin/ (preserves cached build/win64/deps/)' \
	  '  make distclean  Remove all build outputs, caches, and downloaded Win64 deps' \
	  '' \
	  'Overrides:' \
	  '  WIN_SDL2=/path/to/x86_64-w64-mingw32   Use existing MinGW SDL2 prefix' \
	  '  WIN_LLVM=/path/to/LLVM                 Use existing Windows LLVM install (bin/libclang.dll + lib/libclang.lib)' \
	  '  LIBCLANG_PATH=/path/to/llvm/lib        Override Linux libclang.so.1 directory'

clean:
	rm -rf $(BIN) bin/win64 build/win64/obj build/win64/test
	rm -rf build/*.o build/*.d build/*.a build/marshal build/frontends build/viewer build/imgui build/san build/tsan build/coz build/test

distclean: clean
	rm -rf build codebase_index.marshal *.marshal *.spall imgui.ini last_spikes.txt .managerc_files.txt .managerc_tucache

prof:
	python3 scripts/view_prof.py

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter" \
	        CXXFLAGS="-O1 -g -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter" \
	        LDFLAGS="-rdynamic -fsanitize=address,undefined" all
