/**      (C)2000-2021 FEUP
 *       Adaptado: cliente FTP "download" - RCOM Lab 2, Parte 1
 *
 * Uso: ./download ftp://[<user>:<password>@]<host>/<url-path>
 * Descarrega um ficheiro por FTP em modo passivo.
 * Em caso de erro diz a fase em que falhou.
 */

#include <stdio.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <ctype.h>
#include <netdb.h>

#define SERVER_PORT 21
#define BUF_SIZE 1024

/* envia um comando (esconde a password) */
int send_command(int sockfd, const char *cmd) {
    if (strncmp(cmd, "PASS ", 5) == 0)
        printf(">> PASS ****\n");
    else
        printf(">> %s", cmd);

    if (write(sockfd, cmd, strlen(cmd)) < 0) {
        perror("write()");
        return -1;
    }
    return 0;
}

/* lê uma resposta e devolve o código (ex: 230), -1 se a ligação fechar */
int read_response(FILE *fp, char *line, size_t size) {
    char code[4] = "";

    while (fgets(line, size, fp) != NULL) {
        printf("%s", line);

        if (code[0] == '\0' && isdigit(line[0]) && isdigit(line[1]) && isdigit(line[2]))
            memcpy(code, line, 3);

        /* a resposta acaba em "código " (com espaço) */
        if (code[0] != '\0' && strncmp(line, code, 3) == 0 && line[3] == ' ')
            return atoi(line);
    }

    printf("Servidor fechou a ligação\n");
    return -1;
}

/* abre uma ligação TCP a ip:port, devolve o socket ou -1 */
int connect_to(const char *ip, int port) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(ip);
    addr.sin_port = htons(port);

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket()");
        return -1;
    }
    if (connect(fd, (struct sockaddr *) &addr, sizeof(addr)) < 0) {
        perror("connect()");
        close(fd);
        return -1;
    }
    return fd;
}

struct url {char user[256], pass[256], host[256], path[512], filename[512];};

/* separa o URL em user, pass, host, path e nome do ficheiro */
int parse_url(const char *s, struct url *u) {
    if (strncmp(s, "ftp://", 6) != 0) return -1;
    s += 6;

    const char *slash = strchr(s, '/');
    if (slash == NULL) return -1;

    const char *at = NULL;
    for (const char *p = s; p < slash; p++)
        if (*p == '@') at = p;

    if (at != NULL) {   /* tem user:pass */
        const char *colon = memchr(s, ':', at - s);
        if (colon == NULL) return -1;
        snprintf(u->user, sizeof(u->user), "%.*s", (int)(colon - s), s);
        snprintf(u->pass, sizeof(u->pass), "%.*s", (int)(at - colon - 1), colon + 1);
        s = at + 1;
    } else {   /* login anónimo */
        strcpy(u->user, "anonymous");
        strcpy(u->pass, "anonymous@");
    }

    snprintf(u->host, sizeof(u->host), "%.*s", (int)(slash - s), s);
    snprintf(u->path, sizeof(u->path), "%s", slash + 1);
    if (u->host[0] == '\0' || u->path[0] == '\0') return -1;

    const char *last = strrchr(u->path, '/');
    snprintf(u->filename, sizeof(u->filename), "%s", last ? last + 1 : u->path);
    if (u->filename[0] == '\0') return -1;   /* é uma pasta */
    return 0;
}

