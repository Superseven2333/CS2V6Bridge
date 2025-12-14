#define _WIN32_WINNT 0x0600  // Windows Vista or later
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>  // <-- 新增这一行

#pragma comment(lib, "ws2_32.lib")

#define BUF_SIZE 65536
#define TIMEOUT_SEC 5.0
#define MAX_SESSIONS 1024

typedef struct {
    struct in6_addr addr;
    unsigned short port;
} client_key_t;

typedef struct {
    SOCKET game_sock;
    client_key_t key;
    double last_active;
    int active;
} session_t;

static session_t sessions[MAX_SESSIONS];
static int session_count = 0;

// Helper: convert IPv6 address to string
// 手动将 struct in6_addr 转为 IPv6 字符串（支持 :: 压缩）
static const char* ipv6_to_str(const struct in6_addr *addr, char *buf, size_t buflen) {
    if (!addr || !buf || buflen < 40) return NULL;

    uint16_t words[8];
    for (int i = 0; i < 8; i++) {
        words[i] = (ntohs(*(uint16_t*)&addr->s6_addr[2 * i]));
    }

    // 查找最长的连续零段（用于 :: 压缩）
    int best_start = -1, best_len = 0;
    int cur_start = -1, cur_len = 0;

    for (int i = 0; i < 8; i++) {
        if (words[i] == 0) {
            if (cur_start == -1) cur_start = i;
            cur_len++;
        } else {
            if (cur_len > best_len) {
                best_len = cur_len;
                best_start = cur_start;
            }
            cur_start = -1;
            cur_len = 0;
        }
    }
    if (cur_len > best_len) {
        best_len = cur_len;
        best_start = cur_start;
    }

    // 至少压缩两个零段
    if (best_len < 2) {
        best_start = -1;
    }

    char *p = buf;
    char *end = buf + buflen - 1;
    int i = 0;

    while (i < 8) {
        if (i == best_start) {
            if (i == 0) *p++ = ':';
            *p++ = ':';
            i += best_len;
            continue;
        }

        if (i > 0) *p++ = ':';
        p += snprintf(p, end - p, "%x", words[i]);
        if (p >= end) break;
        i++;
    }

    *p = '\0';
    return buf;
}
int key_equal(const client_key_t *a, const client_key_t *b) {
    return (a->port == b->port) &&
           (memcmp(&a->addr, &b->addr, sizeof(struct in6_addr)) == 0);
}

session_t* find_session_by_key(const client_key_t *key) {
    for (int i = 0; i < session_count; i++) {
        if (sessions[i].active && key_equal(&sessions[i].key, key)) {
            return &sessions[i];
        }
    }
    return NULL;
}

session_t* create_session(const client_key_t *key) {
    if (session_count >= MAX_SESSIONS) return NULL;

    SOCKET game_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (game_sock == INVALID_SOCKET) {
        return NULL;
    }

    int buf_size = 8 * 1024 * 1024;
    setsockopt(game_sock, SOL_SOCKET, SO_RCVBUF, (char*)&buf_size, sizeof(buf_size));
    setsockopt(game_sock, SOL_SOCKET, SO_SNDBUF, (char*)&buf_size, sizeof(buf_size));

    struct sockaddr_in bind_addr = {0};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind_addr.sin_port = 0;

    if (bind(game_sock, (struct sockaddr*)&bind_addr, sizeof(bind_addr)) == SOCKET_ERROR) {
        closesocket(game_sock);
        return NULL;
    }

    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (!sessions[i].active) {
            sessions[i].game_sock = game_sock;
            sessions[i].key = *key;
            sessions[i].active = 1;
            session_count++;
            return &sessions[i];
        }
    }

    closesocket(game_sock);
    return NULL;
}

void remove_session(session_t *sess) {
    if (!sess || !sess->active) return;
    closesocket(sess->game_sock);
    sess->active = 0;
    session_count--;
}

double get_current_time() {
    return (double)clock() / CLOCKS_PER_SEC;
}

