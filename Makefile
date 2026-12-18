# ManagerC — Codebase introspection & spatial prompting
#
# Quick targets (run `make help` for all options):
#   make            -> Linux binary: bin/ManagerC
#   make test       -> Linux semantic fixtures, contracts, profiler, and ASan/UBSan gate
#   make win        -> Self-contained Win64 bundle in bin/win64/ (ManagerC.exe + runtime DLLs)
#   make win-test   -> Verify Win64 bundle under Wine (or natively on Windows)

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
WIN_DBG  := $(if $(filter 1,$(DEBUG)),-g,)
WIN_STRIP := $(if $(filter 1,$(DEBUG)),,-Wl,-s)
CFLAGS   := -O2 $(WIN_DBG) -ffunction-sections -fdata-sections -D_WIN32_WINNT=0x0601 -D__USE_MINGW_ANSI_STDIO=1 -Wall -Wextra -Wno-unused-parameter
CXXFLAGS := -O2 $(WIN_DBG) -ffunction-sections -fdata-sections -std=c++17 -D_WIN32_WINNT=0x0601 -D__USE_MINGW_ANSI_STDIO=1 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-unused-parameter
LDFLAGS  := -static-libgcc -static-libstdc++ -Wl,--gc-sections $(WIN_STRIP) -Wl,--stack,8388608
VIEWER_LDFLAGS := -mwindows
SYS_LIBS := -lm -Wl,-Bstatic,--whole-archive -lwinpthread -Wl,--no-whole-archive,-Bdynamic
SDL_CFLAGS := -I$(WIN_SDL2)/include -I$(WIN_SDL2)/include/SDL2
SDL_LIBS   := $(WIN_SDL2)/lib/libSDL2.dll.a
FT_CFLAGS  := -DIMGUI_ENABLE_FREETYPE -I$(WIN_FREETYPE)/include -I$(WIN_FREETYPE)/include/freetype2
FT_LIBS    := $(if $(wildcard $(WIN_FREETYPE)/lib/libfreetype.a),$(WIN_FREETYPE)/lib/libfreetype.a,$(WIN_FREETYPE)/lib/libfreetype.dll.a)
GL_LIBS    := -lopengl32
LIBCLANG_INC :=
else
CC      ?= clang
CXX     ?= clang++
AR      ?= ar
EXE     :=
BUILD   ?= build
BIN     ?= bin
CFLAGS  ?= -O2 -g -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter
CXXFLAGS ?= -O2 -g -ffunction-sections -fdata-sections -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?= -rdynamic -Wl,--gc-sections
VIEWER_LDFLAGS :=
SYS_LIBS := -lm -lpthread -ldl
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null || echo -lSDL2)
FT_CFLAGS  := -DIMGUI_ENABLE_FREETYPE $(shell pkg-config --cflags freetype2 2>/dev/null || echo -I/usr/include/freetype2)
FT_LIBS    := $(shell pkg-config --libs freetype2 2>/dev/null || echo -lfreetype)
GL_LIBS    := $(shell pkg-config --libs gl 2>/dev/null || echo -lGL)
LIBCLANG_INC :=
ifeq ($(wildcard third_party/clang-c/Index.h),)
LIBCLANG_INC := -I/usr/lib/llvm-14/include
endif
endif

CFLAGS += -Werror $(INSTRUMENT)
CXXFLAGS += -Werror $(INSTRUMENT)
INC     := -Iinclude -Ithird_party -Ithird_party/stb
IMGUI_INC := -Ithird_party/imgui -Ithird_party/imgui/backends -Ithird_party/imgui/misc/freetype
HOST_CC ?= $(if $(filter Windows_NT,$(OS)),gcc,cc)
HOST_EXE := $(if $(filter Windows_NT,$(OS)),.exe,)
TESTBIN := $(BUILD)/test
MC_VERSION ?= $(shell git describe --tags --match "v*" --always --dirty 2>/dev/null || echo dev)

