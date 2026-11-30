#include <stdio.h>
#include <stdlib.h>

#define DEFAULT_PORT "8080"

int
main(int argc, char **argv)
{
    const char *port = DEFAULT_PORT;

    if (argc > 2) {
        fprintf(stderr, "usage: %s [port]\n", argv[0]);

        return EXIT_FAILURE;
    }
    if (argc > 1) {
        port = argv[1];
    }

    printf("Welcome to Gunther!\n");
    printf("Server running on port %s\n", port != NULL ? port : DEFAULT_PORT);

    return EXIT_SUCCESS;
}
