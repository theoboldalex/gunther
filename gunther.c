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
#include <sys/time.h>
#include <unistd.h>

#define ARR_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define DEFAULT_PORT 8080
#define BACKLOG 64
#define FG_GREEN "\x1b[32m"
#define FG_BLUE "\x1b[34m"
#define RESET "\x1b[0m"
#define REQUEST_MAX 8192
#define HEADER_MAX 512
#define CHUNK_SIZE 65536
#define DOCROOT "public"
#define ERROR_CONTENT_TYPE "text/plain; charset=utf-8"
#define DEFAULT_CONTENT_TYPE "application/octet-stream"
#define CLIENT_TIMEOUT 10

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

enum status {
    STATUS_OK = 200,
    STATUS_BAD_REQUEST = 400,
    STATUS_FORBIDDEN = 403,
    STATUS_NOT_FOUND = 404,
    STATUS_REQ_TIMEOUT = 408,
    STATUS_HEADER_TOO_LARGE = 431,
    STATUS_SERVER_ERROR = 500,
    STATUS_NOT_IMPLEMENTED = 501,
    STATUS_VERSION_NOT_SUPPORTED = 505
};

enum requestcode {
    REQ_OK = 0,
    REQ_ERR = -1,
    REQ_TOO_LONG = -2,
    REQ_TIMEOUT = -3
};

struct responsestatus {
    enum status code;
    const char *reason;
};

/* 500 Server Error is always required as a fallback status. DO NOT REMOVE */
static const struct responsestatus statuses[] = {
    {STATUS_OK, "OK"},
    {STATUS_BAD_REQUEST, "Bad Request"},
    {STATUS_FORBIDDEN, "Forbidden"},
    {STATUS_NOT_FOUND, "Not Found"},
    {STATUS_REQ_TIMEOUT, "Request Timeout"},
    {STATUS_HEADER_TOO_LARGE, "Request Header Fields Too Large"},
    {STATUS_SERVER_ERROR, "Internal Server Error"},
    {STATUS_NOT_IMPLEMENTED, "Not Implemented"},
    {STATUS_VERSION_NOT_SUPPORTED, "HTTP Version Not Supported"}
};

