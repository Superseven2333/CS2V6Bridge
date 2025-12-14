# client.py - 无阻塞客户端

import socket
import select

LOCAL_PORT = int(input("connect ip+port :的端口: "))
SERVER_PORT = int(input("转发服务端口: "))
SERVER_DOMAIN = ""


# 解析 IPv6
def resolve_ipv6(domain):
    try:
        pass
    except:
        return None


server_ipv6 = resolve_ipv6(SERVER_DOMAIN)
if not server_ipv6:
    server_ipv6 = input("请输入服务器 IPv6: ").strip()

local_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
server_sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)

local_sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 * 1024 * 1024)
server_sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 * 1024 * 1024)

local_sock.bind(('127.0.0.1', LOCAL_PORT))
server_addr = (server_ipv6, SERVER_PORT)

print(f"[+] 客户端启动: 127.0.0.1:{LOCAL_PORT} → [{server_ipv6}]:{SERVER_PORT}")
print("CS2 中输入: connect 127.0.0.1:"+str(LOCAL_PORT))

# 使用 select 非阻塞监听两个方向
sockets = [local_sock, server_sock]

try:
    while True:
        readable, _, _ = select.select(sockets, [], [], 0.001)
        for sock in readable:
            if sock is local_sock:
                data, addr = local_sock.recvfrom(65535)
                server_sock.sendto(data, server_addr)
            elif sock is server_sock:
                data, _ = server_sock.recvfrom(65535)
                local_sock.sendto(data, ('127.0.0.1', addr[1]) if 'addr' in locals() else ('127.0.0.1', 27015))
except KeyboardInterrupt:
    print("\n[!] 客户端关闭")
finally:
    local_sock.close()
    server_sock.close()
