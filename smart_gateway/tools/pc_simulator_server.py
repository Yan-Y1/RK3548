#!/usr/bin/env python3
"""
PC 联调模拟网关 (用于尚未烧录/连接 RK3568 时，在 Windows 上直接联调 Web 端与 QT 客户端)
提供与 RK3568 C 网关完全一致的 HTTP API (8080) 与 QT TCP 服务 (9000)。
"""
import json
import os
import random
import socket
import threading
import time
from datetime import datetime
from http import HTTPStatus
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB_DIR = os.path.join(ROOT_DIR, "web_client")
SNAP_DIR = os.path.join(ROOT_DIR, "rk3568_gateway", "snapshots")
os.makedirs(SNAP_DIR, exist_ok=True)

state_lock = threading.Lock()
state = {
    "temp": 26.4,
    "humi": 53.0,
    "light": 420,
    "ir": 0,
    "led_on": 0,
    "led_bri": 60,
    "motor_on": 0,
    "motor_spd": 50,
    "motor_dir": 1,
    "buzzer": 0,
    "node_online": True,
    "zigbee_online": True,
    "mqtt_online": True,
    "video_streaming": False,
    "video_recording": False,
    "alarm_active": False,
    "alarm_reason": "",
    "thresholds": {
        "temp_max": 35.0,
        "humi_max": 85.0,
        "light_min": 100,
        "ir_alarm": True,
        "auto_alarm": True,
    },
}
logs = []
qt_clients = []


def add_log(msg: str):
    ts = datetime.now().strftime("%H:%M:%S")
    line = f"[{ts}] {msg}"
    print(line)
    with state_lock:
        logs.append(line)
        if len(logs) > 80:
            logs.pop(0)


def broadcast_qt():
    with state_lock:
        payload = (json.dumps(state, ensure_ascii=False) + "\n").encode("utf-8")
        dead = []
        for sock in qt_clients:
            try:
                sock.sendall(payload)
            except OSError:
                dead.append(sock)
        for sock in dead:
            qt_clients.remove(sock)


def sensor_sim_loop():
    add_log("PC 模拟网关已启动 (HTTP:8080, QT-TCP:9000)")
    while True:
        time.sleep(1.5)
        with state_lock:
            state["temp"] = round(max(18.0, min(40.0, state["temp"] + random.uniform(-0.4, 0.4))), 1)
            state["humi"] = round(max(30.0, min(90.0, state["humi"] + random.uniform(-0.8, 0.8))), 1)
            state["light"] = max(20, min(950, state["light"] + random.randint(-25, 25)))
            th = state["thresholds"]
            alarm = False
            reason = ""
            if state["temp"] > th["temp_max"]:
                alarm = True
                reason = f"温度超限({state['temp']}>{th['temp_max']})"
            elif state["humi"] > th["humi_max"]:
                alarm = True
                reason = f"湿度超限({state['humi']}>{th['humi_max']})"
            elif state["light"] < th["light_min"]:
                alarm = True
                reason = f"光照过低({state['light']}<{th['light_min']})"
            elif th["ir_alarm"] and state["ir"] == 1:
                alarm = True
                reason = "红外检测到人员活动"
            state["alarm_active"] = alarm
            state["alarm_reason"] = reason
            if alarm and th["auto_alarm"] and state["buzzer"] == 0:
                state["buzzer"] = 1
        broadcast_qt()


def qt_tcp_server():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", 9000))
    srv.listen(8)
    while True:
        conn, addr = srv.accept()
        add_log(f"QT 客户端已接入: {addr[0]}:{addr[1]}")
        with state_lock:
            qt_clients.append(conn)
        threading.Thread(target=handle_qt_client, args=(conn,), daemon=True).start()


def handle_qt_client(conn: socket.socket):
    buf = b""
    try:
        while True:
            chunk = conn.recv(1024)
            if not chunk:
                break
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode("utf-8", errors="ignore").strip()
                if text:
                    apply_control(json.loads(text), "qt_tcp")
    except Exception:
        pass
    finally:
        with state_lock:
            if conn in qt_clients:
                qt_clients.remove(conn)
        conn.close()


