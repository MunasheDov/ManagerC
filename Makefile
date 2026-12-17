# ManagerC — C codebase introspection & spatial prompting (design doc:
# docs/c_codebase_introspection_spatial_prompting_design_doc.md)
#
#   make            -> bin/introspect, bin/viewer, bin/mc_dump
#   make test       -> semantic fixtures, profiler and sanitizer checks
#
# Vendored deps (see third_party/VENDORED.md):
#   Marshall  — third_party/marshal (FastC's libunravel source set)
#   libclang  — system runtime /usr/lib/llvm-14/lib/libclang.so.1,
#               vendored header third_party/clang-c/Index.h (override
#               with LIBCLANG_INC=/path/to/clang-c if you install libclang-dev)

CC      ?= clang
CXX     ?= clang++
CFLAGS  ?= -O2 -g -Wall -Wextra -Wno-unused-parameter
CXXFLAGS ?= -O2 -g -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?= -rdynamic
CFLAGS += -Werror $(INSTRUMENT)
CXXFLAGS += -Werror $(INSTRUMENT)
INC     := -Iinclude -Ithird_party/marshal -Ithird_party -Ithird_party/stb
IMGUI_INC := -Ithird_party/imgui -Ithird_party/imgui/backends
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null || echo -lSDL2)
GL_LIBS    := $(shell pkg-config --libs gl 2>/dev/null || echo -lGL)
# Link the system libclang runtime directly (only libclang.so.1 is
# installed here, no -dev symlink). LIBCLANG_PATH overridable.
LIBCLANG_PATH ?= /usr/lib/llvm-14/lib
LIBCLANG := $(LIBCLANG_PATH)/libclang.so.1
ifeq ($(wildcard $(LIBCLANG)),)
LIBCLANG := -lclang
endif
LIBCLANG_INC :=
ifeq ($(wildcard third_party/clang-c/Index.h),)
LIBCLANG_INC := -I/usr/lib/llvm-14/include
endif

MARSHAL_SRCS := $(shell ls third_party/marshal/marshal_*.c | grep -vE '(deprecated|old|orderd)') \
                third_party/marshal/marshal_code_gen_test.c \
                third_party/marshal/f_text.c
# The vendored set above already excludes test/demo/main/micro sources
# (we copied FastC's libunravel build set); filtering is belt-and-braces.
MARSHAL_SRCS := $(filter-out %_demo.c %_main.c %_micro.c, $(MARSHAL_SRCS))
# marshal_code_gen_test.c is required: marshal_pack_struct's test helper
# references marshal_code_gen_rand{i,f} (same reason FastC links it).

BUILD  := build
BIN    := bin
CORE_OBJ := $(BUILD)/core.o $(BUILD)/mc_prof.o $(BUILD)/mc_diag.o $(BUILD)/os_proc.o
MARS_OBJ := $(patsubst third_party/marshal/%.c,$(BUILD)/marshal/%.o,$(MARSHAL_SRCS))
LIBMARS := $(BUILD)/libmarshal.a

IMGUI_SRCS := third_party/imgui/imgui.cpp \
              third_party/imgui/imgui_draw.cpp \
              third_party/imgui/imgui_tables.cpp \
              third_party/imgui/imgui_widgets.cpp \
              third_party/imgui/backends/imgui_impl_sdl2.cpp \
              third_party/imgui/backends/imgui_impl_opengl3.cpp
IMGUI_OBJ  := $(patsubst third_party/imgui/%.cpp,$(BUILD)/imgui/%.o,$(IMGUI_SRCS))
VIEWER_SRCS := src/viewer/main.cpp src/viewer/graph_layout.cpp src/viewer/canvas.cpp src/viewer/panels.cpp src/viewer/pins.cpp src/viewer/targets.cpp src/viewer/file_dialog.cpp src/viewer/command_palette.cpp src/viewer/git_diff.cpp src/viewer/git_history.cpp src/viewer/sdf_renderer.cpp src/viewer/work_pool.cpp
VIEWER_OBJ  := $(patsubst src/viewer/%.cpp,$(BUILD)/viewer/%.o,$(VIEWER_SRCS))

.PHONY: all clean test test-stress distclean prof debug
all: $(BIN)/introspect $(BIN)/viewer $(BIN)/mc_dump $(BIN)/diff_contracts $(BIN)/mc_prof_dump

$(BUILD)/marshal/%.o: third_party/marshal/%.c
	@mkdir -p $(BUILD)/marshal
	$(CC) $(CFLAGS) -w -Ithird_party/marshal -c $< -o $@

$(LIBMARS): $(MARS_OBJ)
	@mkdir -p $(BUILD)
	ar rcs $@ $^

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

$(BIN)/introspect: src/introspect.c $(FRONTEND_OBJ) $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(LDFLAGS) $(INC) $(LIBCLANG_INC) -o $@ src/introspect.c $(FRONTEND_OBJ) $(CORE_OBJ) $(LIBMARS) $(LIBCLANG) -lm -lpthread -ldl

$(BUILD)/imgui/%.o: third_party/imgui/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -w $(IMGUI_INC) $(SDL_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/viewer/%.o: src/viewer/%.cpp src/viewer/viewer_state.h src/viewer/git_history.h include/core.h include/schema.h include/mc_prof.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC) $(IMGUI_INC) $(SDL_CFLAGS) -MMD -MP -c $< -o $@

$(BIN)/viewer: $(VIEWER_OBJ) $(IMGUI_OBJ) $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $(VIEWER_OBJ) $(IMGUI_OBJ) $(CORE_OBJ) $(LIBMARS) $(SDL_LIBS) $(GL_LIBS) -lm -lpthread -ldl

$(BIN)/mc_dump: src/mc_dump.c $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(INC) -o $@ src/mc_dump.c $(CORE_OBJ) $(LIBMARS) -lm -lpthread -ldl

$(BIN)/diff_contracts: src/diff_contracts.c $(CORE_OBJ) $(LIBMARS)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(INC) -o $@ src/diff_contracts.c $(CORE_OBJ) $(LIBMARS) -lm -lpthread -ldl

$(BIN)/mc_prof_dump: src/mc_prof_dump.c third_party/spall.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $(INC) -o $@ src/mc_prof_dump.c

-include $(CORE_OBJ:.o=.d) $(FRONTEND_OBJ:.o=.d) $(VIEWER_OBJ:.o=.d) $(IMGUI_OBJ:.o=.d)
$(BIN)/introspect $(BIN)/mc_dump $(BIN)/diff_contracts: $(wildcard include/*.h)
$(CORE_OBJ) $(FRONTEND_OBJ) $(VIEWER_OBJ) $(BIN)/mc_prof_dump: Makefile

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

clean:
	rm -rf $(BUILD) $(BIN)

distclean: clean
	rm -rf codebase_index.marshal *.marshal *.spall imgui.ini last_spikes.txt .managerc_files.txt .managerc_tucache

prof:
	python3 scripts/view_prof.py

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter" \
	        CXXFLAGS="-O1 -g -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter" \
	        LDFLAGS="-rdynamic -fsanitize=address,undefined" all
