CC      ?= gcc
HOOKS   := ../../simulator/misc/hooks
# Plain x86-64 (SSE2): the Pin version used by ZSim may not decode AVX/AVX-512.
CFLAGS  := -O3 -fopenmp -march=x86-64 -Wall -I$(HOOKS)
TESTS   := test_step1 test_step2 test_step4

fedavg: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

# Kernel v2 (Step 9): same source, -DFEDAVG_V2. Changes ALIGNAGG only.
# v1 built under another name, so test9 never rebuilds the fedavg binary a sweep is using.
fedavg_v1check: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

fedavg_v2: fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -o $@ $<

test_step9: test_step9.c fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -o $@ $< -lm

# v2 unit tests, then v2 against v1 on every variant (checksums must be equal).
test9: fedavg_v1check fedavg_v2 test_step9
	./test_step9
	@for args in "4 1 1000000 8 0 0" "16 1 1000000 8 0 0" "64 1 1000000 8 0 0" \
	            "4 1 1000000 8 0 1 2" "16 1 1000000 8 0 1 3" "64 1 1000000 8 0 1 2" \
	            "4 1 1000000 8 0 2 1" "16 1 1000000 8 0 2 10" "64 1 1000000 8 0 2 10"; do \
	   A=$$(./fedavg_v1check $$args | grep -o 'checksum=[0-9.]*'); B=$$(./fedavg_v2 $$args | grep -o 'checksum=[0-9.]*'); \
	   [ -n "$$A" ] && [ "$$A" = "$$B" ] || { echo "V2 END-TO-END: '$$args' v1 $$A v2 $$B"; exit 1; }; done; \
	 echo "V2 END-TO-END: v2 checksums equal v1 (dense, fold, sparse; 4/16/64 threads)"

test_%: test_%.c fedavg.c
	$(CC) $(CFLAGS) -o $@ $< -lm

test: fedavg $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; echo; done
	./fedavg 4 0 1000000 8 | grep checksum > out_cm.txt
	./fedavg 4 1 1000000 8 | grep checksum > out_aa.txt
	@if [ "$$(cut -d' ' -f1 out_cm.txt)" = "$$(cut -d' ' -f1 out_aa.txt)" ]; \
	  then echo "END-TO-END: checksums match"; \
	  else echo "END-TO-END: checksums DIFFER"; exit 1; fi
	@./fedavg 4 1 1000000 8 0 | grep -q "affinity: OK" \
	  && echo "END-TO-END: thread-id affinity OK" \
	  || { echo "END-TO-END: thread-id affinity BROKEN"; exit 1; }
	@D=$$(./fedavg 4 0 1000000 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	 for L in 0 1; do F=$$(./fedavg 4 $$L 1000000 8 0 1 2 | grep -o 'checksum=[0-9.]*'); \
	   [ "$$F" = "$$D" ] || { echo "END-TO-END: fold layout $$L $$F differs from dense $$D"; exit 1; }; done; \
	 echo "END-TO-END: fold checksums equal dense"
	@for E in 1 10; do \
	   A=$$(./fedavg 4 0 1000000 8 0 2 $$E | grep -o 'checksum=[0-9.]*'); \
	   B=$$(./fedavg 4 1 1000000 8 0 2 $$E | grep -o 'checksum=[0-9.]*'); \
	   [ -n "$$A" ] && [ "$$A" = "$$B" ] || { echo "END-TO-END: sparse $$E% layouts differ ($$A / $$B)"; exit 1; }; done; \
	 echo "END-TO-END: sparse checksums match (1% and 10%)"

clean:
	rm -f fedavg fedavg_v2 fedavg_v1check test_step9 $(TESTS) out_cm.txt out_aa.txt

.PHONY: test test9 clean

# Dense with arrival writes (NIC writes charged): kernel v2 plus -DFEDAVG_ARRIVE.
fedavg_arrive: fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -DFEDAVG_ARRIVE -o $@ $<

# Review baseline (LAYOUT 2): client-major buffers walked with the ALIGNAGG traversal.
# Same flags as fedavg_v2, under its own name so earlier sweeps' binaries stay untouched.
fedavg_cmv: fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -o $@ $<

test_cmv: test_cmv.c fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -o $@ $< -lm

# Unit tests, then end to end: layout 2 checksums equal layouts 0 and 1; fold is rejected.
testcmv: fedavg_cmv test_cmv
	./test_cmv
	@for T in 1 4 16 64; do \
	   A=$$(./fedavg_cmv $$T 0 1000000 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	   B=$$(./fedavg_cmv $$T 1 1000000 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	   C=$$(./fedavg_cmv $$T 2 1000000 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	   [ -n "$$A" ] && [ "$$A" = "$$B" ] && [ "$$A" = "$$C" ] || { echo "CMV END-TO-END: T=$$T $$A $$B $$C"; exit 1; }; done; \
	 if ./fedavg_cmv 4 2 1000 8 0 1 2 > /dev/null 2>&1; then echo "CMV: layout 2 with fold not rejected"; exit 1; fi; \
	 echo "CMV END-TO-END: layout 2 checksums equal layouts 0 and 1 (1/4/16/64 threads); fold rejected"

# Step 16 (LAYOUT 3): as fedavg_cmv, but the client stride is an odd number of 8 KB slots.
fedavg_odd: fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -o $@ $<

# MobileNetV2 size (1712 slots per client, even): layout 3 must add one slot and match layout 0.
testodd: fedavg_odd
	@for T in 1 4 16 64; do \
	   A=$$(./fedavg_odd $$T 0 3504872 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	   C=$$(./fedavg_odd $$T 3 3504872 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	   [ -n "$$A" ] && [ "$$A" = "$$C" ] || { echo "ODD: T=$$T $$A $$C"; exit 1; }; done; \
	 ./fedavg_odd 4 3 3504872 8 0 0 | grep -q 'padded 3508224' || { echo "ODD: stride not padded"; exit 1; }; \
	 if ./fedavg_odd 4 3 1000 8 0 1 2 > /dev/null 2>&1; then echo "ODD: layout 3 with fold not rejected"; exit 1; fi; \
	 echo "ODD: layout 3 checksums equal layout 0 (1/4/16/64 threads); stride 1713 slots; fold rejected"
