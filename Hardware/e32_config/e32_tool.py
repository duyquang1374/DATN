#!/usr/bin/env python3
"""
Đọc / ghi cấu hình module E32-433T (Ebyte, dòng E32) qua USB-TTL trên Linux.

Dòng E32 dùng định dạng lệnh 6 byte (KHÁC dòng E22/E220):
    Đọc tham số : C1 C1 C1  -> trả về C0 ADDH ADDL SPED CHAN OPTION
    Ghi + lưu   : C0 ADDH ADDL SPED CHAN OPTION
    Đọc phiên bản: C3 C3 C3 -> trả về C3 <model> <version> <features>
    Lệnh sai định dạng -> module trả về FF FF FF
E32 không có NETID và KEY.

Nối trực tiếp module với adapter USB-TTL (không qua ESP32):
    adapter TX  -> E32 RXD
    adapter RX  -> E32 TXD
    adapter GND -> E32 GND, cấp nguồn cho E32
    M0 và M1    -> 3.3V   (chế độ cấu hình; script KHÔNG điều khiển M0/M1)

Cách dùng:
    python3 e32_tool.py --port /dev/ttyUSB1 --model T30           # đọc và giải mã
    python3 e32_tool.py --port /dev/ttyUSB1 --model T30 --write   # ghi cấu hình chung rồi đọc lại
    python3 e32_tool.py --port /dev/ttyUSB1 --raw                 # in byte thô để debug

Cấu hình chung: địa chỉ 0x0000, 115200 8N1, air 2.4 kbps, kênh 23 (433 MHz),
truyền trong suốt, push-pull, wake 250 ms, FEC bật, công suất theo --power.
"""

import argparse
import sys
import time

import serial

PARITY = {0b00: "8N1", 0b01: "8O1", 0b10: "8E1", 0b11: "8N1"}
UART_BAUD = {0b000: 1200, 0b001: 2400, 0b010: 4800, 0b011: 9600,
             0b100: 19200, 0b101: 38400, 0b110: 57600, 0b111: 115200}
AIR_RATE = {0b000: "0.3 kbps", 0b001: "1.2 kbps", 0b010: "2.4 kbps",
            0b011: "4.8 kbps", 0b100: "9.6 kbps", 0b101: "19.2 kbps",
            0b110: "19.2 kbps", 0b111: "19.2 kbps"}
WAKE = {0b000: "250 ms", 0b001: "500 ms", 0b010: "750 ms", 0b011: "1000 ms",
        0b100: "1250 ms", 0b101: "1500 ms", 0b110: "1750 ms", 0b111: "2000 ms"}
POWER_T30 = {0b00: "30 dBm", 0b01: "27 dBm", 0b10: "24 dBm", 0b11: "21 dBm"}
POWER_T20 = {0b00: "20 dBm", 0b01: "17 dBm", 0b10: "14 dBm", 0b11: "10 dBm"}

# Cấu hình chung (5 byte sau đầu lệnh): ADDH ADDL SPED CHAN OPTION
# Khớp với cấu hình thực tế của 4 module trong hệ thống (đọc được: C0 00 08 3D 08 44)
TARGET = bytes([
    0x00,  # ADDH
    0x08,  # ADDL  -> địa chỉ 0x0008
    0x3D,  # SPED: 8N1 (00) | 115200 (111) | 19.2 kbps (101)
    0x08,  # CHAN: 8 -> 418 MHz
    0x44,  # OPTION: trong suốt(0) | push-pull(1) | wake 250ms(000) | FEC bật(1) | MAX(00)
])

CMD_READ = bytes([0xC1, 0xC1, 0xC1])
CMD_VERSION = bytes([0xC3, 0xC3, 0xC3])
HEAD_SAVE = 0xC0


def open_port(port):
    # Chế độ cấu hình/sleep của E32 dùng 9600 8N1 cố định
    return serial.Serial(port, 9600, bytesize=8, parity=serial.PARITY_NONE,
                         stopbits=1, timeout=0.5)


def send_and_recv(ser, frame, expect):
    ser.reset_input_buffer()
    ser.write(frame)
    ser.flush()
    time.sleep(0.05)
    return ser.read(expect)


def read_params(ser):
    """Trả về (5 byte tham số, phản hồi thô). Phản hồi hợp lệ: C0 + 5 byte."""
    resp = send_and_recv(ser, CMD_READ, 6)
    if len(resp) < 6 or resp[0] not in (0xC0, 0xC2):
        return None, resp
    return resp[1:6], resp


def read_version(ser):
    return send_and_recv(ser, CMD_VERSION, 4)


