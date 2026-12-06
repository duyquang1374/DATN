// ═════════════════════════════════════════════════════════════
//  CẤU HÌNH CHUNG CHO 4 MODULE E32-433T (GHI VÀO FLASH CỦA MODULE)
//  Áp dụng cho:
//    - 2x E32-433T20D : Sensor Node 1, Sensor Node 2
//    - 2x E32-433T30D : Master Node, Gateway
//
//  Tất cả 4 module dùng CÙNG một cấu hình, để Master, Gateway và Node
//  nghe được nhau trên cùng kênh (đúng với firmware hiện tại).
//  Khác biệt duy nhất giữa T20D và T30D là công suất phát tối đa
//  (20 dBm và 30 dBm). Cả hai đều đặt về mức MAX (bit công suất = 00).
//
//  BẢNG THÔNG SỐ
//  ┌──────────────┬──────────┬───────────────────────────────────────────┐
//  │ Thông số     │ Giá trị  │ Ý nghĩa                                    │
//  ├──────────────┼──────────┼───────────────────────────────────────────┤
//  │ ADDH / ADDL  │ 0x00 00  │ Địa chỉ 0 (broadcast trong cùng NETID)    │
//  │ NETID        │ 0x00     │ Mã mạng 0 (cùng mạng cho mọi module)      │
//  │ UART parity  │ 8N1      │ Không kiểm tra chẵn lẻ                    │
//  │ UART baud    │ 115200   │ Khớp LORA_BAUD = 115200 trong firmware    │
//  │ Air rate     │ 2.4 kbps │ Cân bằng tốc độ và tầm xa                 │
//  │ CHAN         │ 23       │ Tần số = 410 + 23 = 433 MHz               │
//  │ Mode truyền  │ Trong suốt (transparent) │ Firmware đọc/ghi UART trực tiếp │
//  │ IO drive     │ Push-pull│ Mặc định của module                       │
//  │ Wake time    │ 1000 ms  │ Chỉ dùng ở chế độ WOR (bit 3-5 = 011)     │
//  │ FEC          │ Bật      │ Sửa lỗi bit trên sóng                    │
//  │ Công suất    │ MAX      │ T20D: 20 dBm, T30D: 30 dBm                │
//  │ Mã hóa KEY   │ 0x0000   │ Tắt mã hóa (cùng giá trị cho mọi module) │
//  └──────────────┴──────────┴───────────────────────────────────────────┘
//
//  BYTE THANH GHI (lệnh C0 00 09 ghi 9 byte, bắt đầu từ thanh ghi 0x00)
//    [0x00] ADDH   = 0x00
//    [0x01] ADDL   = 0x00
//    [0x02] NETID  = 0x00
//    [0x03] REG0   = 0x3A  (parity 00 | baud 111 = 115200 | air 010 = 2.4k)
//    [0x04] REG1   = 0x17  (CHAN = 23 -> 433 MHz)
//    [0x05] REG2   = 0x5C  (trong suốt 0 | IO push-pull 1 | wake 011 | FEC 1 | power 00 MAX)
//    [0x06] RESERVED = 0x00
//    [0x07] CRYPT_H = 0x00
//    [0x08] CRYPT_L = 0x00
//
//  CÁCH DÙNG
//   1. Nối M0 và M1 của E32 lên 3.3V (chế độ cấu hình/sleep).
//      Đấu TX/RX: ESP32 GPIO 18 -> E32 RXD, GPIO 19 <- E32 TXD.
//   2. Nạp sketch này lên một ESP32 (không phải firmware chính).
//      Sketch dùng UART ở 9600 baud (tốc độ cố định của chế độ cấu hình).
//   3. Mở Serial Monitor 115200. Sketch ghi cấu hình, đọc lại và so khớp.
//   4. Lặp lại cho từng module. Sau khi ghi xong, nối M0/M1 về GND để về Mode 0.
//   5. Với mỗi module, đọc lại sẽ in "KHOP". Nếu "KHONG KHOP" thì thử lại.
//
//  LƯU Ý
//   - Cấu hình được ghi bằng lệnh C0 (lưu vĩnh viễn vào flash của module).
//   - Hãy đánh dấu từng module sau khi cấu hình để tránh nhầm lẫn.
//   - Không đổi NETID hay KEY ở một module mà không đổi ở các module còn lại.
// ═════════════════════════════════════════════════════════════

#define E32_TX_PIN 18  // ESP32 GPIO 18 -> E32 RXD
#define E32_RX_PIN 19  // ESP32 GPIO 19 <- E32 TXD

