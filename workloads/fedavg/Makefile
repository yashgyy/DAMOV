CC      ?= gcc
HOOKS   := ../../simulator/misc/hooks
# Plain x86-64 (SSE2): the Pin version used by ZSim may not decode AVX/AVX-512.
CFLAGS  := -O3 -fopenmp -march=x86-64 -Wall -I$(HOOKS)

fedavg: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

test_step1: test_step1.c fedavg.c
	$(CC) $(CFLAGS) -o $@ $< -lm

test: fedavg test_step1
	./test_step1
	./fedavg 4 0 1000000 8 | grep checksum > out_cm.txt
	./fedavg 4 1 1000000 8 | grep checksum > out_aa.txt
	@if [ "$$(cut -d' ' -f1 out_cm.txt)" = "$$(cut -d' ' -f1 out_aa.txt)" ]; \
	  then echo "END-TO-END: checksums match"; \
	  else echo "END-TO-END: checksums DIFFER"; exit 1; fi

clean:
	rm -f fedavg test_step1 out_cm.txt out_aa.txt

.PHONY: test clean
