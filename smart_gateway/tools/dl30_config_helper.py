#!/usr/bin/env python3
"""
DL-30 ZigBee 模块点对点配置与连通测试助手
用法示例 (需安装 pyserial: pip install pyserial):
  1. 配置模块 A (连接 RK3568):
     python dl30_config_helper.py --port COM3 --mode A --channel 15 --baud 1152
  2. 配置模块 B (连接 STM32):
     python dl30_config_helper.py --port COM4 --mode B --channel 15 --baud 1152
  3. 双向连通测试:
     python dl30_config_helper.py --test --port COM3 --baud 115200
"""
import argparse
import sys
import time

try:
    import serial
except ImportError:
    print("请先安装 pyserial: pip install pyserial")
    sys.exit(1)


def configure_module(port: str, baud_code: str, channel: str, mode: str):
    cmd = f"DL-30 {baud_code} {channel} {mode}"
    print(f"打开串口 {port} (固定配置波特率 9600)...")
    with serial.Serial(port, 9600, timeout=0.5) as ser:
        print("请现在将 DL-30 的 SET 引脚接 GND (保持 >100ms 后松开)，等待返回 #1 UartConfig...")
        deadline = time.time() + 20
        buf = ""
        while time.time() < deadline:
            data = ser.read(64).decode("ascii", errors="ignore")
            if data:
                buf += data
                print(data, end="", flush=True)
                if "UartConfig" in buf:
                    break
        if "UartConfig" not in buf:
            print("\n超时未检测到 #1 UartConfig，请确认 SET 脚是否可靠接地。")
            return
        print(f"\n发送配置指令 (15字节): '{cmd}'")
        ser.write(cmd.encode("ascii"))
        time.sleep(0.5)
        resp = ser.read(64).decode("ascii", errors="ignore")
        print(f"模块返回: {resp.strip()}")
        if "#5 done" in resp:
            print("配置成功！模块已自动切回工作模式。")
        else:
            print("未收到 #5 done，请检查模块波特率代码/信道/模式格式。")


def run_echo_test(port: str, baudrate: int):
    print(f"打开串口 {port} @ {baudrate} bps 进行通信测试 (Ctrl+C 退出)...")
    with serial.Serial(port, baudrate, timeout=0.2) as ser:
        cnt = 0
        while True:
            msg = f'{{"type":"ping","seq":{cnt}}}\r\n'
            ser.write(msg.encode("utf-8"))
            print(f"[TX] {msg.strip()}")
            time.sleep(1.0)
            rx = ser.read_all().decode("utf-8", errors="ignore")
            if rx:
                print(f"[RX] {rx.strip()}")
            cnt += 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="DL-30 ZigBee 配置与测试工具")
    parser.add_argument("--port", required=True, help="串口号，如 COM3 或 /dev/ttyUSB0")
    parser.add_argument("--baud", default="1152", help="配置波特率代码: 0096 或 1152 (测试模式填实际波特率如 115200)")
    parser.add_argument("--channel", default="15", help="信道 00~15")
    parser.add_argument("--mode", default="A", choices=["A", "B", "O"], help="工作模式: A/B/O")
    parser.add_argument("--test", action="store_true", help="进入收发测试模式")
    args = parser.parse_args()

    if args.test:
        run_echo_test(args.port, int(args.baud))
    else:
        configure_module(args.port, args.baud, args.channel, args.mode)