CORE_OBJ := $(BUILD)/core.o $(BUILD)/mc_prof.o $(BUILD)/mc_diag.o $(BUILD)/os_proc.o
CLI_OBJ  := $(BUILD)/introspect.o $(BUILD)/mc_dump.o $(BUILD)/diff_contracts.o $(BUILD)/mc_prof_dump.o

FRONTEND_SRCS := src/frontends/fe_asm.c src/frontends/fe_python.c src/frontends/fe_csharp.c src/frontends/fe_java.c
FRONTEND_OBJ  := $(patsubst src/frontends/%.c,$(BUILD)/frontends/%.o,$(FRONTEND_SRCS))

IMGUI_SRCS := third_party/imgui/imgui.cpp \
              third_party/imgui/imgui_draw.cpp \
              third_party/imgui/imgui_tables.cpp \
              third_party/imgui/imgui_widgets.cpp \
              third_party/imgui/misc/freetype/imgui_freetype.cpp \
              third_party/imgui/backends/imgui_impl_sdl2.cpp \
              third_party/imgui/backends/imgui_impl_opengl3.cpp
IMGUI_OBJ  := $(patsubst third_party/imgui/%.cpp,$(BUILD)/imgui/%.o,$(IMGUI_SRCS))
VIEWER_SRCS := src/viewer/main.cpp src/viewer/graph_layout.cpp src/viewer/canvas.cpp src/viewer/panels.cpp src/viewer/pins.cpp src/viewer/targets.cpp src/viewer/file_dialog.cpp src/viewer/command_palette.cpp src/viewer/git_diff.cpp src/viewer/git_history.cpp src/viewer/sdf_renderer.cpp src/viewer/work_pool.cpp src/viewer/updater.cpp
VIEWER_OBJ  := $(patsubst src/viewer/%.cpp,$(BUILD)/viewer/%.o,$(VIEWER_SRCS)) $(BUILD)/viewer/embedded_fonts.o
ifeq ($(TARGET),win64)
VIEWER_OBJ  += $(BUILD)/viewer/managerc_res.o
endif

.PHONY: all clean test test-stress distclean prof debug help win win-deps win-test
all: $(BIN)/ManagerC$(EXE)
ifeq ($(TARGET),win64)
all: $(BIN)/SDL2.dll $(BIN)/libclang.dll $(BIN)/lib/clang/.copied
endif

$(BUILD)/core.o: src/core.c include/core.h include/schema.h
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

$(BUILD)/introspect.o: src/introspect.c include/core.h include/schema.h include/frontend.h include/mc_diag.h include/mc_cli.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) $(LIBCLANG_INC) -MMD -MP -c $< -o $@

$(BUILD)/mc_dump.o: src/mc_dump.c include/core.h include/schema.h include/mc_cli.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(BUILD)/diff_contracts.o: src/diff_contracts.c include/core.h include/schema.h include/mc_cli.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(BUILD)/mc_prof_dump.o: src/mc_prof_dump.c third_party/spall.h include/mc_cli.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(BUILD)/frontends/%.o: src/frontends/%.c include/frontend.h include/schema.h include/core.h
	@mkdir -p $(BUILD)/frontends
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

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

$(BUILD)/viewer/updater.o: src/viewer/updater.cpp src/viewer/viewer_state.h src/viewer/work_pool.h include/os_proc.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -DMC_VERSION="\"$(MC_VERSION)\"" $(INC) $(IMGUI_INC) $(SDL_CFLAGS) $(FT_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/viewer/%.o: src/viewer/%.cpp src/viewer/viewer_state.h src/viewer/git_history.h include/core.h include/schema.h include/mc_prof.h include/mc_cli.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC) $(IMGUI_INC) $(SDL_CFLAGS) $(FT_CFLAGS) -MMD -MP -c $< -o $@

