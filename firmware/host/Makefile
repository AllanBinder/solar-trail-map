# Host build of the map core: unit tests, synthetic data generator and the
# PNG renderer. Needs only a C++17 compiler (Xcode command line tools).
#
#   make            build everything into build/
#   make test       run the unit tests
#   make demo       synthesize test data into build/fsroot and render PNGs to build/out
#   make data       copy the synthetic pack + GPX into ../data for `pio run -t uploadfs`
#   make clean

CXX ?= c++
CXXFLAGS ?= -std=c++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
CPPFLAGS += -I../lib/mapcore/src -I../include -I.

CORE_SRC := $(wildcard ../lib/mapcore/src/*.cpp)
CORE_OBJ := $(patsubst ../lib/mapcore/src/%.cpp,build/core/%.o,$(CORE_SRC))

all: build/render build/synth build/run_tests

build/core/%.o: ../lib/mapcore/src/%.cpp $(wildcard ../lib/mapcore/src/*.h) ../include/config.h
	@mkdir -p build/core
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/%.o: %.cpp $(wildcard *.h) $(wildcard ../lib/mapcore/src/*.h) ../include/config.h
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/t/test_main.o: tests/test_main.cpp $(wildcard ../lib/mapcore/src/*.h) ../include/config.h
	@mkdir -p build/t
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/render: build/render_main.o build/png.o $(CORE_OBJ)
	$(CXX) $^ -o $@

build/synth: build/synth.o $(CORE_OBJ)
	$(CXX) $^ -o $@

build/run_tests: build/t/test_main.o $(CORE_OBJ)
	$(CXX) $^ -o $@

test: build/run_tests
	./build/run_tests

demo: build/render build/synth
	./build/synth build/fsroot
	./build/render --root build/fsroot --out build/out --mono

data: build/synth
	./build/synth build/fsroot
	mkdir -p ../data/maps ../data/trails
	cp build/fsroot/maps/*.tpk ../data/maps/
	cp build/fsroot/trails/*.gpx ../data/trails/

clean:
	rm -rf build

.PHONY: all test demo data clean
