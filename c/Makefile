CC ?= cc
CFLAGS ?= -O3 -ffast-math -std=c99 -Wall -Wextra
B = ../build
LIB = escher.c rx.inc audio.inc ident.inc escher.h
all: $(B)/escher
$(B)/escher: escher_cli.c $(LIB)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ escher_cli.c escher.c -lm
clean:
	rm -f $(B)/escher
