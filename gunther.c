#include <stdio.h>
#include <stdlib.h>

#define DEFAULT_PORT "8080"
#define FG_BLUE "\x1b[32m"
#define FG_RED "\x1b[34m"
#define RESET "\x1b[0m"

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

    printf(FG_RED "-------------------\n");
    printf("Welcome to Gunther!\n");
    printf("-------------------\n" RESET);
    printf("\n");
    printf(FG_BLUE "Server running on port %s...\n" RESET,
        port != NULL ? port : DEFAULT_PORT);

    return EXIT_SUCCESS;
}
