#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define DEFAULT_PORT 8080
#define FG_GREEN "\x1b[32m"
#define FG_BLUE "\x1b[34m"
#define RESET "\x1b[0m"
#define BYTES_MAX 8192
#define DOCROOT "public"
#define ERROR_CONTENT_TYPE "text/plain; charset=utf-8"
#define DEFAULT_CONTENT_TYPE "application/octet-stream"
#define ARR_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define BAD_REQUEST 400
#define FORBIDDEN 403
#define NOT_FOUND 404
#define SERVER_ERROR 500
#define NOT_IMPLEMENTED 501
#define NOT_SUPPORTED 505

static const char responseheadertemplate[] = "HTTP/1.1 %d %s\r\n"
    "Content-Type: %s\r\n"
    "Content-Length: %zu\r\n"
    "Connection: close\r\n"
    "\r\n";

struct request {
    const char *method;
    const char *target;
    const char *version;
};

struct mimetype {
    const char *ext;
    const char *contenttype;
};

static const struct mimetype mimetypes[] = {
    {"html", "text/html; charset=utf-8"},
    {"css", "text/css; charset=utf-8"},
    {"js", "text/javascript; charset=utf-8"},
    {"json", "application/json"},
    {"txt", "text/plain; charset=utf-8"},
    {"png", "image/png"},
    {"jpg", "image/jpeg"},
    {"jpeg", "image/jpeg"},
    {"svg", "image/svg+xml"},
    {"ico", "image/x-icon"},
};

struct responsestatus {
    int code;
    const char *reason;
};

static const struct responsestatus errorstatuses[] = {
    {BAD_REQUEST, "Bad Request"},
    {FORBIDDEN, "Forbidden"},
    {NOT_FOUND, "Not Found"},
    {SERVER_ERROR, "Internal Server Error"},
    {NOT_IMPLEMENTED, "Not Implemented"},
    {NOT_SUPPORTED, "HTTP Version Not Supported"}
};

static const char *
getcontenttype(const char *t)
{
    const char *ext = strrchr(t, '.');
    if (!ext) {
        return DEFAULT_CONTENT_TYPE;
    }
    ext += 1;

    for (size_t i = 0; i < ARR_LEN(mimetypes); i++) {
        if (strcasecmp(mimetypes[i].ext, ext) == 0) {
            return mimetypes[i].contenttype;
        }
    }

    return DEFAULT_CONTENT_TYPE;
}

static int
writeresponseheader(int fd, struct responsestatus status, const char *contenttype, size_t contentlen)
{
    char buf[BYTES_MAX];
    int responselen;

    if ((responselen = snprintf(buf, sizeof(buf), responseheadertemplate, status.code, status.reason, contenttype, contentlen)) < 0 ||
        responselen >= (int)sizeof(buf)) {
        if (responselen < 0) {
            perror("snprintf");
        } else {
            fprintf(stderr, "response too large\n");
        }
        return -1;
    }
    if (write(fd, buf, responselen) == -1) {
        perror("write");
        return -1;
    }

    printf("%d %s\n", status.code, status.reason);

    return 0;
}

static int
writeerrorresponse(int fd, int code)
{
    for (size_t i = 0; i < ARR_LEN(errorstatuses); i++) {
        if (errorstatuses[i].code == code) {
            return writeresponseheader(fd, errorstatuses[i], ERROR_CONTENT_TYPE, 0);
        }
    }

    return -1;
}

static int
writeresponsebody(int filefd, int clientfd)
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
getrequestpath(const char *target, char *outbuf, size_t bufsize)
{
    int pathlen;

    /* t is never empty: caller ensures it starts with '/' */
    const char *index = target[strlen(target) - 1] == '/' ? "index.html" : "";

    if ((pathlen = snprintf(outbuf, bufsize, "%s%s%s", DOCROOT, target, index)) < 0 ||
        pathlen >= (int)bufsize) {
        if (pathlen < 0) {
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
        return writeerrorresponse(fd, BAD_REQUEST);
    }
    printf("%s %s\n", req.method, req.target);

    if (strcmp(req.method, "GET") != 0) {
        return writeerrorresponse(fd, NOT_IMPLEMENTED);
    }

    if (strcmp(req.version, "HTTP/1.0") != 0 &&
        strcmp(req.version, "HTTP/1.1") != 0) {
        return writeerrorresponse(fd, NOT_SUPPORTED);
    }

    if (strstr(req.target, "..")) {
        return writeerrorresponse(fd, FORBIDDEN);
    }

    if (getrequestpath(req.target, path, sizeof(path)) != 0) {
        return writeerrorresponse(fd, SERVER_ERROR);
    }

    int filefd;
    if ((filefd = open(path, O_RDONLY)) < 0) {
        if (errno == ENOENT || errno == ENOTDIR) {
            return writeerrorresponse(fd, NOT_FOUND);
        } else if (errno == EACCES) {
            return writeerrorresponse(fd, FORBIDDEN);
        } else {
            perror("open");
            return writeerrorresponse(fd, SERVER_ERROR);
        }
    }

    struct stat st;
    if (fstat(filefd, &st) != 0) {
        perror("fstat");
        close(filefd);
        return writeerrorresponse(fd, SERVER_ERROR);
    }
    if (!S_ISREG(st.st_mode)) {
        close(filefd);
        return writeerrorresponse(fd, NOT_FOUND);
    }

    if (writeresponseheader(fd, (struct responsestatus){200, "OK"}, getcontenttype(path), (size_t)st.st_size) != 0) {
        close(filefd);
        return -1;
    }

    int rc = writeresponsebody(filefd, fd);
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
