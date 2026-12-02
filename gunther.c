#include <errno.h>
#include <signal.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <limits.h>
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
#define DOCROOT "public"

static const char res[] = "HTTP/1.1 %d %s\r\n"
    "Content-Type: text/plain\r\n"
    "Content-Length: %zu\r\n"
    "Connection: close\r\n"
    "\r\n";

struct request {
    const char *method;
    const char *target;
    const char *version;
};

static int
wresheader(int fd, int code, const char *reason, size_t contentlen)
{
    char buf[BYTES_MAX];
    int reslen;

    if ((reslen = snprintf(buf, sizeof(buf), res, code, reason, contentlen)) < 0 ||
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

    printf("%d %s\n", code, reason);

    return 0;
}

static int
wresbody(int filefd, int clientfd)
{
    char buf[BYTES_MAX];
    ssize_t bytesread;
    while ((bytesread = read(filefd, buf, sizeof(buf))) > 0) {
        /* shortcut: potential for partial writes */
        if (write(clientfd, buf, bytesread) == -1) {
            perror("write");
            return -1;
        }
    }
    if (bytesread == -1) {
        perror("read");
        return -1;
    }

    return 0;
}

static int
writeresponse(int fd, int code, const char *reason, const char *body)
{
    size_t bodylen = strlen(body); 

    if (wresheader(fd, code, reason, bodylen) != 0) {
        return -1;
    }

    if (write(fd, body, bodylen) == -1) {
        perror("write");
        return -1;
    }

    return 0;
}

static int
parserequest(char *buf, struct request *r)
{
    char *eol = strstr(buf, "\r\n");
    if (!eol) {
        return -1;
    }
    *eol = '\0';

    char *sp1 = strchr(buf, ' ');
    if (!sp1) {
        return -1;
    }
    *sp1 = '\0';

    char *sp2 = strchr(sp1 + 1, ' ');
    if (!sp2) {
        return -1;
    }
    *sp2 = '\0';

    char *query = strchr(sp1 + 1, '?');
    if (query) {
        *query = '\0';
    }

    r->method = buf;
    r->target = sp1 + 1;
    r->version = sp2 + 1;

    return 0;
}

static int
getreqpath(const char *t, char *outbuf, size_t bufsize)
{
    int slen;
    int tlen = strlen(t);
    /* t is never empty: caller ensures it starts with '/' */
    const char *index = t[tlen - 1] == '/' ? "index.html" : "";

    if ((slen = snprintf(outbuf, bufsize, "%s%s%s", DOCROOT, t, index)) < 0 ||
        slen >= (int)bufsize) {
        if (slen < 0) {
            perror("snprintf");
        } else {
            fprintf(stderr, "path too long\n");
        }
        return -1;
    }

    return 0;
}

static int
handleclient(int fd)
{
    char bytes[BYTES_MAX];
    char path[PATH_MAX];
    ssize_t byteslen;
    struct request req;

    if ((byteslen = read(fd, bytes, sizeof(bytes) - 1)) <= 0) {
        if (byteslen == -1) {
            perror("read");
        } else {
            fprintf(stderr, "connection closed\n");
        }
        return -1;
    }

    bytes[byteslen] = '\0';

    if (parserequest(bytes, &req) != 0 || req.target[0] != '/') {
        printf("bad request\n");
        return writeresponse(fd, 400, "Bad Request", "");
    }
    printf("%s %s\n", req.method, req.target);

    if (strcmp(req.method, "GET") != 0) {
        return writeresponse(fd, 501, "Not Implemented", "");
    }

    if (strcmp(req.version, "HTTP/1.0") != 0 &&
        strcmp(req.version, "HTTP/1.1") != 0) {
        return writeresponse(fd, 505, "HTTP Version Not Supported", "");
    }

    if (strstr(req.target, "..")) {
        return writeresponse(fd, 403, "Forbidden", "");
    }

    if (getreqpath(req.target, path, sizeof(path)) != 0) {
        return writeresponse(fd, 500, "Internal Server Error", "");
    }

    int filefd;
    if ((filefd = open(path, O_RDONLY)) < 0) {
        if (errno == ENOENT || errno == ENOTDIR) {
            return writeresponse(fd, 404, "Not Found", "");
        } else if (errno == EACCES) {
            return writeresponse(fd, 403, "Forbidden", "");
        } else {
            perror("open");
            return writeresponse(fd, 500, "Internal Server Error", "");
        }
    }

    struct stat st;
    if (fstat(filefd, &st) != 0) {
        perror("fstat");
        close(filefd);
        return writeresponse(fd, 500, "Internal Server Error", "");
    }
    if (!S_ISREG(st.st_mode)) {
        close(filefd);
        return writeresponse(fd, 404, "Not Found", "");
    }

    if (wresheader(fd, 200, "OK", (size_t)st.st_size) != 0) {
        close(filefd);
        return -1;
    }

    int rc = wresbody(filefd, fd);
    close(filefd);

    return rc;
}

int
main(int argc, char **argv)
{
    int listenfd;
    int optval = 1;
    long int port = DEFAULT_PORT;
    struct sockaddr_in serveraddr = {0};

    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
 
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
    printf("-------------------" RESET "\n");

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
    printf(FG_GREEN "Server listening on port %li..." RESET "\n", port);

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
