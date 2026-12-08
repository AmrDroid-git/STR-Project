/*
 * m8_protocol.h - Milestone 8 : protocole et outils communs aux noeuds C
 *
 * Repris du Milestone 7 (messages cle=valeur sur sockets TCP, horloge
 * monotone, journal differe) avec les ajouts du Milestone 8 :
 *   - threads POSIX + mutex + semaphores (pthread.h / semaphore.h)
 *   - envois de messages proteges par un mutex (plusieurs threads
 *     peuvent ecrire sur le meme socket)
 *   - temps logique du scenario : 1 minute logique = M8_MIN_MS ms reelles
 *   - chronologie en memoire (tl_*) affichee APRES la decision
 *   - echeances par niveau de priorite
 *
 * Champs obligatoires de TOUT message : id, type, from, ts (ms).
 *
 * Note : la branche #else (POSIX) ne sert qu'a tester le code sous Linux.
 * Sous Windows / UCRT64 seule la branche Winsock est compilee.
 */
#ifndef M8_PROTOCOL_H
#define M8_PROTOCOL_H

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
  #define M8_SENDFLAGS 0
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
  #define M8_SENDFLAGS MSG_NOSIGNAL
#endif

#include <pthread.h>
#include <semaphore.h>

/* ---- Reseau : tout se passe sur 127.0.0.1 ---- */
#define M8_HOST   "127.0.0.1"
#define M8_PORT_B 5002          /* le noeud B (Python IA) ecoute ici       */
#define M8_PORT_C 5003          /* le noeud C (ordonnanceur) est le hub    */

/* ---- Temps logique du scenario : 10h05 = instant 0, 1 min = 20 ms ----
 * (UI) reglable avec --min-ms. */
static double g_min_ms = 20.0;
#define M8_MIN_MS (g_min_ms)

/* ---- Echeances (ms apres l'evenement) selon le niveau de priorite ---- */
/* (UI) echeances reglables avec --dl 50,100,200 (memes valeurs pour A, B et C) */
static double g_dl[3] = { 50.0, 100.0, 200.0 };
static inline double deadline_ms(int idx) {      /* 0 URGENT, 1 WARNING, 2 NORMAL */
    return g_dl[idx < 0 ? 0 : (idx > 2 ? 2 : idx)];
}

static inline int idx_niveau(const char *niv) {
    if (!strcmp(niv, "URGENT")) return 0;
    if (!strcmp(niv, "WARNING")) return 1;
    return 2;
}

/* Niveau de priorite d'apres le risque (seuils du Milestone 6) */
/* (UI) seuils reglables avec --thr 0.70,0.40 */
static double g_thr_urgent = 0.70, g_thr_warning = 0.40;
static inline const char *niveau_de(double risque) {
    if (risque >= g_thr_urgent) return "URGENT";
    if (risque >= g_thr_warning) return "WARNING";
    return "NORMAL";
}

