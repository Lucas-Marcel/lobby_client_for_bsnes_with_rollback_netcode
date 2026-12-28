#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_1V1_MATCHES 64
#define MAX_STUN_QUEUE  128
#define BUF_SIZE        4096

typedef struct {
    char cid[64];
    char ip[32];
    int port;
    int lan_port;
} stun_event_t;

typedef struct {
    int active;
    uint32_t match_id;
    uint32_t p1_ip; /* network byte order, 0 = any */
    uint32_t p2_ip; /* network byte order, 0 = any */
    struct sockaddr_in p1_addr;
    struct sockaddr_in p2_addr;
    int p1_bound;
    int p2_bound;
    uint64_t p1_last_recv_ms;
    uint64_t p2_last_recv_ms;
    uint64_t last_activity_ms;
} match_1v1_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_thread;
static volatile int g_running = 0;
static int g_fd = -1;
static int g_epoll_fd = -1;

static match_1v1_t g_1v1[MAX_1V1_MATCHES];
static stun_event_t g_stun_q[MAX_STUN_QUEUE];
static int g_stun_head = 0;
static int g_stun_tail = 0;

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static int addr_eq(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

static int make_udp_socket(uint16_t port) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    int buf_sz = 4 * 1024 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &buf_sz, sizeof(buf_sz));
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buf_sz, sizeof(buf_sz));

    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void handle_packet(const uint8_t *buf, ssize_t len, const struct sockaddr_in *src, uint64_t t_ms) {
    if (len >= 11 && memcmp(buf, "STUN_PROBE:", 11) == 0) {
        char raw[192];
        size_t rlen = (size_t)(len - 11);
        if (rlen >= sizeof(raw)) rlen = sizeof(raw) - 1;
        memcpy(raw, buf + 11, rlen);
        raw[rlen] = '\0';
        while (rlen > 0 && (raw[rlen - 1] == '\n' || raw[rlen - 1] == '\r' || raw[rlen - 1] == ' ')) {
            raw[--rlen] = '\0';
        }
        char cid[64];
        const char *c1 = strchr(raw, ':');
        size_t clen = c1 ? (size_t)(c1 - raw) : rlen;
        if (clen >= sizeof(cid)) clen = sizeof(cid) - 1;
        memcpy(cid, raw, clen);
        cid[clen] = '\0';

        const char *ts_part = NULL;
        int lan_port = 0;
        if (c1) {
            lan_port = atoi(c1 + 1);
            if (lan_port < 0 || lan_port > 65535) lan_port = 0;
            const char *c2 = strchr(c1 + 1, ':');
            if (c2 && c2[1] != '\0') {
                ts_part = c2 + 1;
            }
        }
        if (ts_part) {
            char pong[96];
            int plen = snprintf(pong, sizeof(pong), "STUN_PONG:%s", ts_part);
            if (plen > 0) {
                sendto(g_fd, pong, (size_t)plen, 0, (const struct sockaddr *)src, sizeof(*src));
            }
        } else {
            sendto(g_fd, "STUN_PONG", 9, 0, (const struct sockaddr *)src, sizeof(*src));
        }

        pthread_mutex_lock(&g_lock);
        int next_tail = (g_stun_tail + 1) % MAX_STUN_QUEUE;
        if (next_tail != g_stun_head) {
            snprintf(g_stun_q[g_stun_tail].cid, sizeof(g_stun_q[g_stun_tail].cid), "%s", cid);
            inet_ntop(AF_INET, &src->sin_addr, g_stun_q[g_stun_tail].ip, sizeof(g_stun_q[g_stun_tail].ip));
            g_stun_q[g_stun_tail].port = ntohs(src->sin_port);
            g_stun_q[g_stun_tail].lan_port = lan_port;
            g_stun_tail = next_tail;
        }
        pthread_mutex_unlock(&g_lock);
        return;
    }

    int is_punch = (len >= 14 && memcmp(buf, "ROLLBACK_PUNCH", 14) == 0)
                || (len >= 11 && memcmp(buf, "RELAY_PUNCH", 11) == 0);

    struct sockaddr_in dst;
    int has_dst = 0;

    pthread_mutex_lock(&g_lock);

    /* 1. Fast-path known endpoint */
    for (int i = 0; i < MAX_1V1_MATCHES; ++i) {
        match_1v1_t *m = &g_1v1[i];
        if (!m->active) continue;
        if (m->p1_bound && addr_eq(src, &m->p1_addr)) {
            m->p1_last_recv_ms = t_ms;
            m->last_activity_ms = t_ms;
            if (!is_punch && m->p2_bound) {
                dst = m->p2_addr;
                has_dst = 1;
            }
            pthread_mutex_unlock(&g_lock);
            if (has_dst) sendto(g_fd, buf, (size_t)len, 0, (const struct sockaddr *)&dst, sizeof(dst));
            return;
        }
        if (m->p2_bound && addr_eq(src, &m->p2_addr)) {
            m->p2_last_recv_ms = t_ms;
            m->last_activity_ms = t_ms;
            if (!is_punch && m->p1_bound) {
                dst = m->p1_addr;
                has_dst = 1;
            }
            pthread_mutex_unlock(&g_lock);
            if (has_dst) sendto(g_fd, buf, (size_t)len, 0, (const struct sockaddr *)&dst, sizeof(dst));
            return;
        }
    }

    /* 2. Bind new/migrated endpoint */
    for (int i = 0; i < MAX_1V1_MATCHES; ++i) {
        match_1v1_t *m = &g_1v1[i];
        if (!m->active) continue;
        int is_p1 = 0, is_p2 = 0;
        if (m->p1_ip != 0 && m->p2_ip != 0 && m->p1_ip != m->p2_ip) {
            if (src->sin_addr.s_addr == m->p1_ip) is_p1 = 1;
            else if (src->sin_addr.s_addr == m->p2_ip) is_p2 = 1;
        } else if (len >= 13 && memcmp(buf, "RELAY_PUNCH:", 12) == 0) {
            if (buf[12] == '1') is_p1 = 1;
            else if (buf[12] == '2') is_p2 = 1;
        } else if (!m->p1_bound && (m->p1_ip == 0 || src->sin_addr.s_addr == m->p1_ip)) {
            is_p1 = 1;
        } else if (!m->p2_bound && (m->p2_ip == 0 || src->sin_addr.s_addr == m->p2_ip)) {
            is_p2 = 1;
        } else if (m->p1_bound && m->p2_bound && (m->p1_ip == 0 || src->sin_addr.s_addr == m->p1_ip)) {
            uint64_t p1_idle = (t_ms >= m->p1_last_recv_ms) ? (t_ms - m->p1_last_recv_ms) : 0;
            uint64_t p2_idle = (t_ms >= m->p2_last_recv_ms) ? (t_ms - m->p2_last_recv_ms) : 0;
            if (p2_idle > p1_idle) is_p2 = 1;
            else is_p1 = 1;
        }

        if (is_p1) {
            m->p1_addr = *src;
            m->p1_bound = 1;
            m->p1_last_recv_ms = t_ms;
            m->last_activity_ms = t_ms;
            if (!is_punch && m->p2_bound) {
                dst = m->p2_addr;
                has_dst = 1;
            }
            pthread_mutex_unlock(&g_lock);
            if (has_dst) sendto(g_fd, buf, (size_t)len, 0, (const struct sockaddr *)&dst, sizeof(dst));
            return;
        }
        if (is_p2) {
            m->p2_addr = *src;
            m->p2_bound = 1;
            m->p2_last_recv_ms = t_ms;
            m->last_activity_ms = t_ms;
            if (!is_punch && m->p1_bound) {
                dst = m->p1_addr;
                has_dst = 1;
            }
            pthread_mutex_unlock(&g_lock);
            if (has_dst) sendto(g_fd, buf, (size_t)len, 0, (const struct sockaddr *)&dst, sizeof(dst));
            return;
        }
    }

    pthread_mutex_unlock(&g_lock);
}

