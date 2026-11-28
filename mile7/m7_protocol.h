/*
 * m7_protocol.h - Milestone 7 : protocole et outils communs aux noeuds C
 *
 * Contenu :
 *   - sockets TCP locaux (Winsock2 sous Windows / UCRT64)
 *   - horloge monotone haute precision en ms (QueryPerformanceCounter)
 *   - format de message : une ligne de texte  cle=valeur;cle=valeur;...
 *   - lecture de lignes sur un socket (Reader)
 *   - journal differe (les lignes sont affichees APRES le traitement,
 *     pour ne pas fausser les mesures de latence)
 *
 * Champs obligatoires de TOUT message :
 *   id   : identifiant unique (origine + numero, ex. B3)
 *   type : type d'evenement (RETARD_VOL, RISQUE_IA, ...)
 *   from : noeud emetteur (A, B, C ou D)
 *   ts   : horodatage d'emission en ms (horloge monotone commune)
 * Champs utiles : vol, risque, porte, pax, t0 (instant de l'evenement
 * initial), v (1 = journal detaille), latences...
 *
 * Note : la branche #else (POSIX) ne sert qu'a tester le code sous Linux.
 * Sous Windows / UCRT64 seule la branche Winsock est compilee.
 */
#ifndef M7_PROTOCOL_H
#define M7_PROTOCOL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  typedef SOCKET sock_t;
  #define SOCK_INVALID INVALID_SOCKET
  #define sock_close   closesocket
  #define M7_SENDFLAGS 0
#else
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <sys/select.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <time.h>
  typedef int sock_t;
  #define SOCK_INVALID (-1)
  #define sock_close   close
  #define M7_SENDFLAGS MSG_NOSIGNAL
#endif

/* ---- Reseau : tout se passe sur 127.0.0.1 ---- */
#define M7_HOST   "127.0.0.1"
#define M7_PORT_B 5002          /* le noeud B (Python IA) ecoute ici       */
#define M7_PORT_C 5003          /* le noeud C (ordonnanceur) est le hub    */

/* ---- Horloge monotone en ms (meme horloge pour tous les processus) ---- */
static inline double now_ms(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static int init = 0;
    LARGE_INTEGER c;
    if (!init) { QueryPerformanceFrequency(&freq); init = 1; }
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
#endif
}

/* Simule un calcul de 'ms' millisecondes (attente active, precise) */
static inline void travailler_ms(double ms) {
    double fin = now_ms() + ms;
    while (now_ms() < fin) { }
}

static inline void pause_ms(int ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000);
#endif
}

/* ---- Sockets ---- */
static inline void net_init(void) {
#ifdef _WIN32
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w) != 0) {
        fprintf(stderr, "WSAStartup a echoue\n");
        exit(1);
    }
#endif
}

static inline void net_cleanup(void) {
#ifdef _WIN32
    WSACleanup();
#endif
}

/* TCP_NODELAY : envoie chaque message tout de suite (pas d'attente Nagle) */
static inline void net_nodelay(sock_t s) {
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));
}

static inline sock_t net_listen(int port) {
    struct sockaddr_in a;
    sock_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == SOCK_INVALID) { fprintf(stderr, "socket() a echoue\n"); exit(1); }
#ifndef _WIN32
    { int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one)); }
#endif
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = inet_addr(M7_HOST);
    a.sin_port = htons((unsigned short)port);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 8) != 0) {
        fprintf(stderr, "bind/listen impossible sur le port %d (deja utilise ?)\n", port);
        exit(1);
    }
    return s;
}

static inline sock_t net_accept(sock_t srv) {
    sock_t c = accept(srv, NULL, NULL);
    if (c == SOCK_INVALID) { fprintf(stderr, "accept() a echoue\n"); exit(1); }
    net_nodelay(c);
    return c;
}

/* Se connecte au port local, en reessayant toutes les 200 ms (ordre de
 * lancement des noeuds libre) */
