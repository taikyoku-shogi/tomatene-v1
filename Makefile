.PHONY: all debug preprocess dist clean test bench ci strict serve

CXX = g++
# Set STRICT=1 to treat warnings as errors (used by CI).
CXXFLAGS = -std=c++23 -Iinclude -Wall -Wextra -Wpedantic -Ofast -march=native
ifeq ($(STRICT),1)
	CXXFLAGS += -Werror
endif
ARGS ?=
SRC = tomatene.cpp
TARGET_DIR = dist
TARGET = tomatene

COMPILE = $(CXX) $(CXXFLAGS) $(ARGS) $(SRC) -o $(TARGET_DIR)/$(TARGET)

all: $(SRC) | dist
	$(COMPILE)

debug: $(SRC) | dist
	$(COMPILE) -O0 -g -fno-omit-frame-pointer

preprocess: $(SRC) | dist
	$(COMPILE).i -E

dist:
	mkdir -p dist

# Fast regression suite (perft goldens + apply/undo round trip).
test: all
	./$(TARGET_DIR)/$(TARGET) --selftest

# Deterministic performance snapshot: movegen, perft and search.
bench: all
	./$(TARGET_DIR)/$(TARGET) --bench

# Serve the engine over websocketd for the web monitor (port 8080 by default).
serve: all
	bash scripts/serve.sh

# What CI runs: strict compile, regression suite, benchmark smoke.
ci: strict test bench

strict:
	$(MAKE) STRICT=1 all

clean:
	rm -r $(TARGET_DIR)
