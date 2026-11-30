#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

#define DEFAULT_PORT 8080
#define FG_GREEN "\x1b[32m"
#define FG_BLUE "\x1b[34m"
#define RESET "\x1b[0m"

int
main(int argc, char **argv)
{
    long int port = DEFAULT_PORT;
    struct sockaddr_in serveraddr = {0};
    int listen_fd;
    char *p;
 
    if (argc > 1) {
        port = strtol(argv[1], &p, 10);
        if (argc > 2 || *p != '\0' || port < 1 || port > 65535) {
            fprintf(stderr, "usage: %s [port]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    printf(FG_BLUE "-------------------\n");
    printf("Welcome to Gunther!\n");
    printf("-------------------\n" RESET);

    serveraddr.sin_family = AF_INET;
    serveraddr.sin_port = htons(port);
    serveraddr.sin_addr.s_addr = htonl(INADDR_ANY);

    if ((listen_fd = socket(AF_INET, SOCK_STREAM, 0)) == -1) {
        perror("socket");
        exit(EXIT_FAILURE);
    }
    if ((bind(listen_fd, (const struct sockaddr*)&serveraddr, sizeof(serveraddr))) == -1) {
        perror("bind");
        exit(EXIT_FAILURE);
    }
    if (listen(listen_fd, 5) == -1) {
        perror("listen");
        exit(EXIT_FAILURE);
    }

    printf("\n");
    printf(FG_GREEN "Server listening on port %li...\n" RESET, port);

    fflush(stdout);
    /* temporary pause for testing */
    pause();
    close(listen_fd);

    return EXIT_SUCCESS;
}
