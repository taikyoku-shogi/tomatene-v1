.PHONY: all debug preprocess dist clean test bench ci strict serve nnue-gen nnue-train nnue-verify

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

# NNUE pipeline: self-play data -> small quantized net -> verify + integrity check.
nnue-gen: all
	mkdir -p data
	printf 'nnue gen data/nnue.txt 40 30 1\nquit\n' | ./$(TARGET_DIR)/$(TARGET)

nnue-train: all
	mkdir -p nets
	printf 'nnue train data/nnue.txt nets/tomatene.tnn 15\nquit\n' | ./$(TARGET_DIR)/$(TARGET)

nnue-verify: all
	printf 'nnue load nets/tomatene.tnn\nnnue verify nets/tomatene.tnn\nnnue check\nquit\n' | ./$(TARGET_DIR)/$(TARGET)

# Serve the engine over websocketd for the web monitor (port 8080 by default).
serve: all
	bash scripts/serve.sh

# What CI runs: strict compile, regression suite, benchmark smoke.
ci: strict test bench

strict:
	$(MAKE) STRICT=1 all

clean:
	rm -r $(TARGET_DIR)
