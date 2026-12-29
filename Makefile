PROJ_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

EXT_NAME=ngram
EXT_CONFIG=${PROJ_DIR}extension_config.cmake

EXT_FLAGS ?= -DDUCKDB_OPTIMIZATION_PROFILE=EXTENSION

ifneq ($(wildcard extension-ci-tools/makefiles/duckdb_extension.Makefile),)
include extension-ci-tools/makefiles/duckdb_extension.Makefile
endif

.PHONY: core_test
core_test:
	mkdir -p build
	g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/include src/core/*.cpp test/cpp/core_test.cpp -o build/core_test
	./build/core_test

ifeq ($(wildcard extension-ci-tools/makefiles/duckdb_extension.Makefile),)
.PHONY: format format-check
format:
	clang-format -i src/*.cpp src/include/*.hpp src/core/*.cpp src/include/ngram/*.hpp test/cpp/*.cpp

format-check:
	clang-format --dry-run --Werror src/*.cpp src/include/*.hpp src/core/*.cpp src/include/ngram/*.hpp test/cpp/*.cpp
endif

STRICT = -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/include
EXT_STRICT = -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -fsyntax-only \
	-isystem duckdb/src/include -isystem duckdb/third_party/fmt/include -isystem duckdb/third_party/re2 -Isrc/include
.PHONY: portability_check
portability_check:
	mkdir -p build/portability
	@set -e; run() { echo "== $$*"; "$$@"; }; \
	for cxx in g++ clang++; do \
		if command -v $$cxx >/dev/null; then \
			run $$cxx $(STRICT) src/core/*.cpp test/cpp/core_test.cpp -o build/portability/core_$$cxx; \
			./build/portability/core_$$cxx 2>/dev/null | tail -1; \
		fi; \
	done; \
	if [ -d duckdb/src/include ]; then \
		run g++ $(EXT_STRICT) -Wpedantic -Wno-redundant-move src/ngram_extension.cpp; \
		if command -v clang++ >/dev/null; then run clang++ $(EXT_STRICT) src/ngram_extension.cpp; fi; \
	fi; \
	echo "portability_check: ok"
