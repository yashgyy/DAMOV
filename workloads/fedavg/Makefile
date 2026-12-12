CC      ?= gcc
HOOKS   := ../../simulator/misc/hooks
# Plain x86-64 (SSE2): the Pin version used by ZSim may not decode AVX/AVX-512.
CFLAGS  := -O3 -fopenmp -march=x86-64 -Wall -I$(HOOKS)
TESTS   := test_step1 test_step2 test_step4

fedavg: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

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
	rm -f fedavg $(TESTS) out_cm.txt out_aa.txt

.PHONY: test clean