def write_params(ser, params):
    resp = send_and_recv(ser, bytes([HEAD_SAVE]) + params, 6)
    time.sleep(0.2)  # module cần thời gian lưu vào flash
    return resp


def decode(params, power_table):
    addh, addl, sped, chan, opt = params
    return [
        ("ADDR (16-bit)", f"0x{(addh << 8) | addl:04X}"),
        ("UART parity", PARITY[(sped >> 6) & 0x03]),
        ("UART baud", f"{UART_BAUD[(sped >> 3) & 0x07]}"),
        ("Air rate", AIR_RATE[sped & 0x07]),
        ("CHAN", f"{chan & 0x1F} -> {410 + (chan & 0x1F)} MHz"),
        ("Chế độ truyền", "CỐ ĐỊNH (fixed)" if (opt >> 7) & 1 else "trong suốt (transparent)"),
        ("IO drive", "push-pull" if (opt >> 6) & 1 else "open-drain"),
        ("Wake-up", WAKE[(opt >> 3) & 0x07]),
        ("FEC", "bật" if (opt >> 2) & 1 else "tắt"),
        ("Công suất", power_table[opt & 0x03]),
    ]


def compare(params, target):
    names = ["ADDH", "ADDL", "SPED", "CHAN", "OPTION"]
    return [(names[i], params[i], target[i]) for i in range(5) if params[i] != target[i]]


def main():
    ap = argparse.ArgumentParser(description="Đọc/ghi cấu hình E32-433T qua USB-TTL")
    ap.add_argument("--port", required=True, help="cổng serial, ví dụ /dev/ttyUSB1")
    ap.add_argument("--model", choices=["T20", "T30"], default="T30",
                    help="model để hiển thị công suất (mặc định T30)")
    ap.add_argument("--write", action="store_true", help="ghi cấu hình chung rồi đọc lại")
    ap.add_argument("--raw", action="store_true", help="chỉ in byte thô để debug")
    ap.add_argument("--power", type=int, choices=[0, 1, 2, 3], default=0,
                    help="mức công suất khi ghi: 0=MAX ... 3=thấp nhất. Mặc định 0")
    args = ap.parse_args()

    target = bytearray(TARGET)
    target[4] = (target[4] & 0xFC) | args.power
    target = bytes(target)
    power_table = POWER_T20 if args.model == "T20" else POWER_T30

    try:
        ser = open_port(args.port)
    except serial.SerialException as e:
        print(f"Không mở được {args.port}: {e}")
        print("Kiểm tra quyền truy cập (nhóm dialout) và cổng có đang bị chương trình khác giữ không.")
        sys.exit(1)

    with ser:
        if args.raw:
            print("C1 C1 C1 ->", read_params(ser)[1].hex(" ") or "(không có)")
            print("C3 C3 C3 ->", read_version(ser).hex(" ") or "(không có)")
            return

        ver = read_version(ser)
        if ver:
            print(f"Phản hồi C3 (model/version): {ver.hex(' ')}")

        params, raw = read_params(ser)
        if params is None:
            print("KHÔNG ĐỌC ĐƯỢC MODULE.")
            print(f"Byte nhận được: {raw.hex(' ') if raw else '(không có)'}")
            print("Kiểm tra: M0/M1 lên 3.3V, RXD/TXD đúng chiều, nguồn module, GND chung.")
            sys.exit(2)

        print(f"Cấu hình hiện tại (C0 + 5 byte): {raw.hex(' ')}")
        for name, value in decode(params, power_table):
            print(f"  {name:<16}: {value}")

        diff = compare(params, target)
        if not diff:
            print("\nCẤU HÌNH ĐÃ KHỚP VỚI CẤU HÌNH CHUNG.")
            return
        print("\nKhác với cấu hình chung:")
        for name, cur, tgt in diff:
            print(f"  {name}: hiện tại 0x{cur:02X}, cần 0x{tgt:02X}")

        if not args.write:
            print("\nChạy lại với --write để ghi cấu hình chung.")
            return

        print("\nGhi cấu hình chung...")
        write_params(ser, target)
        params2, raw2 = read_params(ser)
        if params2 is None:
            print("Ghi xong nhưng không đọc lại được:", raw2.hex(" ") if raw2 else "(không có)")
            sys.exit(3)
        if params2 == target:
            print("GHI THÀNH CÔNG, đọc lại KHỚP:", raw2.hex(" "))
            print("Đưa M0/M1 về GND để chạy Mode 0.")
        else:
            print("Đọc lại KHÔNG KHỚP:", raw2.hex(" "))
            sys.exit(4)


if __name__ == "__main__":
    main()
