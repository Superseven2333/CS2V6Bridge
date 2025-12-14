#define _WIN32_WINNT 0x0600
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#pragma comment(lib, "ws2_32.lib")

#define BUF_SIZE 65536

// Manual implementation of inet_pton for AF_INET6 (simplified, supports standard IPv6 format only)
int my_inet_pton_ipv6(const char *src, void *dst) {
    unsigned char *addr = (unsigned char *)dst;
    memset(addr, 0, 16);

    // Does NOT support "::" compressed format (for simplicity)
    // Only supports full format: xxxx:xxxx:...:xxxx (8 groups)
    // CS2 servers typically use full format anyway

    if (src == NULL || strlen(src) == 0) return 0;

    unsigned short words[8];
    int num_words = 0;
    const char *p = src;
    char *end;

    while (*p && num_words < 8) {
        if (*p == ':') {
            if (p == src || *(p-1) == ':') {
                // Simplified: no "::" support
                return 0;
            }
            p++;
            continue;
        }

        unsigned long val = strtoul(p, &end, 16);
        if (end == p || val > 0xFFFF) return 0;

        words[num_words++] = (unsigned short)val;
        p = end;
        if (*p == ':') continue;
        if (*p != '\0') return 0;
    }

    if (num_words != 8) return 0;

    for (int i = 0; i < 8; i++) {
        addr[2*i]   = (words[i] >> 8) & 0xFF;
        addr[2*i+1] = words[i] & 0xFF;
    }

    return 1;
}

int main() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "WSAStartup failed\n");
        return 1;
    }

    int local_port, server_port;
    char server_ipv6[46];

    printf("Local port to bind (for CS2 connect): ");
    scanf("%d", &local_port);
    printf("Remote server port to forward to: ");
    scanf("%d", &server_port);
    printf("Enter remote server IPv6 address: ");
    scanf("%45s", server_ipv6);

    SOCKET local_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    SOCKET server_sock = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);

    if (local_sock == INVALID_SOCKET || server_sock == INVALID_SOCKET) {
        fprintf(stderr, "Socket creation failed\n");
        WSACleanup();
        return 1;
    }

    int rcvbuf = 8 * 1024 * 1024;
    setsockopt(local_sock, SOL_SOCKET, SO_RCVBUF, (char*)&rcvbuf, sizeof(rcvbuf));
    setsockopt(server_sock, SOL_SOCKET, SO_RCVBUF, (char*)&rcvbuf, sizeof(rcvbuf));

    struct sockaddr_in local_addr = {0};
    local_addr.sin_family = AF_INET;
    local_addr.sin_port = htons(local_port);
    local_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(local_sock, (struct sockaddr*)&local_addr, sizeof(local_addr)) == SOCKET_ERROR) {
        fprintf(stderr, "Failed to bind local socket\n");
        closesocket(local_sock);
        closesocket(server_sock);
        WSACleanup();
        return 1;
    }

    struct sockaddr_in6 server_addr = {0};
    server_addr.sin6_family = AF_INET6;
    server_addr.sin6_port = htons(server_port);

    // Use custom inet_pton
    if (my_inet_pton_ipv6(server_ipv6, &server_addr.sin6_addr) <= 0) {
        fprintf(stderr, "Invalid IPv6 address (must be in full format: xxxx:xxxx:...:xxxx, 8 groups)\n");
        closesocket(local_sock);
        closesocket(server_sock);
        WSACleanup();
        return 1;
    }

    printf("[+] Client started: 127.0.0.1:%d -> [%s]:%d\n", local_port, server_ipv6, server_port);
    printf("In CS2, type: connect 127.0.0.1:%d\n", local_port);

    unsigned short last_client_port = 27015; // default CS2 client port
    fd_set readfds;
    char buffer[BUF_SIZE];

    while (1) {
        FD_ZERO(&readfds);
        FD_SET(local_sock, &readfds);
        FD_SET(server_sock, &readfds);

        TIMEVAL timeout = {0, 1000}; // 1ms
        int activity = select(0, &readfds, NULL, NULL, &timeout);

        if (activity == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEINTR) continue;
            break;
        }
        if (activity == 0) continue;

        if (FD_ISSET(local_sock, &readfds)) {
            struct sockaddr_in client_addr;
            int client_len = sizeof(client_addr);
            int n = recvfrom(local_sock, buffer, BUF_SIZE, 0, (struct sockaddr*)&client_addr, &client_len);
            if (n > 0) {
                last_client_port = ntohs(client_addr.sin_port);
                sendto(server_sock, buffer, n, 0, (struct sockaddr*)&server_addr, sizeof(server_addr));
            }
        }

        if (FD_ISSET(server_sock, &readfds)) {
            int n = recvfrom(server_sock, buffer, BUF_SIZE, 0, NULL, NULL);
            if (n > 0) {
                struct sockaddr_in reply_addr = {0};
                reply_addr.sin_family = AF_INET;
                reply_addr.sin_port = htons(last_client_port);
                reply_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                sendto(local_sock, buffer, n, 0, (struct sockaddr*)&reply_addr, sizeof(reply_addr));
            }
        }
    }

    printf("\n[!] Client shutting down\n");
    closesocket(local_sock);
    closesocket(server_sock);
    WSACleanup();
    return 0;
}