$(BIN)/ManagerC$(EXE): $(VIEWER_OBJ) $(IMGUI_OBJ) $(CLI_OBJ) $(FRONTEND_OBJ) $(CORE_OBJ)
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(VIEWER_LDFLAGS) -o $@ $(VIEWER_OBJ) $(IMGUI_OBJ) $(CLI_OBJ) $(FRONTEND_OBJ) $(CORE_OBJ) $(SDL_LIBS) $(FT_LIBS) $(GL_LIBS) $(SYS_LIBS)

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

-include $(CORE_OBJ:.o=.d) $(CLI_OBJ:.o=.d) $(FRONTEND_OBJ:.o=.d) $(VIEWER_OBJ:.o=.d) $(IMGUI_OBJ:.o=.d)
$(CORE_OBJ) $(CLI_OBJ) $(FRONTEND_OBJ) $(VIEWER_OBJ): Makefile

# Test and benchmark helpers live under $(BUILD)/test so bin/ stays clean.
$(TESTBIN)/check_graph $(TESTBIN)/index_contract: $(TESTBIN)/%: tests/%.c $(CORE_OBJ)
	@mkdir -p $(TESTBIN)
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm -lpthread -ldl

$(TESTBIN)/prof_test: tests/prof_test.c $(BUILD)/mc_prof.o $(BUILD)/mc_diag.o
	@mkdir -p $(TESTBIN)
	$(CC) $(CFLAGS) -g $(INC) $(LDFLAGS) -o $@ $^ -pthread -ldl

$(TESTBIN)/stress_test: tests/stress_test.cpp $(BUILD)/viewer/work_pool.o $(BUILD)/os_proc.o $(BUILD)/mc_prof.o include/mc_base.h
	@mkdir -p $(TESTBIN)
	$(CXX) $(CXXFLAGS) $(INC) $(SDL_CFLAGS) -o $@ $(filter-out %.h,$^) $(SDL_LIBS) -lpthread

$(TESTBIN)/bench_gate: scripts/bench_gate.c $(BUILD)/os_proc.o
	@mkdir -p $(TESTBIN)
	$(CC) $(CFLAGS) $(INC) -o $@ $^

$(TESTBIN)/check_sanitizers: tests/check_sanitizers.c $(BUILD)/os_proc.o
	@mkdir -p $(TESTBIN)
	$(CC) $(CFLAGS) $(INC) -o $@ $^

.PHONY: gate check stress test-tsan bench prof-coz
# Keep instrumented objects separate; an incremental gate must rerun the tests.
test gate: check
	$(MAKE) test-stress

check: all $(TESTBIN)/check_graph $(TESTBIN)/prof_test $(TESTBIN)/index_contract
	MC_NO_CACHE=1 $(TESTBIN)/check_graph $(BIN) $(BUILD)/test
	timeout 10s $(TESTBIN)/index_contract $(BUILD)/test/packet_demo.mcidx $(BUILD)/test
	timeout 20s $(TESTBIN)/prof_test $(BIN)/ManagerC

stress: $(TESTBIN)/stress_test
	timeout 30s $(TESTBIN)/stress_test

SAN_FLAGS = -O1 -fno-pie -no-pie -fno-omit-frame-pointer -fno-sanitize-recover=all
test-stress: $(TESTBIN)/check_sanitizers
	$(MAKE) BUILD=build/san BIN=build/san/bin INSTRUMENT="$(SAN_FLAGS) -fsanitize=address,undefined" check stress
	$(TESTBIN)/check_sanitizers build/san/test/stress_test

test-tsan:
	$(MAKE) BUILD=build/tsan BIN=build/tsan/bin INSTRUMENT="$(SAN_FLAGS) -fsanitize=thread" stress

bench: all $(TESTBIN)/bench_gate
	$(TESTBIN)/bench_gate --build '$(CC) $(CFLAGS)' $(BENCH_ARGS)