// Thanh ghi cấu hình chung cho cả 4 module
static const uint8_t E32_CONFIG[9] = {
    0x00,  // ADDH
    0x00,  // ADDL
    0x00,  // NETID
    0x3A,  // REG0: 8N1, 115200, 2.4 kbps
    0x17,  // REG1: CHAN 23 (433 MHz)
    0x5C,  // REG2: trong suốt, push-pull, wake 1000ms, FEC bật, công suất MAX
    0x00,  // Dự trữ
    0x00,  // CRYPT_H
    0x00   // CRYPT_L
};

HardwareSerial E32Serial(2);

static void printHex(const uint8_t *buf, size_t len) {
  for (size_t i = 0; i < len; i++) Serial.printf("%02X ", buf[i]);
  Serial.println();
}

// Đọc 9 thanh ghi từ 0x00. Trả về true nếu nhận đủ 12 byte (C1 00 09 + 9 byte).
static bool readConfig(uint8_t out[9]) {
  while (E32Serial.available()) E32Serial.read();
  const uint8_t cmd[3] = {0xC1, 0x00, 0x09};
  E32Serial.write(cmd, sizeof(cmd));
  E32Serial.flush();

  uint8_t resp[12];
  size_t n = E32Serial.readBytes(resp, sizeof(resp));
  if (n < sizeof(resp) || resp[0] != 0xC1) {
    Serial.printf("Phan hoi khong hop le (%u byte): ", (unsigned)n);
    printHex(resp, n);
    return false;
  }
  for (int i = 0; i < 9; i++) out[i] = resp[3 + i];
  return true;
}

// Ghi 9 thanh ghi bằng lệnh C0 00 09 (lưu vĩnh viễn)
static void writeConfig() {
  uint8_t frame[12];
  frame[0] = 0xC0;
  frame[1] = 0x00;
  frame[2] = 0x09;
  for (int i = 0; i < 9; i++) frame[3 + i] = E32_CONFIG[i];
  E32Serial.write(frame, sizeof(frame));
  E32Serial.flush();
  delay(200);  // Module cần thời gian lưu vào flash
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println(F("\n=== GHI CAU HINH E32 (CHE DO CAU HINH: M0=M1=3.3V) ==="));
  Serial.print(F("Cau hinh mong muon: "));
  printHex(E32_CONFIG, 9);

  E32Serial.begin(9600, SERIAL_8N1, E32_RX_PIN, E32_TX_PIN);
  delay(200);

  // Chẩn đoán: lắng nghe 3 giây xem E32 có tự phát byte nào không.
  // Ở chế độ cấu hình/sleep module thường im lặng; có byte rác là dấu hiệu đường TX của module đang chạm.
  E32Serial.setTimeout(100);
  {
    unsigned long t0 = millis();
    size_t idle = 0;
    while (millis() - t0 < 3000) {
      while (E32Serial.available()) { E32Serial.read(); idle++; }
    }
    Serial.printf("[DIAG] Byte nhan tu E32 khi im lang (3s): %u\n", (unsigned)idle);
    Serial.printf("[DIAG] Trang thai chan RX (GPIO %d) luc nay: %s\n", E32_RX_PIN,
                  digitalRead(E32_RX_PIN) ? "HIGH" : "LOW");
  }

  // Thử đọc cấu hình tối đa 5 lần (module đôi khi chậm khi vừa cấp nguồn)
  uint8_t before[9];
  bool ok = false;
  for (int attempt = 1; attempt <= 5 && !ok; attempt++) {
    Serial.printf("Thu doc lan %d...\n", attempt);
    ok = readConfig(before);
    if (!ok) delay(500);
  }
  if (!ok) {
    Serial.println(F("KHONG DOC DUOC MODULE. Kiem tra M0/M1 len 3.3V, day TX/RX, nguon."));
    return;
  }
  Serial.print(F("Cau hinh hien tai: "));
  printHex(before, 9);

  // Ghi cấu hình rồi đọc lại để kiểm tra
  writeConfig();
  uint8_t after[9];
  if (!readConfig(after)) {
    Serial.println(F("GHI XONG NHUNG KHONG DOC LAI DUOC."));
    return;
  }

  bool match = true;
  for (int i = 0; i < 9; i++) {
    if (after[i] != E32_CONFIG[i]) match = false;
  }
  Serial.print(F("Sau khi ghi: "));
  printHex(after, 9);
  Serial.println(match ? F("KET QUA: KHOP. Dat M0/M1 ve GND de chay Mode 0.")
                       : F("KET QUA: KHONG KHOP. Thu lai hoac kiem tra module."));
}

void loop() {}
