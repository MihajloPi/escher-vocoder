# Builds the command-line tool, build/escher. The library is src/escher.c (it
# includes the .inc files next to it), with include/ on the include path.
CC ?= cc
CFLAGS ?= -O3 -ffast-math -std=c99 -Wall -Wextra
B = build
LIB = src/escher.c src/rx.inc src/audio.inc src/ident.inc include/escher.h
all: $(B)/escher
$(B)/escher: src/escher_cli.c $(LIB)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Iinclude -o $@ src/escher_cli.c src/escher.c -lm
clean:
	rm -f $(B)/escher
