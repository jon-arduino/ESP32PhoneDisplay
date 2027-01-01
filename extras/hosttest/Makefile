# Host tests for ESP32PhoneDisplay (Linux or macOS, g++ or clang++).  No board needed.
#
#   make test                                     # fetches Adafruit-GFX-Library into .deps once
#   make test ADAFRUIT_GFX=~/Arduino/libraries/Adafruit_GFX_Library
#
# font_cache_test: fonts sent by setFont(), and the app's font cache (FONT_QUERY): every Adafruit
# font rebuilt byte for byte, cache misses and hits across reconnects, apps without a cache,
# transports without a back channel, more fonts than slots, and two phones on MultiTransport.
#
# button_test: toolbar button labels, long ones included, in both display classes.
#
# shared_buffer_test: GfxSharedBuffer, the ring several displays read.
#
# clients_test: GfxClients, several displays on one transport.  multi_input_test: which
# display of a MultiTransport has touch and keys.
#
# multi_share_test: MultiTransport with transports that share its buffer.
#
# wifi_test: WiFiTransport against a fake socket (stubs/net), alone and sharing the buffer.
#
# readback_test: readChecksum(), readPixels(), captureScreen() and captureCanvas() against a fake
# phone; then extras/tools/capture2png.py turns the captures into PNGs and check_png.py checks
# every pixel of them.

ADAFRUIT_GFX ?= .deps/Adafruit-GFX-Library
# Asked of the shell each time: make's own $(wildcard) remembers the folder from before the clone.
GFX_SRC      = $(shell if [ -f $(ADAFRUIT_GFX)/src/Adafruit_GFX.h ]; then echo $(ADAFRUIT_GFX)/src; else echo $(ADAFRUIT_GFX); fi)
CXX          ?= g++
CXXFLAGS     ?= -std=c++17 -O1 -g -Wall -Wno-unused-function -Wno-unused-variable
LIB          := ../../src
BUILD        := build

INCLUDES  = -DARDUINO=100 -Istubs -I$(LIB) -I$(GFX_SRC) -I$(BUILD)

all: test

$(ADAFRUIT_GFX)/src/Adafruit_GFX.h:
	git clone --depth 1 https://github.com/adafruit/Adafruit-GFX-Library.git $(ADAFRUIT_GFX)

$(BUILD)/AllFonts.h: gen_allfonts.py | $(ADAFRUIT_GFX)/src/Adafruit_GFX.h
	mkdir -p $(BUILD)
	python3 gen_allfonts.py $(GFX_SRC)/Fonts $@

$(BUILD)/font_cache_test: font_cache_test.cpp $(BUILD)/AllFonts.h $(wildcard $(LIB)/*.h $(LIB)/*.cpp $(LIB)/transport/*.h)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -o $@ font_cache_test.cpp $(LIB)/ESP32PhoneDisplay.cpp \
	    $(GFX_SRC)/Adafruit_GFX.cpp -lpthread

$(BUILD)/readback_test: readback_test.cpp $(wildcard $(LIB)/*.h $(LIB)/*.cpp $(LIB)/transport/*.h) | $(ADAFRUIT_GFX)/src/Adafruit_GFX.h
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -o $@ readback_test.cpp $(LIB)/ESP32PhoneDisplay.cpp \
	    $(GFX_SRC)/Adafruit_GFX.cpp -lpthread

# The address sanitizer catches a write past a buffer.  Used on Linux only: on a Mac it can hang
# before the program starts.
ifeq ($(shell uname),Linux)
ASAN = -fsanitize=address
endif

$(BUILD)/button_test: button_test.cpp $(wildcard $(LIB)/*.h $(LIB)/*.cpp) | $(ADAFRUIT_GFX)/src/Adafruit_GFX.h
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(ASAN) $(INCLUDES) -o $@ button_test.cpp $(LIB)/ESP32PhoneDisplay.cpp \
	    $(LIB)/ESP32PhoneDisplay_Compat.cpp $(GFX_SRC)/Adafruit_GFX.cpp -lpthread

$(BUILD)/shared_buffer_test: shared_buffer_test.cpp $(LIB)/GfxSharedBuffer.h
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(LIB) -o $@ shared_buffer_test.cpp

$(BUILD)/clients_test: clients_test.cpp $(wildcard $(LIB)/*.h $(LIB)/*.cpp) stubs/Arduino.h
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -DARDUINO=100 -Istubs -I$(LIB) -o $@ clients_test.cpp $(LIB)/BackChannelParser.cpp -lpthread

$(BUILD)/multi_input_test: multi_input_test.cpp $(wildcard $(LIB)/*.h $(LIB)/transport/*.h) stubs/Arduino.h
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -DARDUINO=100 -Istubs -I$(LIB) -o $@ multi_input_test.cpp -lpthread

$(BUILD)/multi_share_test: multi_share_test.cpp $(wildcard $(LIB)/*.h $(LIB)/*.cpp $(LIB)/transport/*.h) stubs/Arduino.h
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -DARDUINO=100 -Istubs -I$(LIB) -o $@ multi_share_test.cpp $(LIB)/BackChannelParser.cpp -lpthread

$(BUILD)/wifi_test: wifi_test.cpp $(wildcard $(LIB)/*.h $(LIB)/*.cpp $(LIB)/transport/*) stubs/Arduino.h $(wildcard stubs/net/*.h)
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -DARDUINO=100 -Istubs -Istubs/net -I$(LIB) -o $@ wifi_test.cpp $(LIB)/transport/WiFiTransport.cpp $(LIB)/BackChannelParser.cpp -lpthread

# Arduino-ESP32 2.x compiles as gnu++11, stricter than the tests' C++17: check the sources that way.
# (The BLE transport needs the ESP32 libraries and is not covered; WiFi is checked against stubs/net.)
old-standard: $(ADAFRUIT_GFX)/src/Adafruit_GFX.h
	$(CXX) -std=gnu++11 -fsyntax-only -Wall -Wno-unused-function -Wno-unused-variable $(INCLUDES) $(LIB)/*.cpp
	$(CXX) -std=gnu++11 -fsyntax-only -Wall -Istubs/net $(INCLUDES) $(LIB)/transport/WiFiTransport.cpp
	for h in $(LIB)/*.h $(LIB)/transport/MultiTransport.h; do \
	    echo "#include \"$$h\"" | $(CXX) -std=gnu++11 -fsyntax-only -x c++ -I. $(INCLUDES) - || exit 1; done

test: old-standard $(BUILD)/button_test $(BUILD)/font_cache_test $(BUILD)/readback_test $(BUILD)/shared_buffer_test $(BUILD)/clients_test $(BUILD)/multi_input_test $(BUILD)/multi_share_test $(BUILD)/wifi_test
	./$(BUILD)/button_test
	./$(BUILD)/shared_buffer_test
	./$(BUILD)/clients_test
	./$(BUILD)/multi_input_test
	./$(BUILD)/multi_share_test
	./$(BUILD)/wifi_test
	./$(BUILD)/font_cache_test
	./$(BUILD)/readback_test
	rm -rf $(BUILD)/png
	python3 ../tools/capture2png.py $(BUILD)/captures.txt -o $(BUILD)/png
	python3 check_png.py $(BUILD)/png $(BUILD) phone canvas corner_area_ rot1

clean:
	rm -rf $(BUILD)

.PHONY: all test clean old-standard