static inline sock_t net_connect_retry(int port, int essais) {
    int i;
    for (i = 0; i < essais; i++) {
        struct sockaddr_in a;
        sock_t s = socket(AF_INET, SOCK_STREAM, 0);
        if (s == SOCK_INVALID) { fprintf(stderr, "socket() a echoue\n"); exit(1); }
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = inet_addr(M7_HOST);
        a.sin_port = htons((unsigned short)port);
        if (connect(s, (struct sockaddr *)&a, sizeof(a)) == 0) {
            net_nodelay(s);
            return s;
        }
        sock_close(s);
        pause_ms(200);
    }
    fprintf(stderr, "connexion impossible au port %d (noeud lance ?)\n", port);
    exit(1);
}

/* Attend qu'au moins un socket soit lisible (timeout_ms < 0 : infini).
 * pret[i] = 1 si socks[i] est lisible. Retourne le nombre de sockets prets. */
static inline int attendre_lisibles(const sock_t *socks, int n, int *pret, double timeout_ms) {
    fd_set fds;
    struct timeval tv, *ptv = NULL;
    int i, r, maxfd = 0;
    FD_ZERO(&fds);
    for (i = 0; i < n; i++) {
        if (socks[i] == SOCK_INVALID) continue;
        FD_SET(socks[i], &fds);
        if ((int)socks[i] > maxfd) maxfd = (int)socks[i];
    }
    if (timeout_ms >= 0) {
        tv.tv_sec  = (long)(timeout_ms / 1000.0);
        tv.tv_usec = (long)((timeout_ms - tv.tv_sec * 1000.0) * 1000.0);
        ptv = &tv;
    }
    r = select(maxfd + 1, &fds, NULL, NULL, ptv);
    for (i = 0; i < n; i++)
        pret[i] = (r > 0 && socks[i] != SOCK_INVALID && FD_ISSET(socks[i], &fds)) ? 1 : 0;
    return r;
}

/* ---- Message : liste de couples cle=valeur ---- */
#define M7_MAXKV 24
#define M7_KLEN  16
#define M7_VLEN  48
#define M7_LINE  1024
#define M7_RBUF  16384

typedef struct {
    int  n;
    char k[M7_MAXKV][M7_KLEN];
    char v[M7_MAXKV][M7_VLEN];
} Message;

static unsigned g_seq = 0;                    /* compteur d'identifiants du noeud */
static unsigned g_envoyes = 0, g_recus = 0;   /* messages applicatifs (sans HELLO / FIN_TEST) */

static inline int est_applicatif(const char *type) {
    return strcmp(type, "HELLO") != 0 && strcmp(type, "FIN_TEST") != 0;
}

static inline void msg_set(Message *m, const char *k, const char *v) {
    int i;
    for (i = 0; i < m->n; i++)
        if (strcmp(m->k[i], k) == 0) { snprintf(m->v[i], M7_VLEN, "%s", v); return; }
    if (m->n >= M7_MAXKV) return;
    snprintf(m->k[m->n], M7_KLEN, "%s", k);
    snprintf(m->v[m->n], M7_VLEN, "%s", v);
    m->n++;
}

static inline void msg_setd(Message *m, const char *k, double val, int decimales) {
    char b[M7_VLEN];
    snprintf(b, sizeof b, "%.*f", decimales, val);
    msg_set(m, k, b);
}

static inline void msg_seti(Message *m, const char *k, int val) {
    char b[M7_VLEN];
    snprintf(b, sizeof b, "%d", val);
    msg_set(m, k, b);
}

static inline const char *msg_get(const Message *m, const char *k) {
    int i;
    for (i = 0; i < m->n; i++)
        if (strcmp(m->k[i], k) == 0) return m->v[i];
    return "";
}

static inline double msg_getd(const Message *m, const char *k) { return atof(msg_get(m, k)); }
static inline int    msg_geti(const Message *m, const char *k) { return atoi(msg_get(m, k)); }

