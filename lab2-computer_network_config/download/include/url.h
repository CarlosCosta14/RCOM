#ifndef URL_H
#define URL_H

#define URL_FIELD_MAX 256
#define URL_PATH_MAX  1024
#define URL_IP_MAX    16   /* "255.255.255.255" + '\0' */

/*
 * Parsed form of  ftp://[<user>:<password>@]<host>/<url-path>   (RFC 1738)
 *
 * Example: ftp://demo:password@test.rebex.net/pub/readme.txt
 *   user     = "demo"
 *   password = "password"
 *   host     = "test.rebex.net"
 *   path     = "pub/readme.txt"   (sent in RETR, without the leading '/')
 *   filename = "readme.txt"       (name of the local file we create)
 *   ip       = "194.108.117.16"   (filled by resolve_host)
 */
struct URL {
    char user[URL_FIELD_MAX];
    char password[URL_FIELD_MAX];
    char host[URL_FIELD_MAX];
    char path[URL_PATH_MAX];
    char filename[URL_FIELD_MAX];
    char ip[URL_IP_MAX];
};

/* Fills `url` from the string `input`. Returns 0 on success, -1 if invalid
 * (an error message is printed to stderr). Does not touch the network. */
int parse_url(const char *input, struct URL *url);

/* Resolves url->host to an IPv4 address (DNS) and stores it in url->ip.
 * Returns 0 on success, -1 on failure. */
int resolve_host(struct URL *url);

#endif /* URL_H */