static const char *
getcontenttype(const char *path)
{
    const char *ext = strrchr(path, '.');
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

static const struct responsestatus *
getstatus(enum status code)
{
    for (size_t i = 0; i < ARR_LEN(statuses); i++) {
        if (statuses[i].code == code) {
            return &statuses[i];
        }
    }

    return NULL;
}

static int
sendall(int clientfd, const char *bytes, size_t byteslen)
{
    ssize_t written;
    while (byteslen != 0) {
        if ((written = write(clientfd, bytes, byteslen)) == -1) {
            if (errno == EINTR) {
                continue;
            }

            perror("write");
            return -1;
        }

        bytes += (size_t)written;
        byteslen -= (size_t)written;
    }

    return 0;
}

static int
sendhead(int clientfd, enum status code, const char *contenttype, size_t contentlen)
{
    char buf[HEADER_MAX];
    int responselen;
    const struct responsestatus *s;
    static const char fmt[] = "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n";

    if ((s = getstatus(code)) == NULL) {
        fprintf(stderr, "unknown status %d, sending %d\n", code, STATUS_SERVER_ERROR);
        s = getstatus(STATUS_SERVER_ERROR);
    }

    if ((responselen = snprintf(buf, sizeof(buf), fmt, s->code, s->reason, contenttype, contentlen)) < 0 ||
        responselen >= (int)sizeof(buf)) {
        if (responselen < 0) {
            perror("snprintf");
        } else {
            fprintf(stderr, "response too large\n");
        }
        return -1;
    }
    if (sendall(clientfd, buf, responselen) == -1) {
        return -1;
    }

    printf("%d %s\n", s->code, s->reason);

    return 0;
}

static int
sendbody(int clientfd, int filefd)
{
    char buf[CHUNK_SIZE];
    ssize_t bytesread;
    while ((bytesread = read(filefd, buf, sizeof(buf))) > 0) {
        if (sendall(clientfd, buf, bytesread) == -1) {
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
senderror(int clientfd, enum status code)
{
    return sendhead(clientfd, code, ERROR_CONTENT_TYPE, 0);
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

    /* target is never empty: caller ensures it starts with '/' */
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

static enum requestcode
readrequest(int clientfd, char *buf, size_t bufsize)
{
    ssize_t byteslen;
    size_t total = 0;

    buf[0] = '\0';
    do {
        if (total >= bufsize - 1) {
            return REQ_TOO_LONG;
        }

        if ((byteslen = read(clientfd, buf + total, bufsize - 1 - total)) <= 0) {
            if (byteslen == -1) {
                if (errno == EINTR) {
                    continue;
                }
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return REQ_TIMEOUT;
                }
                perror("read");
            } else {
                fprintf(stderr, "connection closed\n");
            }
            return REQ_ERR;
        }
        total += byteslen;
        buf[total] = '\0';
    } while (!strstr(buf, "\r\n\r\n"));

    return REQ_OK;
}

static int
handleclient(int clientfd)
{
    char bytes[REQUEST_MAX];
    char path[PATH_MAX];
    struct request req;

    enum requestcode reqcode;
    if ((reqcode = readrequest(clientfd, bytes, sizeof(bytes))) != REQ_OK) {
        if (reqcode == REQ_TOO_LONG) {
            return senderror(clientfd, STATUS_HEADER_TOO_LARGE);
        }
        if (reqcode == REQ_TIMEOUT) {
            return senderror(clientfd, STATUS_REQ_TIMEOUT);
        }
        return -1;
    }

    if (parserequest(bytes, &req) != 0 || req.target[0] != '/') {
        printf("bad request\n");
        return senderror(clientfd, STATUS_BAD_REQUEST);
    }
    printf("%s %s\n", req.method, req.target);

    if (strcmp(req.method, "GET") != 0) {
        return senderror(clientfd, STATUS_NOT_IMPLEMENTED);
    }

    if (strcmp(req.version, "HTTP/1.0") != 0 &&
        strcmp(req.version, "HTTP/1.1") != 0) {
        return senderror(clientfd, STATUS_VERSION_NOT_SUPPORTED);
    }

    if (strstr(req.target, "..")) {
        return senderror(clientfd, STATUS_FORBIDDEN);
    }

    if (getrequestpath(req.target, path, sizeof(path)) != 0) {
        return senderror(clientfd, STATUS_SERVER_ERROR);
    }

    int filefd;
    if ((filefd = open(path, O_RDONLY)) < 0) {
        if (errno == ENOENT || errno == ENOTDIR) {
            return senderror(clientfd, STATUS_NOT_FOUND);
        } else if (errno == EACCES) {
            return senderror(clientfd, STATUS_FORBIDDEN);
        } else {
            perror("open");
            return senderror(clientfd, STATUS_SERVER_ERROR);
        }
    }

    struct stat st;
    if (fstat(filefd, &st) != 0) {
        perror("fstat");
        close(filefd);
        return senderror(clientfd, STATUS_SERVER_ERROR);
    }
    if (!S_ISREG(st.st_mode)) {
        close(filefd);
        return senderror(clientfd, STATUS_NOT_FOUND);
    }

    if (sendhead(clientfd, STATUS_OK, getcontenttype(path), (size_t)st.st_size) != 0) {
        close(filefd);
        return -1;
    }

    int rc = sendbody(clientfd, filefd);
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
    signal(SIGCHLD, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);

    if (argc > 1) {
        char *p;
        port = strtol(argv[1], &p, 10);
        if (argc > 2 || *p != '\0' || port < 1 || port > 65535) {
            fprintf(stderr, "usage: %s [port]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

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
    if (listen(listenfd, BACKLOG) == -1) {
        perror("listen");
        exit(EXIT_FAILURE);
    }

    int colour = isatty(STDOUT_FILENO) && !getenv("NO_COLOR");
    static const char message[] = "%s"
        "-------------------\n"
        "Welcome to Gunther!\n"
        "-------------------"
        "%s"
        "\n\n"
        "%s"
        "Server listening on port %li..."
        "%s"
        "\n";
    const char *bannercolour = colour ? FG_BLUE : "";
    const char *reset = colour ? RESET : "";
    const char *listeningcolour = colour ? FG_GREEN : "";

    printf(message, bannercolour, reset, listeningcolour, port, reset);

    struct timeval tv;
    tv.tv_sec = CLIENT_TIMEOUT;
    tv.tv_usec = 0;

    for (;;) {
        int clientfd;
        if ((clientfd = accept(listenfd, NULL, NULL)) == -1) {
            perror("accept");
            continue;
        }
        if (setsockopt(clientfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == -1 ||
            setsockopt(clientfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == -1) {
            perror("setsockopt");
            close(clientfd);
            continue;
        }

        pid_t cpid;
        if ((cpid = fork()) == -1) {
            perror("fork");
            close(clientfd);
            continue;
        }

        if (cpid == 0) {
            close(listenfd);
            handleclient(clientfd);
            close(clientfd);
            exit(EXIT_SUCCESS);
        }

        close(clientfd);
    }

    return EXIT_SUCCESS;
}