def apply_control(data: dict, source: str):
    with state_lock:
        for k in ("led_on", "led_bri", "motor_on", "motor_spd", "motor_dir", "buzzer"):
            if k in data:
                state[k] = int(data[k])
    add_log(f"控制下发 [{source}]: {json.dumps(data, ensure_ascii=False)}")
    broadcast_qt()


class GatewayHandler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=WEB_DIR, **kwargs)

    def log_message(self, format, *args):
        pass

    def send_json(self, obj, code=200):
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_OPTIONS(self):
        self.send_response(HTTPStatus.NO_CONTENT)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.end_headers()

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/api/sensors":
            with state_lock:
                self.send_json(state)
            return
        if path == "/api/logs":
            with state_lock:
                self.send_json({"logs": list(logs)})
            return
        if path == "/api/config":
            with state_lock:
                self.send_json(state)
            return
        if path == "/api/video/stream":
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()
            try:
                while True:
                    with state_lock:
                        streaming = state["video_streaming"]
                    if not streaming:
                        break
                    # 若安装了 Pillow 可生成带时间戳动态图像，否则保持连接等待
                    try:
                        from io import BytesIO
                        from PIL import Image, ImageDraw
                        img = Image.new("RGB", (640, 360), (15, 23, 42))
                        draw = ImageDraw.Draw(img)
                        draw.text((20, 20), f"RK3568 GStreamer Sim {datetime.now().strftime('%H:%M:%S')}", fill=(74, 222, 128))
                        with state_lock:
                            draw.text((20, 60), f"Temp: {state['temp']} C  Humi: {state['humi']}%  Light: {state['light']} Lux", fill=(226, 232, 240))
                        buf = BytesIO()
                        img.save(buf, format="JPEG")
                        jpg = buf.getvalue()
                        self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: " + str(len(jpg)).encode() + b"\r\n\r\n" + jpg + b"\r\n")
                        self.wfile.flush()
                    except ImportError:
                        pass
                    time.sleep(0.5)
            except OSError:
                pass
            return
        super().do_GET()

    def do_POST(self):
        path = self.path.split("?")[0]
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length > 0 else b"{}"
        data = json.loads(raw.decode("utf-8") or "{}")

        if path == "/api/control":
            apply_control(data, "web")
            with state_lock:
                self.send_json(state)
            return
        if path == "/api/config":
            with state_lock:
                for k in ("temp_max", "humi_max", "light_min", "ir_alarm", "auto_alarm"):
                    if k in data:
                        state["thresholds"][k] = data[k]
                add_log("YAML 阈值配置已更新 (模拟器)")
                self.send_json(state)
            return
        if path == "/api/video/start":
            with state_lock:
                state["video_streaming"] = True
            add_log("启动模拟视频推流")
            self.send_json({"ok": True, "streaming": True})
            return
        if path == "/api/video/stop":
            with state_lock:
                state["video_streaming"] = False
                state["video_recording"] = False
            add_log("停止模拟视频推流")
            self.send_json({"ok": True, "streaming": False})
            return
        if path == "/api/video/snapshot":
            fname = os.path.join(SNAP_DIR, f"sim_snap_{datetime.now().strftime('%Y%m%d_%H%M%S')}.txt")
            with open(fname, "w", encoding="utf-8") as f:
                f.write("Simulated snapshot placeholder\n")
            add_log(f"模拟抓拍成功: {fname}")
            self.send_json({"ok": True, "file": fname})
            return
        if path == "/api/video/record":
            with state_lock:
                state["video_recording"] = not state["video_recording"]
                rec = state["video_recording"]
            add_log("开始模拟视频录制" if rec else "停止模拟视频录制")
            self.send_json({"ok": True, "recording": rec, "file": "sim_record.avi"})
            return
        self.send_json({"error": "not found"}, 404)


if __name__ == "__main__":
    threading.Thread(target=sensor_sim_loop, daemon=True).start()
    threading.Thread(target=qt_tcp_server, daemon=True).start()
    print("Web 访问地址: http://127.0.0.1:8080")
    print("QT 连接地址:  127.0.0.1  HTTP:8080  TCP:9000")
    ThreadingHTTPServer(("0.0.0.0", 8080), GatewayHandler).serve_forever()
