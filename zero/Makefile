# PC-G850 emulator for M5Stack Cardputer Zero (aarch64 Linux, native fbdev + evdev)
#
# Cross build (on Debian/Ubuntu x86_64 with g++-aarch64-linux-gnu):
#   make BUILD=build/arm64 OUT=build/arm64/g850zero
# Native / headless check (run on any Linux):
#   make CROSS= BUILD=build/native OUT=build/native/g850zero
# NOTE: the resulting executable IS the device binary (aarch64 ELF) when CROSS is the
# aarch64-linux-gnu- prefix. There is no SDL/desktop-only wrapper.

CROSS  ?= aarch64-linux-gnu-
CXX    := $(CROSS)g++
CC     := $(CROSS)gcc
BUILD  ?= build/native
OUT    ?= $(BUILD)/g850zero

CFLAGS   := -O2 -std=gnu11 -Wall -Wextra -I src -I src/core
CXXFLAGS := -O2 -std=gnu++17 -Wall -Wextra -I src -I src/core
COREOBJ  := $(BUILD)/g850.o $(BUILD)/z80.o

.PHONY: all clean icon

all: $(OUT)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/main.o: src/main.cpp src/font5x7.h src/core/g850.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/g850.o: src/core/g850.cpp src/core/g850.h src/core/z80.h src/core/sio.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/z80.o: src/core/z80.c src/core/z80.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT): $(BUILD)/main.o $(COREOBJ)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)
	@echo "Built: $@"

icon:
	python3 tools/make_icon.py assets/g850zero.png

clean:
	rm -rf build