int main() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "WSAStartup failed\n");
        return 1;
    }

    char cs2PortStr[16];
    int cs2Port, externalPort;

    printf("CS2 server port: ");
    scanf("%15s", cs2PortStr);
    cs2Port = atoi(cs2PortStr);
    printf("Proxy listen port: ");
    scanf("%d", &externalPort);

    SOCKET ext_sock = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (ext_sock == INVALID_SOCKET) {
        fprintf(stderr, "Failed to create IPv6 socket\n");
        WSACleanup();
        return 1;
    }

    int buf_size = 8 * 1024 * 1024;
    setsockopt(ext_sock, SOL_SOCKET, SO_RCVBUF, (char*)&buf_size, sizeof(buf_size));
    setsockopt(ext_sock, SOL_SOCKET, SO_SNDBUF, (char*)&buf_size, sizeof(buf_size));

    struct sockaddr_in6 bind_addr = {0};
    bind_addr.sin6_family = AF_INET6;
    bind_addr.sin6_addr = in6addr_any;
    bind_addr.sin6_port = htons(externalPort);

    if (bind(ext_sock, (struct sockaddr*)&bind_addr, sizeof(bind_addr)) == SOCKET_ERROR) {
        fprintf(stderr, "Bind failed\n");
        closesocket(ext_sock);
        WSACleanup();
        return 1;
    }

    memset(sessions, 0, sizeof(sessions));
    session_count = 0;

    printf("[+] CS2 proxy started: [::]:%d -> 127.0.0.1:%d\n", externalPort, cs2Port);
    printf("Make sure CS2 server is running on 127.0.0.1:%d\n", cs2Port);

    fd_set readfds;
    char buffer[BUF_SIZE];

    while (1) {
        FD_ZERO(&readfds);
        FD_SET(ext_sock, &readfds);
        SOCKET max_fd = ext_sock;

        for (int i = 0; i < MAX_SESSIONS; i++) {
            if (sessions[i].active) {
                FD_SET(sessions[i].game_sock, &readfds);
                if (sessions[i].game_sock > max_fd) {
                    max_fd = sessions[i].game_sock;
                }
            }
        }

        TIMEVAL timeout = {0, 1000}; // 1ms
        int activity = select(0, &readfds, NULL, NULL, &timeout);

        if (activity == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEINTR) continue;
            break;
        }

        double current_time = get_current_time();

        // External client -> CS2
        if (FD_ISSET(ext_sock, &readfds)) {
            struct sockaddr_in6 client_addr;
            int client_len = sizeof(client_addr);
            int n = recvfrom(ext_sock, buffer, BUF_SIZE, 0, (struct sockaddr*)&client_addr, &client_len);
            if (n > 0) {
                client_key_t key;
                key.addr = client_addr.sin6_addr;
                key.port = ntohs(client_addr.sin6_port);

                session_t *sess = find_session_by_key(&key);
                if (!sess) {
                    sess = create_session(&key);
                    if (sess) {
                        char ip_str[INET6_ADDRSTRLEN];
                        const char *ip = ipv6_to_str(&key.addr, ip_str, sizeof(ip_str));
                        printf("[+] New player: [%s]:%d\n", ip ? ip : "unknown", (int)key.port);
                    }
                }

                if (sess) {
                    sess->last_active = current_time;
                    struct sockaddr_in cs2_addr = {0};
                    cs2_addr.sin_family = AF_INET;
                    cs2_addr.sin_port = htons(cs2Port);
                    cs2_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                    sendto(sess->game_sock, buffer, n, 0, (struct sockaddr*)&cs2_addr, sizeof(cs2_addr));
                }
            }
        }

        // CS2 -> External client
        for (int i = 0; i < MAX_SESSIONS; i++) {
            if (sessions[i].active && FD_ISSET(sessions[i].game_sock, &readfds)) {
                int n = recvfrom(sessions[i].game_sock, buffer, BUF_SIZE, 0, NULL, NULL);
                if (n > 0) {
                    struct sockaddr_in6 client_addr = {0};
                    client_addr.sin6_family = AF_INET6;
                    client_addr.sin6_port = htons(sessions[i].key.port);
                    client_addr.sin6_addr = sessions[i].key.addr;
                    sendto(ext_sock, buffer, n, 0, (struct sockaddr*)&client_addr, sizeof(client_addr));
                }
            }
        }

        // Timeout cleanup
        for (int i = 0; i < MAX_SESSIONS; i++) {
            if (sessions[i].active) {
                if (current_time - sessions[i].last_active > TIMEOUT_SEC) {
                    char ip_str[INET6_ADDRSTRLEN];
                    const char *ip = ipv6_to_str(&sessions[i].key.addr, ip_str, sizeof(ip_str));
                    printf("[!] Player timeout: [%s]:%d\n", ip ? ip : "unknown", (int)sessions[i].key.port);
                    remove_session(&sessions[i]);
                }
            }
        }
    }

    printf("\n[!] Shutting down...\n");
    closesocket(ext_sock);
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (sessions[i].active) {
            closesocket(sessions[i].game_sock);
        }
    }
    WSACleanup();
    return 0;
}