/* Copie un champ d'un message a un autre (ex. t0, v) */
static inline void msg_copier(Message *dst, const Message *src, const char *k) {
    msg_set(dst, k, msg_get(src, k));
}

/* Cree un message avec les champs obligatoires id, type, from, ts */
static inline void msg_init(Message *m, const char *type, const char *from) {
    char id[M7_VLEN];
    memset(m, 0, sizeof(*m));
    snprintf(id, sizeof id, "%s%u", from, ++g_seq);
    msg_set(m, "id", id);
    msg_set(m, "type", type);
    msg_set(m, "from", from);
    msg_set(m, "ts", "0");
}

static inline int send_all(sock_t s, const char *buf, int len) {
    int off = 0;
    while (off < len) {
        int n = (int)send(s, buf + off, len - off, M7_SENDFLAGS);
        if (n <= 0) return -1;
        off += n;
    }
    return 0;
}

/* Horodate (ts) puis envoie le message. Retourne l'instant d'emission (ms). */
static inline double msg_send(sock_t s, Message *m) {
    char line[M7_LINE];
    int i, len = 0;
    double t = now_ms();
    msg_setd(m, "ts", t, 3);
    for (i = 0; i < m->n; i++) {
        int w = snprintf(line + len, sizeof line - (size_t)len - 2, "%s%s=%s",
                         i ? ";" : "", m->k[i], m->v[i]);
        if (w < 0 || len + w >= (int)sizeof line - 2) break;
        len += w;
    }
    line[len++] = '\n';
    if (send_all(s, line, len) != 0)
        fprintf(stderr, "[!] envoi impossible (%s)\n", msg_get(m, "type"));
    if (est_applicatif(msg_get(m, "type"))) g_envoyes++;
    return t;
}

static inline void msg_parse(const char *line, Message *m) {
    const char *p = line;
    m->n = 0;
    while (*p) {
        const char *fin = strchr(p, ';');
        const char *eq;
        if (!fin) fin = p + strlen(p);
        eq = (const char *)memchr(p, '=', (size_t)(fin - p));
        if (eq) {
            char k[M7_KLEN], v[M7_VLEN];
            int lk = (int)(eq - p), lv = (int)(fin - eq - 1);
            if (lk >= M7_KLEN) lk = M7_KLEN - 1;
            if (lv >= M7_VLEN) lv = M7_VLEN - 1;
            memcpy(k, p, (size_t)lk); k[lk] = 0;
            memcpy(v, eq + 1, (size_t)lv); v[lv] = 0;
            msg_set(m, k, v);
        }
        p = *fin ? fin + 1 : fin;
    }
}

/* ---- Lecture de lignes sur un socket ---- */
typedef struct { char buf[M7_RBUF]; int len; } Reader;

/* Lit ce qui est disponible : >0 octets lus, 0 = connexion fermee, <0 = erreur */
static inline int reader_fill(sock_t s, Reader *r) {
    int n;
    if (r->len >= M7_RBUF - 1) r->len = 0;       /* ligne trop longue : on repart a zero */
    n = (int)recv(s, r->buf + r->len, M7_RBUF - r->len - 1, 0);
    if (n > 0) r->len += n;
    return n;
}

/* Extrait le prochain message complet (1) ou retourne 0 s'il n'y en a pas */
static inline int reader_next(Reader *r, Message *m) {
    char *nl = (char *)memchr(r->buf, '\n', (size_t)r->len);
    int used;
    if (!nl) return 0;
    *nl = 0;
    msg_parse(r->buf, m);
    used = (int)(nl - r->buf) + 1;
    memmove(r->buf, r->buf + used, (size_t)(r->len - used));
    r->len -= used;
    if (est_applicatif(msg_get(m, "type"))) g_recus++;
    return 1;
}

