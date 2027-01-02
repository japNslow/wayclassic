#ifndef WC_DNS_H
#define WC_DNS_H

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/time.h>

static int wc_is_local_or_ip(const char *host) {
    struct in_addr v4;
    struct in6_addr v6;
    if (!host || !host[0]) return 1;
    if (!strcasecmp(host, "localhost") || !strcasecmp(host, "ip6-localhost")) return 1;
    if (inet_pton(AF_INET, host, &v4) == 1) return 1;
    if (inet_pton(AF_INET6, host, &v6) == 1) return 1;
    return 0;
}

static uint16_t wc_parse_port(const char *service) {
    if (!service || !service[0]) return 0;
    char *end = NULL;
    long p = strtol(service, &end, 10);
    if (end && *end == '\0' && p >= 0 && p <= 65535) return htons((uint16_t)p);
    if (!strcmp(service, "http")) return htons(80);
    if (!strcmp(service, "https")) return htons(443);
    if (!strcmp(service, "domain")) return htons(53);
    return 0;
}

/* Query host net.sock: returns 1 on OK (buf has IPs), 0 on NXDOMAIN/OFFLINE, -1 if proxy absent. */
static int wc_net_resolve(const char *host, int family, char *buf, size_t bufsz) {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, "/dev/wc_run/net.sock", sizeof(sa.sun_path) - 1);
    struct timeval tv = { .tv_sec = 4, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(fd); return -1; }
    char req[320];
    int n = snprintf(req, sizeof(req), "RESOLVE %s %d\n", host, family);
    if (n <= 0 || (size_t)n >= sizeof(req) || send(fd, req, (size_t)n, MSG_NOSIGNAL) != n) {
        close(fd);
        return -1;
    }
    size_t got = 0;
    while (got + 1 < bufsz) {
        ssize_t r = recv(fd, buf + got, bufsz - 1 - got, 0);
        if (r <= 0) break;
        got += (size_t)r;
        if (memchr(buf, '\n', got)) break;
    }
    close(fd);
    buf[got] = '\0';
    if (strncmp(buf, "OK ", 3) == 0) return 1;
    return 0;
}

static int wc_build_addrinfo(const char *node, const char *service, const struct addrinfo *hints,
                             const char *ips, struct addrinfo **res) {
    uint16_t port = wc_parse_port(service);
    int stype = (hints && hints->ai_socktype) ? hints->ai_socktype : SOCK_STREAM;
    int proto = (hints && hints->ai_protocol) ? hints->ai_protocol : (stype == SOCK_DGRAM ? IPPROTO_UDP : IPPROTO_TCP);
    int want_canon = hints && (hints->ai_flags & AI_CANONNAME);
    struct addrinfo *head = NULL, *tail = NULL;
    char copy[512];
    strncpy(copy, ips, sizeof(copy) - 1); copy[sizeof(copy) - 1] = '\0';
    char *save = NULL;
    for (char *tok = strtok_r(copy, " \r\n", &save); tok; tok = strtok_r(NULL, " \r\n", &save)) {
        struct in_addr v4; struct in6_addr v6;
        int fam = 0; socklen_t alen = 0;
        if (inet_pton(AF_INET, tok, &v4) == 1) { fam = AF_INET; alen = sizeof(struct sockaddr_in); }
        else if (inet_pton(AF_INET6, tok, &v6) == 1) { fam = AF_INET6; alen = sizeof(struct sockaddr_in6); }
        else continue;
        struct addrinfo *ai = (struct addrinfo *)calloc(1, sizeof(*ai));
        struct sockaddr *sa = (struct sockaddr *)calloc(1, alen);
        if (!ai || !sa) { free(ai); free(sa); continue; }
        if (fam == AF_INET) {
            struct sockaddr_in *s4 = (struct sockaddr_in *)sa;
            s4->sin_family = AF_INET; s4->sin_port = port; s4->sin_addr = v4;
        } else {
            struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)sa;
            s6->sin6_family = AF_INET6; s6->sin6_port = port; s6->sin6_addr = v6;
        }
        ai->ai_family = fam; ai->ai_socktype = stype; ai->ai_protocol = proto;
        ai->ai_addrlen = alen; ai->ai_addr = sa;
        if (want_canon && !head) ai->ai_canonname = strdup(node);
        if (!head) head = tail = ai; else { tail->ai_next = ai; tail = ai; }
    }
    if (!head) return EAI_NONAME;
    *res = head;
    return 0;
}