prof-coz:
	@command -v coz >/dev/null || { echo 'Requires coz and coz.h'; exit 1; }
	$(MAKE) BUILD=build/coz BIN=build/coz/bin INSTRUMENT=-DMC_COZ all
	coz run --- build/coz/bin/ManagerC $(ARGS)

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
	@if [ ! -f "$(WIN_DEPS_DIR)/llvm/bin/libclang.dll" ] || [ ! -d "$(WIN_DEPS_DIR)/llvm/lib/clang" ]; then \
		echo "Fetching Windows LLVM 14 libclang (dll and builtin headers)..."; \
		command -v 7z >/dev/null || { echo "Error: 7z is required to extract LLVM win64 archive (sudo apt install p7zip-full)"; exit 1; }; \
		mkdir -p "$(WIN_DEPS_DIR)/llvm"; \
		curl -fL --retry 3 -o "$(WIN_DEPS_DIR)/llvm.exe" "$(WIN_LLVM_URL)"; \
		7z x -y "-o$(WIN_DEPS_DIR)/llvm" "$(WIN_DEPS_DIR)/llvm.exe" bin/libclang.dll lib/clang/14.0.6/include >/dev/null; \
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
	MC_NO_CACHE=1 $$RUN bin/win64/ManagerC.exe --introspect --dir samples/packet_demo --out build/win64/test/packet_demo.mcidx && \
	$$RUN bin/win64/ManagerC.exe --dump build/win64/test/packet_demo.mcidx >/dev/null && \
	$$RUN bin/win64/ManagerC.exe --diff-contracts build/win64/test/packet_demo.mcidx build/win64/test/packet_demo.mcidx build/win64/test/diff.mcdiff && \
	$$RUN bin/win64/ManagerC.exe build/win64/test/packet_demo.mcidx --headless-check && \
	MC_NO_CACHE=1 $$RUN bin/win64/ManagerC.exe --introspect --dir tests/fixtures/java --out build/win64/test/java.mcidx && \
	$$RUN bin/win64/ManagerC.exe build/win64/test/java.mcidx --headless-check

help:
	@printf '%s\n' \
	  'ManagerC build targets:' \
	  '  make            Build Linux single executable in bin/ManagerC' \
	  '  make test       Run full Linux gate (graph fixtures, contracts, profiler, ASan/UBSan stress & controls)' \
	  '  make win        Cross-compile self-contained Win64 bundle in bin/win64/ (ManagerC.exe + runtime DLLs)' \
	  '  make win-deps   Download/cache Win64 SDL2, FreeType, and LLVM 14 libclang into build/win64/deps/' \
	  '  make win-test   Build Win64 and smoke-test ManagerC.exe (--introspect, --dump, --diff-contracts, viewer) under Wine' \
	  '  make bench      Run ManagerC (and optional RAMSHACKLE=path) performance benchmarks' \
	  '  make debug      Build Linux binary with ASan + UBSan' \
	  '  make clean      Remove compiled objects and bin/ (preserves cached build/win64/deps/)' \
	  '  make distclean  Remove all build outputs, caches, and downloaded Win64 deps' \
	  '' \
	  'Overrides:' \
	  '  DEBUG=1                                Keep DWARF debug info in Win64 builds' \
	  '  WIN_SDL2=/path/to/x86_64-w64-mingw32   Use existing MinGW SDL2 prefix' \
	  '  WIN_LLVM=/path/to/LLVM                 Use existing Windows LLVM install (bin/libclang.dll + lib/clang/...)'

clean:
	rm -rf $(BIN) bin/win64 build/win64/obj build/win64/test
	rm -rf build/*.o build/*.d build/*.a build/frontends build/viewer build/imgui build/san build/tsan build/coz build/test

distclean: clean
	rm -rf build codebase_index.mcidx *.mcidx *.mcdiff *.mcpin *.marshal *.spall imgui.ini last_spikes.txt .managerc_files.txt .managerc_tucache

prof:
	python3 scripts/view_prof.py

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter" \
	        CXXFLAGS="-O1 -g -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter" \
	        LDFLAGS="-rdynamic -fsanitize=address,undefined" all
