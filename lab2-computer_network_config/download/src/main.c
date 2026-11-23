/*
 * main.c — orchestrates the download phases and reports which one failed.
 *
 * For now only the URL phases exist; the FTP phases (connect, login,
 * passive mode, retrieve, quit) will be added with ftp.c.
 */
#include <stdio.h>

#include "url.h"

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s ftp://[<user>:<password>@]<host>/<url-path>\n", argv[0]);
        return 1;
    }

    struct URL url;

    if (parse_url(argv[1], &url) != 0) {
        fprintf(stderr, "Error in phase: PARSE URL\n");
        return 1;
    }

    printf("user     : %s\n", url.user);
    printf("password : %s\n", url.password);
    printf("host     : %s\n", url.host);
    printf("path     : %s\n", url.path);
    printf("filename : %s\n", url.filename);

    if (resolve_host(&url) != 0) {
        fprintf(stderr, "Error in phase: RESOLVE HOST\n");
        return 1;
    }

    printf("ip       : %s\n", url.ip);
    return 0;
}
