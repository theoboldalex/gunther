#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

#define DEFAULT_PORT 8080
#define FG_GREEN "\x1b[32m"
#define FG_BLUE "\x1b[34m"
#define RESET "\x1b[0m"
#define BYTES_MAX 8192

static const char res[] = "HTTP/1.1 200 OK\r\n"
    "Content-Type: text/plain\r\n"
    "Content-Length: %zu\r\n"
    "Connection: close\r\n"
    "\r\n"
    "%s";

static int
handleclient(int fd)
{
    char bytes[BYTES_MAX];
    char buf[BYTES_MAX];
    int reslen;
    ssize_t byteslen;
    const char *message = "Hello, World!\r\n";

    size_t messagelen = strlen(message); 
    if ((byteslen = read(fd, bytes, sizeof(bytes))) <= 0) {
        if (byteslen == -1) {
            perror("read");
        } else {
            fprintf(stderr, "connection closed\n");
        }
        return -1;
    }

    printf("%.*s\n", (int)byteslen, bytes);
    fflush(stdout);
    
    if ((reslen = snprintf(buf, sizeof(buf), res, messagelen, message)) < 0 ||
        reslen >= (int)sizeof(buf)) {
        if (reslen < 0) {
            perror("snprintf");
        } else {
            fprintf(stderr, "response too large\n");
        }
        return -1;
    }
    if (write(fd, buf, reslen) == -1) {
        perror("write");
        return -1;
    }

    return 0;
}

int
main(int argc, char **argv)
{
    int listenfd;
    int optval = 1;
    long int port = DEFAULT_PORT;
    struct sockaddr_in serveraddr = {0};
 
    if (argc > 1) {
        char *p;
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

    if ((listenfd = socket(AF_INET, SOCK_STREAM, 0)) == -1) {
        perror("socket");
        exit(EXIT_FAILURE);
    }
    if (setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval)) == -1) {
        perror("setsockopt");
        exit(EXIT_FAILURE);
    }
    if ((bind(listenfd, (const struct sockaddr*)&serveraddr, sizeof(serveraddr))) == -1) {
        perror("bind");
        exit(EXIT_FAILURE);
    }
    if (listen(listenfd, 5) == -1) {
        perror("listen");
        exit(EXIT_FAILURE);
    }

    printf("\n");
    printf(FG_GREEN "Server listening on port %li...\n" RESET, port);

    fflush(stdout);

    for (;;) {
        int clientfd;
        if ((clientfd = accept(listenfd, NULL, NULL)) == -1) {
            perror("accept");
            continue;
        }

        handleclient(clientfd);

        close(clientfd);
    }

    return EXIT_SUCCESS;
}
