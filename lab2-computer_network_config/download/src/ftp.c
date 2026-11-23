/*
 * ftp.c — TCP sockets and the FTP control-connection dialogue (RFC 959).
 */
#include "ftp.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* ------------------------------------------------------------------------ */
/* TCP connection (based on reference/clientTCP.c)                          */
/* ------------------------------------------------------------------------ */

int connect_socket(const char *ip, int port)
{
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    /* Both fields must be in network byte order (big endian):
     * inet_addr() already returns it that way; the port needs htons(). */
    server_addr.sin_addr.s_addr = inet_addr(ip);
    server_addr.sin_port = htons((unsigned short) port);

    if (server_addr.sin_addr.s_addr == INADDR_NONE) {
        fprintf(stderr, "Invalid IP address \"%s\"\n", ip);
        return -1;
    }

    int sockfd = socket(AF_INET, SOCK_STREAM, 0);   /* SOCK_STREAM = TCP */
    if (sockfd < 0) {
        perror("socket()");
        return -1;
    }

    /* connect() performs the TCP 3-way handshake (SYN, SYN-ACK, ACK). */
    if (connect(sockfd, (struct sockaddr *) &server_addr, sizeof(server_addr)) < 0) {
        perror("connect()");
        close(sockfd);
        return -1;
    }

    return sockfd;
}

/* ------------------------------------------------------------------------ */
/* Reading replies                                                          */
/* ------------------------------------------------------------------------ */

/*
 * Reads one line (up to '\n') from the socket, one byte at a time, and stores
 * it without the trailing "\r\n". TCP is a byte stream: one read() may return
 * half a line or several lines, so we cannot assume read() == one reply.
 * Lines longer than `size` are truncated (the rest is consumed and dropped).
 * Returns 0 on success, -1 on error or if the server closed the connection.
 */
static int read_line(int sockfd, char *buf, size_t size)
{
    size_t len = 0;
    char c;

    for (;;) {
        ssize_t n = read(sockfd, &c, 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;            /* error, or 0 = connection closed */
        if (c == '\n')
            break;
        if (len + 1 < size)
            buf[len++] = c;
    }

    if (len > 0 && buf[len - 1] == '\r')
        len--;
    buf[len] = '\0';
    return 0;
}

/* True if the line starts with a 3-digit reply code. */
static int has_code(const char *line)
{
    return isdigit((unsigned char) line[0]) &&
           isdigit((unsigned char) line[1]) &&
           isdigit((unsigned char) line[2]);
}

int ftp_read_response(int sockfd, char *last_line, size_t size)
{
    char line[FTP_LINE_MAX];

    /* First line: "xyz text" (single-line) or "xyz-text" (multi-line). */
    if (read_line(sockfd, line, sizeof(line)) != 0 || !has_code(line)) {
        fprintf(stderr, "Connection closed or malformed reply\n");
        return -1;
    }
    printf("< %s\n", line);

    if (line[3] == '-') {
        /* Multi-line: keep reading until a line with the SAME code followed
         * by a space (or end of line). Lines in between may be anything. */
        char code[4] = { line[0], line[1], line[2], '\0' };
        do {
            if (read_line(sockfd, line, sizeof(line)) != 0) {
                fprintf(stderr, "Connection closed in the middle of a reply\n");
                return -1;
            }
            printf("< %s\n", line);
        } while (strncmp(line, code, 3) != 0 || (line[3] != ' ' && line[3] != '\0'));
    }

    if (last_line != NULL && size > 0)
        snprintf(last_line, size, "%s", line);

    /* The code is the first 3 characters. */
    return (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
}

/* ------------------------------------------------------------------------ */
/* Sending commands                                                         */
/* ------------------------------------------------------------------------ */

/* write() may send fewer bytes than asked; loop until everything is sent.
 * MSG_NOSIGNAL: if the server closed the socket, return an error instead of
 * killing the process with SIGPIPE. */
static int send_all(int sockfd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = send(sockfd, buf, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror("send()");
            return -1;
        }
        buf += n;
        len -= (size_t) n;
    }
    return 0;
}

int ftp_command(int sockfd, const char *cmd, const char *arg,
                char *last_line, size_t size)
{
    char buf[FTP_LINE_MAX];
    int len;

    /* Every FTP command ends in CRLF ("\r\n"), as in Telnet. */
    if (arg != NULL)
        len = snprintf(buf, sizeof(buf), "%s %s\r\n", cmd, arg);
    else
        len = snprintf(buf, sizeof(buf), "%s\r\n", cmd);

    if (len < 0 || (size_t) len >= sizeof(buf)) {
        fprintf(stderr, "Command too long\n");
        return -1;
    }

    /* Log what we send, but never print the password. */
    if (strcmp(cmd, "PASS") == 0)
        printf("> PASS ****\n");
    else
        printf("> %.*s\n", len - 2, buf);

    if (send_all(sockfd, buf, (size_t) len) != 0)
        return -1;

    return ftp_read_response(sockfd, last_line, size);
}

/* ------------------------------------------------------------------------ */
/* Passive mode and file transfer                                           */
/* ------------------------------------------------------------------------ */

int parse_pasv(const char *reply, char *ip, size_t ip_size, int *port)
{
    int h1, h2, h3, h4, p1, p2;

    /* The 6 numbers come between parentheses; the text before varies by server. */
    const char *open = strchr(reply, '(');
    if (open == NULL ||
        sscanf(open, "(%d,%d,%d,%d,%d,%d)", &h1, &h2, &h3, &h4, &p1, &p2) != 6)
        return -1;

    int fields[6] = { h1, h2, h3, h4, p1, p2 };
    for (int i = 0; i < 6; i++)
        if (fields[i] < 0 || fields[i] > 255)
            return -1;

    snprintf(ip, ip_size, "%d.%d.%d.%d", h1, h2, h3, h4);
    /* The port is 16 bits sent as two bytes: high byte p1, low byte p2. */
    *port = p1 * 256 + p2;
    return 0;
}

long long ftp_receive_file(int data_fd, const char *filename)
{
    /* "wb": binary mode, so bytes are written exactly as received. */
    FILE *file = fopen(filename, "wb");
    if (file == NULL) {
        perror("fopen()");
        return -1;
    }

    char buf[8192];
    long long total = 0;

    for (;;) {
        ssize_t n = read(data_fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror("read()");
            goto fail;
        }
        if (n == 0)
            break;   /* server closed the data connection = end of file */

        if (fwrite(buf, 1, (size_t) n, file) != (size_t) n) {
            perror("fwrite()");
            goto fail;
        }
        total += n;
    }

    if (fclose(file) != 0) {
        perror("fclose()");
        remove(filename);
        return -1;
    }
    return total;

fail:
    fclose(file);
    remove(filename);   /* do not leave a truncated file behind */
    return -1;
}
