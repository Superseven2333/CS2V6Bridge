# server.py - 无阻塞、低延迟、1对多（Python 版） + 超时断开检测

import socket
import select
import sys
import time

cs2Port = input("CS2服务器端口: ")
EXTERNAL_PORT = int(input("转发服务端口: "))
LOCAL_GAME_ADDR = ('127.0.0.1', int(cs2Port))
BIND_ADDR = '::'  # 监听 IPv6

# 创建 IPv6 socket
ext_sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
ext_sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 * 1024 * 1024)
ext_sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 8 * 1024 * 1024)
ext_sock.bind((BIND_ADDR, EXTERNAL_PORT))

# 用于从 game_sock 反查 client_addr 的映射
# {game_sock_fd: client_key}
session_map = {}

# 记录每个 client_key 最后活跃时间
# {client_key: last_time}
last_activity = {}

# 所有 sockets（用于 select）
sockets = [ext_sock]

print(f"[+] CS2 代理启动: [::]:{EXTERNAL_PORT} → {LOCAL_GAME_ADDR}")

# 超时阈值（秒）
TIMEOUT = 5.0

try:
    while True:
        # 非阻塞轮询（超时 1ms）
        readable, _, _ = select.select(sockets, [], [], 0.001)

        current_time = time.time()

        for sock in readable:
            if sock is ext_sock:
                # 玩家 → 服务端
                data, client_addr = ext_sock.recvfrom(65535)
                client_key = (client_addr[0], client_addr[1])  # (IPv6, port)

                # 更新活跃时间
                last_activity[client_key] = current_time

                # 查找是否已有该客户端的会话
                game_sock = None
                for s in sockets:
                    if s != ext_sock and session_map.get(s.fileno()) == client_key:
                        game_sock = s
                        break

                if game_sock is None:
                    # 创建新会话
                    game_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                    game_sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 * 1024 * 1024)
                    game_sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 8 * 1024 * 1024)
                    game_sock.bind(('127.0.0.1', 0))
                    sockets.append(game_sock)
                    session_map[game_sock.fileno()] = client_key
                    print(f"[+] 新玩家: {client_key}")

                # 转发给 CS2
                game_sock.sendto(data, LOCAL_GAME_ADDR)

            else:
                # CS2 → 玩家
                try:
                    data, _ = sock.recvfrom(65535)
                    client_key = session_map.get(sock.fileno())
                    if client_key:
                        # 更新活跃时间（可选：是否认为服务器回包也算活跃？通常只看玩家主动发包）
                        # last_activity[client_key] = current_time  # 可选，建议注释掉

                        client_addr = (client_key[0], client_key[1], 0, 0)  # IPv6 全0 flow/scope
                        ext_sock.sendto(data, client_addr)
                except Exception:
                    pass

        # ===== 检查超时会话 =====
        to_remove = []
        for client_key, last_time in list(last_activity.items()):
            if current_time - last_time > TIMEOUT:
                to_remove.append(client_key)
                print(f"[!] 玩家超时断开: {client_key}")

        for client_key in to_remove:
            # 找到对应的 game_sock 并关闭
            fd_to_close = None
            for fd, key in session_map.items():
                if key == client_key:
                    fd_to_close = fd
                    break
            if fd_to_close is not None:
                # 找到 socket 对象
                sock_to_close = None
                for s in sockets:
                    if s.fileno() == fd_to_close:
                        sock_to_close = s
                        break
                if sock_to_close:
                    sockets.remove(sock_to_close)
                    sock_to_close.close()
                session_map.pop(fd_to_close, None)
            last_activity.pop(client_key, None)

except KeyboardInterrupt:
    print("\n[!] 关闭中...")
finally:
    ext_sock.close()
    for s in sockets:
        if s != ext_sock:
            s.close()