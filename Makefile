CFLAGS = -std=c99 -Wall -Wextra -pedantic -D_XOPEN_SOURCE=700
DIST = ./dist

gunther: gunther.c
	$(CC) $(CFLAGS) -o $(DIST)/$@ gunther.c

clean:
	rm -f dist/* 

.PHONY: clean
