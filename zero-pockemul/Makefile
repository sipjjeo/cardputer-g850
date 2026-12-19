# pockemul-zero: PockEmul-derived PC-G850V emulator for M5Stack Cardputer Zero
# (aarch64 Linux, native fbdev + evdev)
#
# Cross build (on Debian/Ubuntu x86_64 with g++-aarch64-linux-gnu):
#   make BUILD=build/arm64 OUT=build/arm64/pockemul-zero
# Native / headless check (run on any Linux):
#   make CROSS= BUILD=build/native OUT=build/native/pockemul-zero

CROSS  ?= aarch64-linux-gnu-
CXX    := $(CROSS)g++
CC     := $(CROSS)gcc
BUILD  ?= build/native
OUT    ?= $(BUILD)/pockemul-zero

CFLAGS   := -O2 -std=gnu11 -Wall -Wextra -I src -I src/core
CXXFLAGS := -O2 -std=gnu++17 -Wall -Wextra -I src -I src/core
COREOBJ  := $(BUILD)/g850.o $(BUILD)/periph.o $(BUILD)/z80.o $(BUILD)/lh5801.o $(BUILD)/pc1500.o $(BUILD)/x07.o $(BUILD)/pc1600.o $(BUILD)/pce500.o $(BUILD)/pc1211.o $(BUILD)/pc1211_tb.o $(BUILD)/pb1000.o $(BUILD)/hd61700.o $(BUILD)/hd44352.o

.PHONY: all clean

all: $(OUT)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/main.o: src/main.cpp src/font5x7.h src/core/g850.h src/core/periph.h src/core/ce126_font.h src/core/vm.h src/core/lh5801.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/g850.o: src/core/g850.cpp src/core/g850.h src/core/z80.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/periph.o: src/core/periph.cpp src/core/periph.h src/core/ce126_font.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/z80.o: src/core/z80.c src/core/z80.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/lh5801.o: src/core/lh5801.cpp src/core/lh5801.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/pc1500.o: src/core/pc1500.cpp src/core/vm.h src/core/lh5801.h src/core/g850.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/x07.o: src/core/x07.cpp src/core/vm.h src/core/z80.h src/core/x07char.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/pc1600.o: src/core/pc1600.cpp src/core/vm.h src/core/lh5801.h src/core/g850.h src/core/z80.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/pce500.o: src/core/pce500.cpp src/core/sc62015.h src/core/sc62015_impl.inc src/core/vm.h src/core/g850.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/pc1211.o: src/core/pc1211.cpp src/core/pc1211_tb.h src/core/pc1211_font.h src/core/qtc.h src/core/vm.h src/core/g850.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/pc1211_tb.o: src/core/pc1211_tb.cpp src/core/pc1211_tb.h src/core/qtc.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/pb1000.o: src/core/pb1000.cpp src/core/vm.h src/core/hd61700.h src/core/hd44352.h src/core/g850.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/hd61700.o: src/core/hd61700.cpp src/core/hd61700.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/hd44352.o: src/core/hd44352.cpp src/core/hd44352.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OUT): $(BUILD)/main.o $(COREOBJ)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)
	@echo "Built: $@"

clean:
	rm -rf build