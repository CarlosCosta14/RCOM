/*
 * url.c — parsing of FTP URLs (RFC 1738) and host name resolution (DNS).
 *
 * Accepted syntax:   ftp://[<user>[:<password>]@]<host>/<url-path>
 */
#include "url.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FTP_PREFIX "ftp://"

#define DEFAULT_USER     "anonymous"
#define DEFAULT_PASSWORD "anonymous@"

/*
 * Copies src[0..len) into dst (capacity dst_size), decoding RFC 1738
 * "%XX" escapes (e.g. "%40" -> '@'). Returns 0 on success, -1 if the result
 * does not fit, an escape is malformed, or it decodes to a forbidden byte.
 */
static int copy_decoded(char *dst, size_t dst_size, const char *src, size_t len)
{
    size_t out = 0;

    for (size_t i = 0; i < len; i++) {
        char c = src[i];

        if (c == '%') {
            if (i + 2 >= len ||
                !isxdigit((unsigned char) src[i + 1]) ||
                !isxdigit((unsigned char) src[i + 2]))
                return -1;
            char hex[3] = { src[i + 1], src[i + 2], '\0' };
            c = (char) strtol(hex, NULL, 16);
            i += 2;
            /* '\0' would truncate the string; CR/LF would let the URL inject
             * extra commands into the FTP control connection. */
            if (c == '\0' || c == '\r' || c == '\n')
                return -1;
        }

        if (out + 1 >= dst_size)
            return -1;
        dst[out++] = c;
    }

    dst[out] = '\0';
    return 0;
}

/* Returns a pointer to the last `ch` in [begin, end), or NULL. */
static const char *find_last(const char *begin, const char *end, char ch)
{
    for (const char *p = end; p > begin; p--)
        if (p[-1] == ch)
            return p - 1;
    return NULL;
}

/* A host name may only contain letters, digits, '.' and '-'. */
static int valid_host(const char *begin, size_t len)
{
    if (len == 0)
        return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char) begin[i];
        if (!isalnum(c) && c != '.' && c != '-')
            return 0;
    }
    return 1;
}

int parse_url(const char *input, struct URL *url)
{
    memset(url, 0, sizeof(*url));

    /* 1. Scheme: must start with "ftp://" (case-insensitive, per RFC 1738). */
    size_t prefix_len = strlen(FTP_PREFIX);
    if (strncasecmp(input, FTP_PREFIX, prefix_len) != 0) {
        fprintf(stderr, "Invalid URL: must start with \"%s\"\n", FTP_PREFIX);
        return -1;
    }
    const char *start = input + prefix_len;

    /* 2. The first '/' after the scheme separates "[user:pass@]host" from the
     *    path. Without it there is no file to download. */
    const char *slash = strchr(start, '/');
    if (slash == NULL) {
        fprintf(stderr, "Invalid URL: missing /<url-path>\n");
        return -1;
    }

    /* 3. Credentials: present only if there is an '@' before the path.
     *    We use the LAST '@', so a host is never mistaken for a password. */
    const char *host_start = start;
    const char *at = find_last(start, slash, '@');

    if (at != NULL) {
        const char *colon = memchr(start, ':', (size_t) (at - start));
        const char *user_end = colon ? colon : at;

        if (copy_decoded(url->user, sizeof(url->user), start,
                         (size_t) (user_end - start)) != 0 || url->user[0] == '\0') {
            fprintf(stderr, "Invalid URL: bad or empty user\n");
            return -1;
        }
        if (colon != NULL &&
            copy_decoded(url->password, sizeof(url->password), colon + 1,
                         (size_t) (at - colon - 1)) != 0) {
            fprintf(stderr, "Invalid URL: bad password\n");
            return -1;
        }
        /* "user@host" without ':' -> empty password (server decides). */
        host_start = at + 1;
    } else {
        /* No credentials -> anonymous login (any password is accepted). */
        strcpy(url->user, DEFAULT_USER);
        strcpy(url->password, DEFAULT_PASSWORD);
    }

    /* 4. Host: between the credentials (or "ftp://") and the first '/'. */
    size_t host_len = (size_t) (slash - host_start);
    if (!valid_host(host_start, host_len) || host_len >= sizeof(url->host)) {
        fprintf(stderr, "Invalid URL: bad host name (ports are not supported)\n");
        return -1;
    }
    memcpy(url->host, host_start, host_len);
    url->host[host_len] = '\0';

    /* 5. Path: everything after the '/', sent as-is in "RETR <path>". */
    if (copy_decoded(url->path, sizeof(url->path), slash + 1, strlen(slash + 1)) != 0 ||
        url->path[0] == '\0') {
        fprintf(stderr, "Invalid URL: bad or empty path\n");
        return -1;
    }

    /* 6. Filename: last component of the path, used as the local file name. */
    const char *last_slash = strrchr(url->path, '/');
    const char *name = last_slash ? last_slash + 1 : url->path;
    if (name[0] == '\0' || strcmp(name, ".") == 0 || strcmp(name, "..") == 0 ||
        strlen(name) >= sizeof(url->filename)) {
        fprintf(stderr, "Invalid URL: path must name a file, not a directory\n");
        return -1;
    }
    strcpy(url->filename, name);

    return 0;
}

int resolve_host(struct URL *url)
{
    /* gethostbyname() asks the DNS server configured in /etc/resolv.conf
     * (or reads /etc/hosts) — this is what Exp 5 of Part 2 makes work. */
    struct hostent *h = gethostbyname(url->host);
    if (h == NULL || h->h_addrtype != AF_INET || h->h_addr_list[0] == NULL) {
        fprintf(stderr, "Could not resolve host \"%s\"\n", url->host);
        return -1;
    }

    /* h_addr_list[0] is the first IPv4 address, in network byte order;
     * inet_ntoa() converts it to dotted-decimal text. */
    struct in_addr *addr = (struct in_addr *) h->h_addr_list[0];
    snprintf(url->ip, sizeof(url->ip), "%s", inet_ntoa(*addr));
    return 0;
}
