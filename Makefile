# Convenience wrapper around the CMake targets.
BUILD_DIR ?= build
JOBS      ?= 4
BUNDLE_DIR ?= $(HOME)/vliv-bundles
BUILD_TYPE ?= Release

BREW_PKGS := libarchive libxml2 curl
ifneq ($(shell command -v brew 2>/dev/null),)
export PKG_CONFIG_PATH := $(shell for p in $(BREW_PKGS); do printf '%s:' "$$(brew --prefix $$p)/lib/pkgconfig"; done)$(PKG_CONFIG_PATH)
endif

CMAKE_BUILD := cmake --build $(BUILD_DIR) -j $(JOBS)

.PHONY: all configure viewer bundle run test clean help

all: viewer

help:
	@echo "make configure  - run cmake (BUILD_DIR=$(BUILD_DIR), BUILD_TYPE=$(BUILD_TYPE))"
	@echo "make viewer     - build the vliv-portable executable"
	@echo "make bundle     - build the macOS app bundle into BUNDLE_DIR=$(BUNDLE_DIR)"
	@echo "make run        - build and run the viewer (ARGS='path-or-url')"
	@echo "make test       - build everything and run ctest"
	@echo "make clean      - remove build outputs"

configure:
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) \
		-DVLIV_MACOS_BUNDLE_OUTPUT_DIR=$(BUNDLE_DIR)

$(BUILD_DIR)/CMakeCache.txt:
	$(MAKE) configure

viewer: $(BUILD_DIR)/CMakeCache.txt
	$(CMAKE_BUILD) --target vliv-portable

bundle: $(BUILD_DIR)/CMakeCache.txt
	$(CMAKE_BUILD) --target vliv-portable vliv-macos-bundle

run: viewer
	$(BUILD_DIR)/vliv-portable $(ARGS)

test: $(BUILD_DIR)/CMakeCache.txt
	$(CMAKE_BUILD)
	ctest --test-dir $(BUILD_DIR) --output-on-failure

clean: $(BUILD_DIR)/CMakeCache.txt
	$(CMAKE_BUILD) --target clean
