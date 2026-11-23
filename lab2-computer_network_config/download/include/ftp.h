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

#endif /* FTP_H */
