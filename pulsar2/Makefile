# Convenience wrapper around CMake, so a plain `make` is enough.
#
#   make            configure (once) + build
#   make run        build then launch the program
#   make dump F=out.ppm   render one frame to a PPM file, no window needed
#   make clean      remove build artefacts
#   make distclean  remove the whole build directory
#   make info       show the toolchain and SDL3 that will be used
#
# Everything real lives in CMakeLists.txt; this file only drives it.

BUILD_DIR ?= build
BUILD_RELEASE ?= build-release
BUILD_TYPE ?= Release
JOBS ?= $(shell nproc 2>/dev/null || echo 4)
F ?= frame.ppm

CMAKE ?= cmake
CMAKE_FLAGS ?= -DCMAKE_BUILD_TYPE=$(BUILD_TYPE)

BIN := $(BUILD_DIR)/pulsar2

.PHONY: all configure run dump clean distclean info rebuild release configure-release

all: $(BIN)

configure:
	@test -f $(BUILD_DIR)/CMakeCache.txt || \
		$(CMAKE) -S . -B $(BUILD_DIR) $(CMAKE_FLAGS)

$(BIN): configure
	@$(CMAKE) --build $(BUILD_DIR) -j $(JOBS)

# Release: no test, capture or cheat option is compiled in.
configure-release:
	@test -f $(BUILD_RELEASE)/CMakeCache.txt || \
		$(CMAKE) -S . -B $(BUILD_RELEASE) $(CMAKE_FLAGS) -DPULSAR_RELEASE=ON

release: configure-release
	@$(CMAKE) --build $(BUILD_RELEASE) -j $(JOBS)
	@echo "release binary: $(BUILD_RELEASE)/pulsar2"

rebuild: distclean all

run: $(BIN)
	./$(BIN)

dump: $(BIN)
	./$(BIN) --dump $(F)

clean:
	@test -d $(BUILD_DIR) && $(CMAKE) --build $(BUILD_DIR) --target clean || true

distclean:
	rm -rf $(BUILD_DIR)

info:
	@echo "build dir : $(BUILD_DIR)"
	@echo "build type: $(BUILD_TYPE)"
	@echo "jobs      : $(JOBS)"
	@echo "cmake     : $$($(CMAKE) --version | head -1)"
	@echo "c++       : $$($${CXX:-c++} --version | head -1)"
	@if [ -f $(BUILD_DIR)/CMakeCache.txt ]; then \
		d=$$(sed -n 's/^SDL3_DIR:PATH=//p' $(BUILD_DIR)/CMakeCache.txt); \
		v=$$(sed -n 's/.*PACKAGE_VERSION "\([^"]*\)".*/\1/p' "$$d/SDL3ConfigVersion.cmake" 2>/dev/null | head -1); \
		echo "sdl3      : $$v ($$d)"; \
	else \
		echo "sdl3      : run 'make' first to configure"; \
	fi
