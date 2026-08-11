CC = gcc
CFLAGS = -O2 -Wall -Wextra -Wpedantic
LDFLAGS =
LDLIBS =

.PHONY: all clean

all: code

code: main.c buddy.c buddy.h utils.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ main.c buddy.c $(LDLIBS)

clean:
	$(RM) code
