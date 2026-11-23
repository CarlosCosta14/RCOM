/*
 * main.c — orchestrates the download phases and reports which one failed.
 *
 *   PARSE URL -> RESOLVE HOST -> CONNECT -> LOGIN -> BINARY MODE
 *             -> PASSIVE -> RETRIEVE -> QUIT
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

/* Runs the FTP dialogue over the control connection `ctrl`.
 * Returns 0 on success, 1 on failure (the caller closes `ctrl`). */
static int ftp_download(int ctrl, const struct URL *url)
{
    char reply[FTP_LINE_MAX];
    int code;

    /* --- CONNECT: server greets with "220" ------------------------------- */
    code = ftp_read_response(ctrl, reply, sizeof(reply));
    if (code != 220) {
        phase_error("CONNECT", "220", code);
        return 1;
    }

    /* --- LOGIN: USER -> 331 (needs password) or 230 (already logged in) -- */
    code = ftp_command(ctrl, "USER", url->user, reply, sizeof(reply));
    if (code == 331)
        code = ftp_command(ctrl, "PASS", url->password, reply, sizeof(reply));
    if (code != 230) {
        phase_error("LOGIN", "230", code);
        return 1;
    }

    /* --- BINARY MODE: "TYPE I" (Image) = send the bytes unchanged ------- */
    code = ftp_command(ctrl, "TYPE", "I", reply, sizeof(reply));
    if (code != 200) {
        phase_error("BINARY MODE", "200", code);
        return 1;
    }

    /* --- PASSIVE: ask where to open the data connection ------------------ */
    char data_ip[URL_IP_MAX];
    int data_port;

    code = ftp_command(ctrl, "PASV", NULL, reply, sizeof(reply));
    if (code != 227) {
        phase_error("PASSIVE", "227", code);
        return 1;
    }
    if (parse_pasv(reply, data_ip, sizeof(data_ip), &data_port) != 0) {
        fprintf(stderr, "Error in phase PASSIVE: cannot parse \"%s\"\n", reply);
        return 1;
    }
    printf("Data connection: %s:%d\n", data_ip, data_port);

    int data = connect_socket(data_ip, data_port);
    if (data < 0) {
        fprintf(stderr, "Error in phase PASSIVE: cannot open data connection\n");
        return 1;
    }

    /* --- RETRIEVE: ask for the file, read it from the data connection ---- */
    code = ftp_command(ctrl, "RETR", url->path, reply, sizeof(reply));
    if (code != 150 && code != 125) {   /* 1xx = "OK, transfer starting" */
        phase_error("RETRIEVE", "150", code);
        close(data);
        return 1;
    }

    long long bytes = ftp_receive_file(data, url->filename);
    close(data);
    if (bytes < 0) {
        fprintf(stderr, "Error in phase RETRIEVE: transfer failed\n");
        return 1;
    }

    /* Only after the data connection is closed does the server confirm. */
    code = ftp_read_response(ctrl, reply, sizeof(reply));
    if (code != 226 && code != 250) {
        phase_error("RETRIEVE", "226", code);
        remove(url->filename);   /* server says the transfer did not finish */
        return 1;
    }
    printf("Downloaded %lld bytes to \"%s\"\n", bytes, url->filename);

    /* --- QUIT ------------------------------------------------------------- */
    code = ftp_command(ctrl, "QUIT", NULL, reply, sizeof(reply));
    if (code != 221)
        phase_error("QUIT", "221", code);   /* not fatal: the file is already saved */

    return 0;
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s ftp://[<user>:<password>@]<host>/<url-path>\n", argv[0]);
        return 1;
    }

    struct URL url;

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

    /* --- CONNECT: control connection to port 21 -------------------------- */
    int ctrl = connect_socket(url.ip, FTP_CONTROL_PORT);
    if (ctrl < 0) {
        fprintf(stderr, "Error in phase CONNECT\n");
        return 1;
    }

    int result = ftp_download(ctrl, &url);
    close(ctrl);
    return result;
}
