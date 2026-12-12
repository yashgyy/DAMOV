# Step 3 unit tests: Ramulator vault counters.
# Needs simulator/ramulator/libramulator.so (built by: sh scripts/compile.sh r).
RAM     := ../../ramulator
CONFIG  := ../../ramulator-configs/HMC-config.cfg
CXX     ?= g++
CXXFLAGS := -std=c++11 -O2 -w -include cstdint -I$(RAM)

test_step3_ramulator: test_step3_ramulator.cpp $(RAM)/libramulator.so
	$(CXX) $(CXXFLAGS) -o $@ $< -L$(RAM) -lramulator -Wl,-rpath,$(abspath $(RAM))

test_step6_ramulator: test_step6_ramulator.cpp $(RAM)/libramulator.so
	$(CXX) $(CXXFLAGS) -o $@ $< -L$(RAM) -lramulator -Wl,-rpath,$(abspath $(RAM))

test: test_step3_ramulator
	./test_step3_ramulator 32 pim $(CONFIG)
	./test_step3_ramulator 64 pim $(CONFIG)
	./test_step3_ramulator 4 host $(CONFIG)
	@echo "STEP 3 RAMULATOR TESTS PASSED"

test6: test_step6_ramulator
	./test_step6_ramulator 64 pim on $(CONFIG)
	./test_step6_ramulator 64 pim off $(CONFIG)
	./test_step6_ramulator 32 pim on $(CONFIG)
	./test_step6_ramulator 4 pim on $(CONFIG)
	./test_step6_ramulator 4 host on $(CONFIG) > step6_host_on.out; st=$$?; cat step6_host_on.out; exit $$st
	./test_step6_ramulator 4 host off $(CONFIG) > step6_host_off.out; st=$$?; cat step6_host_off.out; exit $$st
	@a=$$(grep fingerprint step6_host_on.out); b=$$(grep fingerprint step6_host_off.out); \
	  if [ -n "$$a" ] && [ "$$a" = "$$b" ]; then echo "host latencies identical with and without the flag"; \
	  else echo "FAIL: host latencies differ with the flag"; exit 1; fi
	@echo "STEP 6 RAMULATOR TESTS PASSED"

clean:
	rm -f test_step3_ramulator step3_*.stats test_step6_ramulator step6_*.stats step6_*.out

.PHONY: test test6 clean
