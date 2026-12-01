/*
 * Minimal stand-in for libproxy.so.1, used only in the portable bundle.
 *
 * Qt Network links libproxy to discover the system proxy. The real library
 * pulls in curl (a Debian-specific GnuTLS build), a JavaScript engine for PAC
 * files, GLib backends and more, none of which can be relied on across distros.
 * This stub implements the three functions Qt calls and honours the standard
 * environment variables (https_proxy, http_proxy, all_proxy, no_proxy);
 * otherwise connections are direct. PAC / auto-configuration isn't supported.
 *
 * Built by tools/make_portable.sh with packaging/portable/libproxy_stub.map so
 * the symbols carry libproxy's LIBPROXY_0.4.16 version, which Qt requires.
 */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { int unused; } pxProxyFactory;

pxProxyFactory *px_proxy_factory_new(void) { return calloc(1, sizeof(pxProxyFactory)); }
void px_proxy_factory_free(pxProxyFactory *self) { free(self); }

void px_proxy_factory_free_proxies(char **proxies) {
    if (!proxies) return;
    for (char **p = proxies; *p; ++p) free(*p);
    free(proxies);
}

static const char *env2(const char *lower, const char *upper) {
    const char *v = getenv(lower);
    if (!v || !*v) v = getenv(upper);
    return (v && *v) ? v : NULL;
}

/* Copies the host part of "scheme://[user@]host[:port]/..." into out. */
static void host_of(const char *url, char *out, size_t n) {
    const char *s = strstr(url, "://");
    s = s ? s + 3 : url;
    const char *at = strchr(s, '@');
    const char *slash = strchr(s, '/');
    if (at && (!slash || at < slash)) s = at + 1;
    size_t i = 0;
    while (s[i] && s[i] != '/' && s[i] != ':' && i + 1 < n) { out[i] = (char)tolower((unsigned char)s[i]); ++i; }
    out[i] = 0;
}

/* no_proxy: comma-separated host suffixes, or "*". */
static int bypass(const char *host) {
    const char *np = env2("no_proxy", "NO_PROXY");
    if (!np) return 0;
    char buf[1024];
    strncpy(buf, np, sizeof buf - 1);
    buf[sizeof buf - 1] = 0;
    for (char *tok = strtok(buf, ", "); tok; tok = strtok(NULL, ", ")) {
        if (strcmp(tok, "*") == 0) return 1;
        while (*tok == '.') ++tok;
        size_t hl = strlen(host), tl = strlen(tok);
        if (tl && hl >= tl && strcasecmp(host + hl - tl, tok) == 0 &&
            (hl == tl || host[hl - tl - 1] == '.'))
            return 1;
    }
    return 0;
}

char **px_proxy_factory_get_proxies(pxProxyFactory *self, const char *url) {
    (void)self;
    char **out = calloc(2, sizeof(char *));
    if (!out) return NULL;
    const char *proxy = NULL;
    char host[256] = "";
    if (url) host_of(url, host, sizeof host);
    if (url && !bypass(host)) {
        if (strncasecmp(url, "https:", 6) == 0) proxy = env2("https_proxy", "HTTPS_PROXY");
        else if (strncasecmp(url, "http:", 5) == 0) proxy = env2("http_proxy", "HTTP_PROXY");
        if (!proxy) proxy = env2("all_proxy", "ALL_PROXY");
    }
    if (!proxy) {
        out[0] = strdup("direct://");
    } else if (strstr(proxy, "://")) {
        out[0] = strdup(proxy);
    } else { /* "host:port" without a scheme */
        size_t n = strlen(proxy) + 8;
        out[0] = malloc(n);
        if (out[0]) { strcpy(out[0], "http://"); strcat(out[0], proxy); }
    }
    return out;
}