int main(int argc, char **argv) {
    int sockfd;
    char buf[BUF_SIZE];
    char cmd[BUF_SIZE];
    int code;

    /* Fase 0: URL */
    if (argc != 2) {
        fprintf(stderr, "Uso: %s ftp://[<user>:<password>@]<host>/<url-path>\n", argv[0]);
        exit(-1);
    }
    struct url u;
    if (parse_url(argv[1], &u) < 0) {
        fprintf(stderr, "Falhou na fase: URL inválido\n");
        exit(-1);
    }
    printf("user=%s host=%s path=%s file=%s\n", u.user, u.host, u.path, u.filename);

    /* Fase 0.5: DNS */
    struct hostent *h = gethostbyname(u.host);
    if (h == NULL) {
        herror("gethostbyname()");
        fprintf(stderr, "Falhou na fase: DNS\n");
        exit(-1);
    }
    char *ip = inet_ntoa(*((struct in_addr *) h->h_addr));
    printf("Host %s -> IP %s\n", u.host, ip);

    /* ligação de controlo (porta 21) */
    if ((sockfd = connect_to(ip, SERVER_PORT)) < 0) {
        fprintf(stderr, "Falhou na fase: ligação de controlo\n");
        exit(-1);
    }

    FILE *ctrl = fdopen(sockfd, "r");
    if (ctrl == NULL) {
        perror("fdopen()");
        exit(-1);
    }

    /* Fase 1: boas-vindas (220) */
    if ((code = read_response(ctrl, buf, sizeof(buf))) != 220) {
        fprintf(stderr, "Falhou na fase: ligação (código %d)\n", code);
        exit(-1);
    }

    /* Fase 2: login */
    snprintf(cmd, sizeof(cmd), "USER %s\r\n", u.user);
    if (send_command(sockfd, cmd) < 0) {
        fprintf(stderr, "Falhou na fase: USER\n");
        exit(-1);
    }
    code = read_response(ctrl, buf, sizeof(buf));

    if (code == 331) {
        snprintf(cmd, sizeof(cmd), "PASS %s\r\n", u.pass);
        if (send_command(sockfd, cmd) < 0 ||
            (code = read_response(ctrl, buf, sizeof(buf))) != 230) {
            fprintf(stderr, "Falhou na fase: PASS (credenciais erradas? código %d)\n", code);
            exit(-1);
        }
    } else if (code != 230) {
        fprintf(stderr, "Falhou na fase: USER (código %d)\n", code);
        exit(-1);
    }

    printf("Login feito com sucesso!\n");

    /* Fase 3: modo binário */
    if (send_command(sockfd, "TYPE I\r\n") < 0 ||
        read_response(ctrl, buf, sizeof(buf)) != 200) {
        fprintf(stderr, "Falhou na fase: TYPE I\n");
        exit(-1);
    }

    /* Fase 4: modo passivo, resposta 227 (h1,h2,h3,h4,p1,p2) */
    if (send_command(sockfd, "PASV\r\n") < 0 ||
        read_response(ctrl, buf, sizeof(buf)) != 227) {
        fprintf(stderr, "Falhou na fase: PASV\n");
        exit(-1);
    }

    int h1, h2, h3, h4, p1, p2;
    char *p = strchr(buf, '(');
    if (p == NULL ||
        sscanf(p, "(%d,%d,%d,%d,%d,%d)", &h1, &h2, &h3, &h4, &p1, &p2) != 6 ||
        p1 < 0 || p1 > 255 || p2 < 0 || p2 > 255) {
        fprintf(stderr, "Falhou na fase: PASV (resposta mal formada)\n");
        exit(-1);
    }
    char data_ip[32];
    snprintf(data_ip, sizeof(data_ip), "%d.%d.%d.%d", h1, h2, h3, h4);
    int data_port = p1 * 256 + p2;
    printf("Ligação de dados: %s:%d\n", data_ip, data_port);

    /* Fase 5: ligação de dados */
    int datafd = connect_to(data_ip, data_port);
    if (datafd < 0) {
        fprintf(stderr, "Falhou na fase: ligação de dados\n");
        exit(-1);
    }

    /* Fase 6: pedir o ficheiro */
    snprintf(cmd, sizeof(cmd), "RETR %s\r\n", u.path);
    if (send_command(sockfd, cmd) < 0) {
        fprintf(stderr, "Falhou na fase: RETR\n");
        exit(-1);
    }
    code = read_response(ctrl, buf, sizeof(buf));
    if (code != 150 && code != 125) {
        fprintf(stderr, "Falhou na fase: RETR (ficheiro inexistente ou sem permissão? código %d)\n", code);
        exit(-1);
    }

    /* Fase 7: receber o ficheiro */
    FILE *out = fopen(u.filename, "wb");
    if (out == NULL) {
        perror("fopen()");
        fprintf(stderr, "Falhou na fase: criar ficheiro local\n");
        exit(-1);
    }

    char data[4096];
    ssize_t n;
    long total = 0;
    while ((n = read(datafd, data, sizeof(data))) > 0) {
        if (fwrite(data, 1, n, out) != (size_t) n) {
            perror("fwrite()");
            fclose(out);
            remove(u.filename);
            fprintf(stderr, "Falhou na fase: escrever ficheiro local\n");
            exit(-1);
        }
        total += n;
    }
    if (n < 0) {
        perror("read()");
        fclose(out);
        remove(u.filename);
        fprintf(stderr, "Falhou na fase: receber dados\n");
        exit(-1);
    }
    fclose(out);
    close(datafd);
    printf("Recebidos %ld bytes -> %s\n", total, u.filename);

    /* Fase 8: fim da transferência (226) */
    code = read_response(ctrl, buf, sizeof(buf));
    if (code != 226 && code != 250) {
        remove(u.filename);
        fprintf(stderr, "Falhou na fase: fim da transferência (código %d)\n", code);
        exit(-1);
    }

    /* Fase 9: sair */
    send_command(sockfd, "QUIT\r\n");
    read_response(ctrl, buf, sizeof(buf));

    if (fclose(ctrl) != 0) {
        perror("fclose()");
        exit(-1);
    }
    printf("Download concluído com sucesso!\n");
    return 0;
}
