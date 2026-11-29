CFLAGS = -std=c99 -Wall -Wextra -pedantic -D_XOPEN_SOURCE=700

gunther: gunther.c
	$(CC) $(CFLAGS) -o ./dist/$@ gunther.c

clean:
	rm -f dist/* 

.PHONY: clean
