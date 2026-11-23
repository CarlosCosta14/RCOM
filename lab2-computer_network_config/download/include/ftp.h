#ifndef FTP_H
#define FTP_H

#include <stddef.h>

#define FTP_CONTROL_PORT 21
#define FTP_LINE_MAX     1024

/* Opens a TCP connection to ip:port. Returns the socket fd, or -1. */
int connect_socket(const char *ip, int port);

/*
 * Reads one complete FTP reply (RFC 959 §4.2), single- or multi-line.
 * The last line (e.g. "227 Entering Passive Mode (...)") is copied into
 * `last_line` if it is not NULL. Returns the 3-digit reply code, or -1 if
 * the connection closed or the reply is malformed.
 */
int ftp_read_response(int sockfd, char *last_line, size_t size);

/*
 * Sends "<cmd>\r\n" or "<cmd> <arg>\r\n" (arg may be NULL) and reads the reply.
 * Returns the reply code, or -1 on error.
 */
int ftp_command(int sockfd, const char *cmd, const char *arg,
                char *last_line, size_t size);

/*
 * Parses the reply to PASV:  "227 Entering Passive Mode (h1,h2,h3,h4,p1,p2)."
 * Writes "h1.h2.h3.h4" into `ip` and p1*256 + p2 into `*port`.
 * Returns 0 on success, -1 if the reply has an unexpected format.
 */
int parse_pasv(const char *reply, char *ip, size_t ip_size, int *port);

/*
 * Reads the data connection until the server closes it (read() == 0) and
 * writes everything into a new local file `filename`.
 * Returns the number of bytes received, or -1 on error (partial file removed).
 */
long long ftp_receive_file(int data_fd, const char *filename);

#endif /* FTP_H */
