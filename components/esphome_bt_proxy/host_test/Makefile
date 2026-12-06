CC ?= cc
CFLAGS = -std=c99 -Wall -Wextra -Werror -I../src

.PHONY: test clean
test: test_pb
	./test_pb

test_pb: test_pb.c ../src/pb.c ../src/pb.h
	$(CC) $(CFLAGS) -o $@ test_pb.c ../src/pb.c

clean:
	rm -f test_pb