int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res) {
    static int (*real_fn)(const char *, const char *, const struct addrinfo *, struct addrinfo **) = NULL;
    if (!real_fn) real_fn = dlsym(RTLD_NEXT, "getaddrinfo");
    if (!node || !res || (hints && (hints->ai_flags & AI_NUMERICHOST)) || wc_is_local_or_ip(node)) {
        return real_fn ? real_fn(node, service, hints, res) : EAI_FAIL;
    }
    char buf[512];
    int fam = hints ? hints->ai_family : AF_UNSPEC;
    int r = wc_net_resolve(node, fam, buf, sizeof(buf));
    if (r < 0) return real_fn ? real_fn(node, service, hints, res) : EAI_FAIL;
    if (r == 0) return EAI_NONAME;
    return wc_build_addrinfo(node, service, hints, buf + 3, res);
}

int android_getaddrinfoforiface(const char *node, const char *service, const struct addrinfo *hints,
                                struct addrinfo **res, const char *iface, int mark) {
    (void)iface; (void)mark;
    return getaddrinfo(node, service, hints, res);
}

struct hostent *gethostbyname2(const char *name, int af) {
    static struct hostent *(*real_fn)(const char *, int) = NULL;
    static __thread struct hostent he;
    static __thread char hname[256];
    static __thread char addr_buf[16];
    static __thread char *addr_list[2];
    static __thread char *alias_list[1];
    if (!real_fn) real_fn = dlsym(RTLD_NEXT, "gethostbyname2");
    if (!name || wc_is_local_or_ip(name)) return real_fn ? real_fn(name, af) : NULL;
    char buf[512];
    int r = wc_net_resolve(name, af, buf, sizeof(buf));
    if (r < 0) return real_fn ? real_fn(name, af) : NULL;
    if (r == 0) { h_errno = HOST_NOT_FOUND; return NULL; }
    char *save = NULL, *tok = strtok_r(buf + 3, " \r\n", &save);
    if (!tok) { h_errno = HOST_NOT_FOUND; return NULL; }
    int out_af = (af == AF_INET6) ? AF_INET6 : AF_INET;
    int len = (out_af == AF_INET6) ? 16 : 4;
    if (inet_pton(out_af, tok, addr_buf) != 1) { h_errno = HOST_NOT_FOUND; return NULL; }
    strncpy(hname, name, sizeof(hname) - 1); hname[sizeof(hname) - 1] = '\0';
    alias_list[0] = NULL; addr_list[0] = addr_buf; addr_list[1] = NULL;
    he.h_name = hname; he.h_aliases = alias_list; he.h_addrtype = out_af;
    he.h_length = len; he.h_addr_list = addr_list;
    return &he;
}
struct hostent *gethostbyname(const char *name) { return gethostbyname2(name, AF_INET); }

/* Redirect guest loopback port 80 -> 18080 and 443 -> 18443 to unprivileged host
 * local HTTP/HTTPS servers (nostalgia-apps) without root or APK patching. */
static uint16_t wc_loopback_redir_port(uint16_t net_port) {
    uint16_t hp = ntohs(net_port);
    if (hp == 80) {
        const char *e = getenv("WAYCLASSIC_HTTP_PORT");
        int p = (e && *e) ? atoi(e) : 18080;
        return (p > 0 && p <= 65535) ? htons((uint16_t)p) : 0;
    }
    if (hp == 443) {
        const char *e = getenv("WAYCLASSIC_HTTPS_PORT");
        int p = (e && *e) ? atoi(e) : 18443;
        return (p > 0 && p <= 65535) ? htons((uint16_t)p) : 0;
    }
    return 0;
}

int connect(int fd, const struct sockaddr *addr, socklen_t len) {
    struct sockaddr_in redir4;
    struct sockaddr_in6 redir6;
    if (addr) {
        if (addr->sa_family == AF_INET && len >= (socklen_t)sizeof(struct sockaddr_in)) {
            const struct sockaddr_in *s4 = (const struct sockaddr_in *)addr;
            uint16_t np = (s4->sin_addr.s_addr == htonl(INADDR_LOOPBACK)) ? wc_loopback_redir_port(s4->sin_port) : 0;
            if (np) {
                redir4 = *s4;
                redir4.sin_port = np;
                addr = (const struct sockaddr *)&redir4;
            }
        } else if (addr->sa_family == AF_INET6 && len >= (socklen_t)sizeof(struct sockaddr_in6)) {
            static const uint8_t v4loop[16] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff,127,0,0,1};
            static const uint8_t v6loop[16] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
            const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)addr;
            uint16_t np = (!memcmp(&s6->sin6_addr, v4loop, 16) || !memcmp(&s6->sin6_addr, v6loop, 16))
                ? wc_loopback_redir_port(s6->sin6_port) : 0;
            if (np) {
                redir6 = *s6;
                redir6.sin6_port = np;
                addr = (const struct sockaddr *)&redir6;
            }
        }
    }
    return (int)syscall(SYS_connect, fd, addr, len);
}
#endif
