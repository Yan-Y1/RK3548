#!/usr/bin/env python3
"""
Windows 本地轻量 MQTT 3.1.1 测试服务器 (零第三方依赖，用于 STM32 ESP8266 联调)
功能:
  1. 监听 0.0.0.0:1883，接收 STM32 (ESP8266 AT+MQTT) 连接与上报消息
  2. 实时打印 smart_gateway/sensor/up 上行传感器 JSON
  3. 支持在终端直接输入 JSON (如 {"led_on":1,"led_bri":80}) 下发到 smart_gateway/ctrl/down
"""
import socket
import struct
import threading

HOST = "0.0.0.0"
PORT = 1883
TOPIC_DOWN = "smart_gateway/ctrl/down"

clients_lock = threading.Lock()
subscribers = []  # list of (conn, topic_filter)
next_pkt_id = 1


def encode_remaining_length(length: int) -> bytes:
    out = bytearray()
    while True:
        byte = length % 128
        length //= 128
        if length > 0:
            byte |= 0x80
        out.append(byte)
        if length == 0:
            break
    return bytes(out)


def read_remaining_length(conn: socket.socket) -> int:
    multiplier = 1
    value = 0
    while True:
        b = conn.recv(1)
        if not b:
            raise ConnectionError("EOF")
        encoded = b[0]
        value += (encoded & 127) * multiplier
        if (encoded & 128) == 0:
            break
        multiplier *= 128
    return value


def read_exact(conn: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("EOF")
        buf.extend(chunk)
    return bytes(buf)


def build_publish_packet(topic: str, payload: bytes, qos: int = 0, pkt_id: int = 1) -> bytes:
    topic_b = topic.encode("utf-8")
    body = bytearray(struct.pack("!H", len(topic_b)) + topic_b)
    if qos > 0:
        body.extend(struct.pack("!H", pkt_id))
    body.extend(payload)
    header = bytes([0x30 | ((qos & 0x03) << 1)]) + encode_remaining_length(len(body))
    return header + bytes(body)


def handle_client(conn: socket.socket, addr):
    print(f"[MQTT] 客户端已连接: {addr[0]}:{addr[1]}")
    try:
        while True:
            first = conn.recv(1)
            if not first:
                break
            pkt_type = (first[0] >> 4) & 0x0F
            flags = first[0] & 0x0F
            rem_len = read_remaining_length(conn)
            body = read_exact(conn, rem_len) if rem_len > 0 else b""

            if pkt_type == 1:  # CONNECT
                conn.sendall(b"\x20\x02\x00\x00")
                print(f"[MQTT] {addr[0]} CONNECT -> CONNACK")
            elif pkt_type == 3:  # PUBLISH
                qos = (flags >> 1) & 0x03
                t_len = struct.unpack("!H", body[:2])[0]
                topic = body[2 : 2 + t_len].decode("utf-8", errors="replace")
                idx = 2 + t_len
                if qos > 0:
                    pkt_id = struct.unpack("!H", body[idx : idx + 2])[0]
                    idx += 2
                    if qos == 1:
                        conn.sendall(b"\x40\x02" + struct.pack("!H", pkt_id))
                payload = body[idx:].decode("utf-8", errors="replace")
                print(f"[UP] {topic} -> {payload}")
            elif pkt_type == 8:  # SUBSCRIBE
                pkt_id = struct.unpack("!H", body[:2])[0]
                idx = 2
                topics = []
                while idx < len(body):
                    t_len = struct.unpack("!H", body[idx : idx + 2])[0]
                    idx += 2
                    t_str = body[idx : idx + t_len].decode("utf-8", errors="replace")
                    idx += t_len + 1  # skip QoS byte
                    topics.append(t_str)
                with clients_lock:
                    for t_str in topics:
                        subscribers.append((conn, t_str))
                ret_codes = bytes([0x00] * len(topics))
                conn.sendall(bytes([0x90, 2 + len(ret_codes)]) + struct.pack("!H", pkt_id) + ret_codes)
                print(f"[MQTT] {addr[0]} SUBSCRIBE -> {topics}")
            elif pkt_type == 12:  # PINGREQ
                conn.sendall(b"\xD0\x00")
            elif pkt_type == 14:  # DISCONNECT
                break
    except (ConnectionError, OSError):
        pass
    finally:
        with clients_lock:
            subscribers[:] = [(c, t) for (c, t) in subscribers if c is not conn]
        conn.close()
        print(f"[MQTT] 客户端断开: {addr[0]}:{addr[1]}")


def stdin_publisher():
    global next_pkt_id
    print(f"提示: 在此输入控制 JSON 后回车可下发到 {TOPIC_DOWN} (例如 {{\"led_on\":1,\"led_bri\":80}})")
    while True:
        try:
            line = input().strip()
        except EOFError:
            break
        if not line:
            continue
        pkt = build_publish_packet(TOPIC_DOWN, line.encode("utf-8"), qos=0, pkt_id=next_pkt_id)
        next_pkt_id = (next_pkt_id % 65535) + 1
        sent = 0
        with clients_lock:
            for conn, filt in list(subscribers):
                if filt in (TOPIC_DOWN, "#", "smart_gateway/#"):
                    try:
                        conn.sendall(pkt)
                        sent += 1
                    except OSError:
                        pass
        print(f"[DOWN -> {sent} 客户端] {line}")


def main():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((HOST, PORT))
    srv.listen(8)
    print(f"=== 本地 MQTT 测试服务器已启动 (监听 {HOST}:{PORT}) ===")
    print("如使用 Windows 移动热点，STM32 默认连接网关 IP: 192.168.137.1:1883")

    t_in = threading.Thread(target=stdin_publisher, daemon=True)
    t_in.start()

    while True:
        conn, addr = srv.accept()
        threading.Thread(target=handle_client, args=(conn, addr), daemon=True).start()


if __name__ == "__main__":
    main()