/* Latence d'un saut : instant de reception - ts d'emission (ms) */
static inline double lat_depuis(const Message *m, double t_rx) {
    static int avert = 0;
    double l = t_rx - msg_getd(m, "ts");
    if (l < 0) {
        if (!avert) {
            fprintf(stderr, "[!] latence negative : horloges incompatibles entre processus\n");
            avert = 1;
        }
        l = 0;
    }
    return l;
}

/* ---- Niveau de priorite d'apres le risque (seuils du Milestone 6) ---- */
static inline const char *niveau_de(double risque) {
    if (risque >= 0.70) return "URGENT";
    if (risque >= 0.40) return "WARNING";
    return "NORMAL";
}

/* ---- Journal differe ---- */
#define M7_LOGMAX 64
static char g_log[M7_LOGMAX][240];
static int  g_nlog = 0;

static inline void log_flush(void) {
    int i;
    for (i = 0; i < g_nlog; i++) printf("%s\n", g_log[i]);
    g_nlog = 0;
}

static inline void log_printf(const char *fmt, ...) {
    va_list ap;
    if (g_nlog >= M7_LOGMAX) log_flush();
    va_start(ap, fmt);
    vsnprintf(g_log[g_nlog], sizeof g_log[0], fmt, ap);
    va_end(ap);
    g_nlog++;
}

static inline void detail_msg(const Message *m, char *out, size_t n) {
    const char *t = msg_get(m, "type");
    if (!strcmp(t, "RETARD_VOL"))
        snprintf(out, n, "vol=%s retard=%s min pax_corr=%s restant=%s min",
                 msg_get(m, "vol"), msg_get(m, "retard"), msg_get(m, "nb_corr"), msg_get(m, "restant"));
    else if (!strcmp(t, "RISQUE_IA"))
        snprintf(out, n, "vol=%s risque=%.1f %% inference=%s ms",
                 msg_get(m, "vol"), 100.0 * msg_getd(m, "risque"), msg_get(m, "t_inf"));
    else if (!strcmp(t, "DEMANDE_PORTE"))
        snprintf(out, n, "vol=%s niveau=%s", msg_get(m, "vol"), msg_get(m, "niveau"));
    else if (!strcmp(t, "PORTE_ATTRIBUEE"))
        snprintf(out, n, "vol=%s porte=%s", msg_get(m, "vol"), msg_get(m, "porte"));
    else if (!strcmp(t, "PRISE_EN_CHARGE"))
        snprintf(out, n, "vol=%s niveau=%s pax_corr=%s",
                 msg_get(m, "vol"), msg_get(m, "niveau"), msg_get(m, "pax"));
    else if (!strcmp(t, "PAX_CONFIRME"))
        snprintf(out, n, "vol=%s pax=%s statut=%s",
                 msg_get(m, "vol"), msg_get(m, "pax"), msg_get(m, "statut"));
    else if (!strcmp(t, "DECISION_FINALE"))
        snprintf(out, n, "vol=%s niveau=%s risque=%.1f %% porte=%s pax=%s",
                 msg_get(m, "vol"), msg_get(m, "niveau"), 100.0 * msg_getd(m, "risque"),
                 msg_get(m, "porte"), msg_get(m, "pax"));
    else
        out[0] = 0;
}

/* Memorise une ligne de trace d'un message (si v=1).
 * t_evt = instant de reception ou d'emission ; lat < 0 = pas de latence. */
static inline void log_msg(char noeud, const char *sens, const char *autre,
                           const Message *m, double t_evt, double lat) {
    char d[160], l[40];
    if (!msg_geti(m, "v")) return;
    detail_msg(m, d, sizeof d);
    l[0] = 0;
    if (lat >= 0) snprintf(l, sizeof l, " (lat %.3f ms)", lat);
    log_printf("[%+9.3f ms] %c %s %s  %-15s id=%-5s %s%s", t_evt - msg_getd(m, "t0"),
               noeud, sens, autre, msg_get(m, "type"), msg_get(m, "id"), d, l);
}

#endif /* M7_PROTOCOL_H */
