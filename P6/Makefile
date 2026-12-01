CC      = gcc
CFLAGS  = -Wall -Wextra -g -O0 -std=gnu11

GIVEN   = disk.o fs_given.o
OBJS    = $(GIVEN) fs.o

# Usage:
#   make             build ./runtests and ./fsutil
#   make test        build and run all the tests
#   make test V=1    ... verbose: print every operation
#   make T05         build and run only test T05 (any T00..T14)
#   make clean       remove build files and test outputs

all: runtests fsutil

runtests: runtests.o $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

fsutil: fsutil.o $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c fs.h
	$(CC) $(CFLAGS) -c $<

VERBOSE = $(if $(V),-v,)

test: runtests fsutil
	./runtests $(VERBOSE)

T%: runtests
	./runtests $(VERBOSE) T$*

clean:
	rm -f *.o runtests fsutil
	rm -rf tests/out

.PHONY: all test clean
