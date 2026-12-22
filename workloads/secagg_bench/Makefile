CC = gcc
CFLAGS = -O3 -march=native -Wall -Wextra
LDLIBS = -lcrypto -lpthread

maskbench: maskbench.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

# ResNet-18, K = 32; arguments: d K threads GHz
run: maskbench
	./maskbench 11689512 32 $(shell nproc) 2.8

clean:
	rm -f maskbench
