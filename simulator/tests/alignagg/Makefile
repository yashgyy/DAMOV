# Step 3 unit tests: Ramulator vault counters.
# Needs simulator/ramulator/libramulator.so (built by: sh scripts/compile.sh r).
RAM     := ../../ramulator
CONFIG  := ../../ramulator-configs/HMC-config.cfg
CXX     ?= g++
CXXFLAGS := -std=c++11 -O2 -w -include cstdint -I$(RAM)

test_step3_ramulator: test_step3_ramulator.cpp $(RAM)/libramulator.so
	$(CXX) $(CXXFLAGS) -o $@ $< -L$(RAM) -lramulator -Wl,-rpath,$(abspath $(RAM))

test: test_step3_ramulator
	./test_step3_ramulator 32 pim $(CONFIG)
	./test_step3_ramulator 64 pim $(CONFIG)
	./test_step3_ramulator 4 host $(CONFIG)
	@echo "STEP 3 RAMULATOR TESTS PASSED"

clean:
	rm -f test_step3_ramulator step3_*.stats

.PHONY: test clean