static void *relay_thread_main(void *arg) {
    (void)arg;
    struct epoll_event events[32];
    uint8_t buf[BUF_SIZE];

    while (g_running) {
        int nfds = epoll_wait(g_epoll_fd, events, 32, 200);
        if (nfds < 0) {
            if (errno == EINTR) continue;
            break;
        }
        uint64_t t_ms = now_ms();
        for (int i = 0; i < nfds; ++i) {
            int fd = events[i].data.fd;
            for (;;) {
                struct sockaddr_in src;
                socklen_t slen = sizeof(src);
                ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, (struct sockaddr *)&src, &slen);
                if (n < 0) break;
                handle_packet(buf, n, &src, t_ms);
            }
        }
    }
    return NULL;
}

int relay_start(uint16_t udp_port) {
    if (g_running) return 0;
    memset(g_1v1, 0, sizeof(g_1v1));
    g_stun_head = 0;
    g_stun_tail = 0;

    g_fd = make_udp_socket(udp_port);
    if (g_fd < 0) return -1;

    g_epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (g_epoll_fd < 0) {
        close(g_fd);
        g_fd = -1;
        return -1;
    }

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = g_fd;
    if (epoll_ctl(g_epoll_fd, EPOLL_CTL_ADD, g_fd, &ev) < 0) {
        close(g_epoll_fd);
        close(g_fd);
        g_epoll_fd = -1;
        g_fd = -1;
        return -1;
    }

    g_running = 1;
    if (pthread_create(&g_thread, NULL, relay_thread_main, NULL) != 0) {
        g_running = 0;
        close(g_epoll_fd);
        close(g_fd);
        g_epoll_fd = -1;
        g_fd = -1;
        return -1;
    }
    return 0;
}

