/* UpdateKit's proxy code against real proxies, on the host (make proxy-test
 * runs tests/proxy_live.sh, which starts them with pproxy).
 *
 *   proxy_live PROXY URL [tls]
 *
 * PROXY as in https_proxy ("none" direct); URL http://host:port/path. The
 * request goes through the proxy as UpdateKit's does (a tunnel, or a plain
 * request with the whole address), over TLS if "tls" (OpenSSL here, AmiSSL
 * on the Amiga; the certificate not checked). Prints the answer's status
 * line and body. */
#include "updatekit.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <openssl/ssl.h>

static int fd_send(void *io, void *b, int n)
{
    return (int)send(*(int *)io, b, n, 0);
}

static int fd_recv(void *io, void *b, int n)
{
    return (int)recv(*(int *)io, b, n, 0);
}

static int dial(const char *host, int port)
{
    struct addrinfo hints, *ai;
    char ps[8];
    int s;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    sprintf(ps, "%d", port);
    if (getaddrinfo(host, ps, &hints, &ai))
        return -1;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(s, ai->ai_addr, ai->ai_addrlen) < 0) {
        close(s);
        s = -1;
    }
    freeaddrinfo(ai);
    return s;
}

int main(int argc, char **argv)
{
    struct UkProxy px;
    char host[128], path[512], line[2400], req[3000], auth[200], why[120], name[160];
    int tls_url, port, s, use_tls = argc > 3 && !strcmp(argv[3], "tls");
    SSL_CTX *ctx = NULL;
    SSL *ssl = NULL;
    char buf[4096];
    int n;
    if (argc < 3 || !uk_proxy_parse(argv[1], &px) ||
        !uk_split_url(argv[2], &tls_url, host, sizeof(host), &port, path, sizeof(path))) {
        fprintf(stderr, "usage: proxy_live PROXY URL [tls]\n");
        return 2;
    }
    if (!port)
        port = use_tls ? 443 : 80;
    uk_proxy_name(&px, name, sizeof(name));
    s = px.kind ? dial(px.host, px.port) : dial(host, port);
    if (s < 0) {
        printf("no connection (%s)\n", name);
        return 1;
    }
    if (px.kind && !UK_PROXY_FORWARDS(&px, use_tls) &&
        !uk_proxy_tunnel(&px, host, port, fd_send, fd_recv, &s, why, sizeof(why))) {
        printf("tunnel failed (%s): %s\n", name, why);
        return 1;
    }
    if (use_tls) {
        SSL_library_init();
        ctx = SSL_CTX_new(TLS_client_method());
        ssl = SSL_new(ctx);
        SSL_set_fd(ssl, s);
        SSL_set_tlsext_host_name(ssl, host);
        if (SSL_connect(ssl) != 1) {
            printf("TLS failed\n");
            return 1;
        }
    }
    uk_proxy_request_line(&px, use_tls, host, port, path, line, sizeof(line));
    if (UK_PROXY_FORWARDS(&px, use_tls))
        uk_proxy_auth(&px, auth, sizeof(auth));
    else
        auth[0] = 0;
    sprintf(req, "GET %s HTTP/1.1\r\nHost: %s\r\n%sConnection: close\r\n\r\n", line, host, auth);
    if (ssl)
        SSL_write(ssl, req, (int)strlen(req));
    else
        send(s, req, strlen(req), 0);
    while ((n = ssl ? SSL_read(ssl, buf, sizeof(buf) - 1) : (int)recv(s, buf, sizeof(buf) - 1, 0)) > 0)
        fwrite(buf, 1, n, stdout);
    if (ssl) {
        SSL_free(ssl);
        SSL_CTX_free(ctx);
    }
    close(s);
    return 0;
}