/* ---- Horloge monotone en ms (meme horloge pour tous les processus) ---- */
static inline double now_ms(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;                   /* initialise par net_init() avant les threads */
    LARGE_INTEGER c;
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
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

/* Attend (precisement) l'instant absolu t (ms). Attente active avec cession
 * du processeur : Sleep() de Windows est trop imprecis (~15 ms). */
static inline void jusqua_ms(double t) {
    while (now_ms() < t) pause_ms(0);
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
    (void)now_ms();                              /* initialise l'horloge avant les threads */
}

static inline void net_cleanup(void) {
#ifdef _WIN32
    WSACleanup();
#endif
}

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
    a.sin_addr.s_addr = inet_addr(M8_HOST);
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

/* Se connecte au port local, en reessayant toutes les 200 ms */
static inline sock_t net_connect_retry(int port, int essais) {
    int i;
    for (i = 0; i < essais; i++) {
        struct sockaddr_in a;
        sock_t s = socket(AF_INET, SOCK_STREAM, 0);
        if (s == SOCK_INVALID) { fprintf(stderr, "socket() a echoue\n"); exit(1); }
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = inet_addr(M8_HOST);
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

/* Attend qu'au moins un socket soit lisible (timeout_ms < 0 : infini). */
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
#define M8_MAXKV 56
#define M8_KLEN  16
#define M8_VLEN  48
#define M8_LINE  2048
#define M8_RBUF  32768

typedef struct {
    int  n;
    char k[M8_MAXKV][M8_KLEN];
    char v[M8_MAXKV][M8_VLEN];
} Message;

static unsigned g_seq = 0;                    /* compteur d'identifiants du noeud */
static unsigned g_envoyes = 0, g_recus = 0;   /* messages applicatifs (sans HELLO / FIN_TEST) */
static pthread_mutex_t g_io = PTHREAD_MUTEX_INITIALIZER;   /* protege g_seq, g_envoyes et l'envoi */

static inline int est_applicatif(const char *type) {
    return strcmp(type, "HELLO") != 0 && strcmp(type, "FIN_TEST") != 0;
}

static inline void msg_set(Message *m, const char *k, const char *v) {
    int i;
    for (i = 0; i < m->n; i++)
        if (strcmp(m->k[i], k) == 0) { snprintf(m->v[i], M8_VLEN, "%s", v); return; }
    if (m->n >= M8_MAXKV) return;
    snprintf(m->k[m->n], M8_KLEN, "%s", k);
    snprintf(m->v[m->n], M8_VLEN, "%s", v);
    m->n++;
}

static inline void msg_setd(Message *m, const char *k, double val, int decimales) {
    char b[M8_VLEN];
    snprintf(b, sizeof b, "%.*f", decimales, val);
    msg_set(m, k, b);
}

static inline void msg_seti(Message *m, const char *k, int val) {
    char b[M8_VLEN];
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

static inline void msg_copier(Message *dst, const Message *src, const char *k) {
    msg_set(dst, k, msg_get(src, k));
}

/* Cree un message avec les champs obligatoires id, type, from, ts */
static inline void msg_init(Message *m, const char *type, const char *from) {
    char id[M8_VLEN];
    unsigned num;
    pthread_mutex_lock(&g_io);
    num = ++g_seq;
    pthread_mutex_unlock(&g_io);
    memset(m, 0, sizeof(*m));
    snprintf(id, sizeof id, "%s%u", from, num);
    msg_set(m, "id", id);
    msg_set(m, "type", type);
    msg_set(m, "from", from);
    msg_set(m, "ts", "0");
}

static inline int send_all(sock_t s, const char *buf, int len) {
    int off = 0;
    while (off < len) {
        int n = (int)send(s, buf + off, len - off, M8_SENDFLAGS);
        if (n <= 0) return -1;
        off += n;
    }
    return 0;
}

/* Horodate (ts) puis envoie le message (thread-safe). Retourne l'instant d'emission (ms). */
static inline double msg_send(sock_t s, Message *m) {
    char line[M8_LINE];
    int i, len = 0;
    double t;
    pthread_mutex_lock(&g_io);
    t = now_ms();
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
    pthread_mutex_unlock(&g_io);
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
            char k[M8_KLEN], v[M8_VLEN];
            int lk = (int)(eq - p), lv = (int)(fin - eq - 1);
            if (lk >= M8_KLEN) lk = M8_KLEN - 1;
            if (lv >= M8_VLEN) lv = M8_VLEN - 1;
            memcpy(k, p, (size_t)lk); k[lk] = 0;
            memcpy(v, eq + 1, (size_t)lv); v[lv] = 0;
            msg_set(m, k, v);
        }
        p = *fin ? fin + 1 : fin;
    }
}

/* ---- Lecture de lignes sur un socket (un seul thread lecteur par socket) ---- */
typedef struct { char buf[M8_RBUF]; int len; } Reader;

static inline int reader_fill(sock_t s, Reader *r) {
    int n;
    if (r->len >= M8_RBUF - 1) r->len = 0;
    n = (int)recv(s, r->buf + r->len, M8_RBUF - r->len - 1, 0);
    if (n > 0) r->len += n;
    return n;
}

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

/* ---- Journal differe (un seul thread : affichage apres le traitement) ---- */
#define M8_LOGMAX 64
static char g_log[M8_LOGMAX][240];
static int  g_nlog = 0;

static inline void log_flush(void) {
    int i;
    for (i = 0; i < g_nlog; i++) printf("%s\n", g_log[i]);
    g_nlog = 0;
}

static inline void log_printf(const char *fmt, ...) {
    va_list ap;
    if (g_nlog >= M8_LOGMAX) log_flush();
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

/* Trace d'un message (si v=1) : t_evt = instant de reception ou d'emission */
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

/* ---- Chronologie en memoire (thread-safe), affichee APRES la decision ---- */
#define TL_MAX 256
typedef struct { double t; char nd; char th[16]; char txt[200]; } TLEntry;
static TLEntry g_tl[TL_MAX];
static int g_ntl = 0;
static pthread_mutex_t g_tl_lock = PTHREAD_MUTEX_INITIALIZER;

static inline void tl_reset(void) {
    pthread_mutex_lock(&g_tl_lock);
    g_ntl = 0;
    pthread_mutex_unlock(&g_tl_lock);
}

static inline void tl_add(double t, char nd, const char *th, const char *fmt, ...) {
    va_list ap;
    pthread_mutex_lock(&g_tl_lock);
    if (g_ntl < TL_MAX) {
        TLEntry *e = &g_tl[g_ntl++];
        e->t = t;
        e->nd = nd;
        snprintf(e->th, sizeof e->th, "%s", th);
        va_start(ap, fmt);
        vsnprintf(e->txt, sizeof e->txt, fmt, ap);
        va_end(ap);
    }
    pthread_mutex_unlock(&g_tl_lock);
}

/* Heure logique : 10h05 a l'instant t0, +1 minute toutes les M8_MIN_MS ms */
static inline void heure_logique(double rel_ms, char *b, size_t n) {
    int m = 5 + (int)(rel_ms / M8_MIN_MS);
    if (m < 0) m = 0;
    snprintf(b, n, "%dh%02d", 10 + m / 60, m % 60);
}

/* Affiche la chronologie triee par instant (t0 = instant de l'evenement initial) */
static inline void tl_print(double t0) {
    int i, j;
    static int ordre[TL_MAX];
    pthread_mutex_lock(&g_tl_lock);
    for (i = 0; i < g_ntl; i++) ordre[i] = i;
    for (i = 1; i < g_ntl; i++) {                       /* tri par insertion (stable) */
        int x = ordre[i];
        j = i - 1;
        while (j >= 0 && g_tl[ordre[j]].t > g_tl[x].t) { ordre[j + 1] = ordre[j]; j--; }
        ordre[j + 1] = x;
    }
    printf("  heure | temps reel    | noeud / thread  | action\n");
    printf("  ------+---------------+-----------------+----------------------------------------------\n");
    for (i = 0; i < g_ntl; i++) {
        TLEntry *e = &g_tl[ordre[i]];
        char h[16], nt[32];
        heure_logique(e->t - t0, h, sizeof h);
        snprintf(nt, sizeof nt, "%c %s", e->nd, e->th);
        printf("  %-5s | %+10.3f ms | %-15s | %s\n", h, e->t - t0, nt, e->txt);
    }
    pthread_mutex_unlock(&g_tl_lock);
}

/* ======================================================================
 *  INTERFACE WEB : options de ligne de commande + evenements JSON
 *  Sans --json, rien de tout cela n'est utilise : la sortie texte est
 *  strictement celle du Milestone 8.
 * ====================================================================== */
static int g_json = 0;

static inline const char *opt_get(int argc, char **argv, const char *name) {
    int i;
    for (i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], name)) return argv[i + 1];
    return NULL;
}

static inline int opt_has(int argc, char **argv, const char *name) {
    int i;
    for (i = 1; i < argc; i++)
        if (!strcmp(argv[i], name)) return 1;
    return 0;
}

static inline double opt_dbl(int argc, char **argv, const char *name, double def, double lo, double hi) {
    const char *s = opt_get(argc, argv, name);
    double v = s ? atof(s) : def;
    if (s == NULL) return def;
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline int opt_int(int argc, char **argv, const char *name, int def, int lo, int hi) {
    const char *s = opt_get(argc, argv, name);
    int v;
    if (s == NULL) return def;
    v = atoi(s);
    return v < lo ? lo : (v > hi ? hi : v);
}

/* "a,b,c" -> out[0..n-1] ; retourne le nombre de valeurs lues */
static inline int opt_list(int argc, char **argv, const char *name, double *out, int n) {
    const char *s = opt_get(argc, argv, name);
    int k = 0;
    while (s && *s && k < n) {
        out[k++] = atof(s);
        s = strchr(s, ',');
        if (s) s++;
    }
    return k;
}

/* Options communes a A, C et D (A et C doivent recevoir les memes --dl / --thr) */
static inline void cfg_commune(int argc, char **argv) {
    double l[3];
    int i;
    g_json = opt_has(argc, argv, "--json");
    g_min_ms = opt_dbl(argc, argv, "--min-ms", 20.0, 1.0, 1000.0);
    if (opt_list(argc, argv, "--dl", l, 3) == 3)
        for (i = 0; i < 3; i++) g_dl[i] = l[i] < 1.0 ? 1.0 : l[i];
    if (opt_list(argc, argv, "--thr", l, 2) == 2) { g_thr_urgent = l[0]; g_thr_warning = l[1]; }
}

/* ---- Petit constructeur JSON (une ligne "@EV {...}" par evenement) ---- */
#define JB_SIZE 24576
typedef struct { char b[JB_SIZE]; int n; } JB;

static inline void jb_init(JB *j) { j->n = 0; j->b[0] = 0; }

static inline void jb_raw(JB *j, const char *fmt, ...) {
    va_list ap;
    int w;
    va_start(ap, fmt);
    w = vsnprintf(j->b + j->n, (size_t)(JB_SIZE - j->n), fmt, ap);
    va_end(ap);
    if (w > 0) j->n = (j->n + w < JB_SIZE - 1) ? j->n + w : JB_SIZE - 1;
}

static inline void jb_str(JB *j, const char *k, const char *v) {
    char e[160];
    int i = 0;
    for (; *v && i < (int)sizeof e - 8; v++) {
        unsigned char c = (unsigned char)*v;
        if (c == '"' || c == '\\') { e[i++] = '\\'; e[i++] = (char)c; }
        else if (c < 32) { e[i++] = ' '; }
        else e[i++] = (char)c;
    }
    e[i] = 0;
    jb_raw(j, ",\"%s\":\"%s\"", k, e);
}

static inline void jb_num(JB *j, const char *k, double v)  { jb_raw(j, ",\"%s\":%.3f", k, v); }
static inline void jb_num4(JB *j, const char *k, double v) { jb_raw(j, ",\"%s\":%.4f", k, v); }
static inline void jb_int(JB *j, const char *k, long v)    { jb_raw(j, ",\"%s\":%ld", k, v); }

static inline void jb_emit(JB *j) {
    printf("@EV {%s}\n", j->b[0] == ',' ? j->b + 1 : j->b);
}

#endif /* M8_PROTOCOL_H */
