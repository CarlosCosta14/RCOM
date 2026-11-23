/*
 * main.c — orchestrates the download phases and reports which one failed.
 *
 *   PARSE URL -> RESOLVE HOST -> CONNECT -> LOGIN -> (PASSIVE -> RETRIEVE) -> QUIT
 *
 * PASSIVE and RETRIEVE are still to be implemented.
 */
#include <stdio.h>
#include <unistd.h>

#include "ftp.h"
#include "url.h"

/* Prints which phase failed and what reply code was received. */
static void phase_error(const char *phase, const char *expected, int got)
{
    if (got < 0)
        fprintf(stderr, "Error in phase %s: no valid reply from server\n", phase);
    else
        fprintf(stderr, "Error in phase %s: expected %s, got %d\n", phase, expected, got);
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s ftp://[<user>:<password>@]<host>/<url-path>\n", argv[0]);
        return 1;
    }

    struct URL url;
    char reply[FTP_LINE_MAX];
    int code;

    /* --- PARSE URL ------------------------------------------------------- */
    if (parse_url(argv[1], &url) != 0) {
        fprintf(stderr, "Error in phase PARSE URL\n");
        return 1;
    }
    printf("user=%s host=%s path=%s filename=%s\n",
           url.user, url.host, url.path, url.filename);

    /* --- RESOLVE HOST (DNS) ---------------------------------------------- */
    if (resolve_host(&url) != 0) {
        fprintf(stderr, "Error in phase RESOLVE HOST\n");
        return 1;
    }
    printf("ip=%s\n", url.ip);

    /* --- CONNECT: control connection to port 21, wait for "220" ----------- */
    int ctrl = connect_socket(url.ip, FTP_CONTROL_PORT);
    if (ctrl < 0) {
        fprintf(stderr, "Error in phase CONNECT\n");
        return 1;
    }
    code = ftp_read_response(ctrl, reply, sizeof(reply));
    if (code != 220) {
        phase_error("CONNECT", "220", code);
        close(ctrl);
        return 1;
    }

    /* --- LOGIN: USER -> 331 (needs password) or 230 (already logged in) -- */
    code = ftp_command(ctrl, "USER", url.user, reply, sizeof(reply));
    if (code == 331)
        code = ftp_command(ctrl, "PASS", url.password, reply, sizeof(reply));
    if (code != 230) {
        phase_error("LOGIN", "230", code);
        close(ctrl);
        return 1;
    }

    /* --- TODO: PASSIVE (PASV) and RETRIEVE (RETR) ------------------------ */

    /* --- QUIT ------------------------------------------------------------- */
    code = ftp_command(ctrl, "QUIT", NULL, reply, sizeof(reply));
    if (code != 221)
        phase_error("QUIT", "221", code);   /* not fatal: we are leaving anyway */

    close(ctrl);
    return 0;
}