void relay_stop(void) {
    if (!g_running) return;
    g_running = 0;
    pthread_join(g_thread, NULL);
    if (g_epoll_fd >= 0) { close(g_epoll_fd); g_epoll_fd = -1; }
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
}

int relay_add_1v1(uint32_t match_id, const char *p1_ip_str, const char *p2_ip_str) {
    uint32_t p1_ip = 0, p2_ip = 0;
    if (p1_ip_str && strcmp(p1_ip_str, "0.0.0.0") != 0) inet_pton(AF_INET, p1_ip_str, &p1_ip);
    if (p2_ip_str && strcmp(p2_ip_str, "0.0.0.0") != 0) inet_pton(AF_INET, p2_ip_str, &p2_ip);

    pthread_mutex_lock(&g_lock);
    int slot = -1;
    for (int i = 0; i < MAX_1V1_MATCHES; ++i) {
        if (g_1v1[i].active && g_1v1[i].match_id == match_id) {
            slot = i;
            break;
        }
        if (!g_1v1[i].active && slot < 0) slot = i;
    }
    if (slot >= 0) {
        memset(&g_1v1[slot], 0, sizeof(match_1v1_t));
        g_1v1[slot].active = 1;
        g_1v1[slot].match_id = match_id;
        g_1v1[slot].p1_ip = p1_ip;
        g_1v1[slot].p2_ip = p2_ip;
        g_1v1[slot].last_activity_ms = now_ms();
    }
    pthread_mutex_unlock(&g_lock);
    return (slot >= 0) ? 0 : -1;
}

void relay_remove_1v1(uint32_t match_id) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_1V1_MATCHES; ++i) {
        if (g_1v1[i].active && g_1v1[i].match_id == match_id) {
            g_1v1[i].active = 0;
        }
    }
    pthread_mutex_unlock(&g_lock);
}

int relay_is_idle(uint32_t match_id, uint32_t max_idle_ms) {
    uint64_t t_ms = now_ms();
    int idle = 1;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_1V1_MATCHES; ++i) {
        if (g_1v1[i].active && g_1v1[i].match_id == match_id) {
            idle = (t_ms >= g_1v1[i].last_activity_ms && (t_ms - g_1v1[i].last_activity_ms) >= (uint64_t)max_idle_ms) ? 1 : 0;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return idle;
}

int relay_pop_stun_event_ex(char *out_cid, int cid_len, char *out_ip, int ip_len, int *out_port, int *out_lan_port) {
    pthread_mutex_lock(&g_lock);
    if (g_stun_head == g_stun_tail) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    stun_event_t ev = g_stun_q[g_stun_head];
    g_stun_head = (g_stun_head + 1) % MAX_STUN_QUEUE;
    pthread_mutex_unlock(&g_lock);

    snprintf(out_cid, (size_t)cid_len, "%s", ev.cid);
    snprintf(out_ip, (size_t)ip_len, "%s", ev.ip);
    if (out_port) *out_port = ev.port;
    if (out_lan_port) *out_lan_port = ev.lan_port;
    return 1;
}

int relay_pop_stun_event(char *out_cid, int cid_len, char *out_ip, int ip_len, int *out_port) {
    return relay_pop_stun_event_ex(out_cid, cid_len, out_ip, ip_len, out_port, NULL);
}
