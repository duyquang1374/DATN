// ═════════════════════════════════════════════════════════════
//  SKETCH ĐỌC THÔNG SỐ MODULE E32 (CHẨN ĐOÁN, KHÔNG PHẢI FIRMWARE CHÍNH)
//  - Dùng để so sánh CHAN / ADDR / NETID / KEY / UART baud giữa
//    E32 của Gateway, Master và Sensor Node.
//  - Đọc 9 thanh ghi từ địa chỉ 0x00 bằng lệnh C1 00 09.
//
//  CÁCH DÙNG:
//   1. Tạm nối M0 và M1 của E32 lên 3.3V (ĐÂY LÀ CHẾ ĐỘ CẤU HÌNH).
//      Sau khi đọc xong, nối lại M0/M1 về GND để về Mode 0.
//   2. Chân UART như firmware chính: ESP32 GPIO 18 -> E32 RXD,
//      ESP32 GPIO 19 <- E32 TXD. Baud cấu hình cố định 9600 8N1.
//   3. Nạp sketch, mở Serial Monitor 115200 để xem kết quả.
//   4. Làm tương tự cho E32 của Master và Node, rồi so sánh các byte.
//      Mọi byte khác nhau (trừ có chủ đích) là nguyên nhân không nhận được gói.
//
//  LƯU Ý: lệnh đọc và phần giải mã dưới đây theo tài liệu E32 của Ebyte.
//  Nếu nghi ngờ, so sánh trực tiếp chuỗi HEX của các module với nhau.
// ═════════════════════════════════════════════════════════════

#define LORA_TX_PIN 18  // ESP32 GPIO 18 -> E32 RXD
#define LORA_RX_PIN 19  // ESP32 GPIO 19 <- E32 TXD

HardwareSerial LoRaSerial(2);

static void printHex(const uint8_t *buf, size_t len) {
  for (size_t i = 0; i < len; i++) Serial.printf("%02X ", buf[i]);
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println(F("\n=== DOC THONG SO E32 (CAU HINH: M0=M1=3.3V) ==="));

  LoRaSerial.begin(9600, SERIAL_8N1, LORA_RX_PIN, LORA_TX_PIN);
  delay(200);
  while (LoRaSerial.available()) LoRaSerial.read();

  // Lệnh đọc: C1 00 09 -> trả về C1 00 09 + 9 byte thông số
  const uint8_t cmd[3] = {0xC1, 0x00, 0x09};
  LoRaSerial.write(cmd, sizeof(cmd));
  LoRaSerial.flush();

  uint8_t resp[12];
  size_t n = LoRaSerial.readBytes(resp, sizeof(resp));
  Serial.printf("Nhan %u byte: ", (unsigned)n);
  printHex(resp, n);

  if (n < 12) {
    Serial.println(F("KHONG DU PHAN HOI. Kiem tra: M0/M1 da len 3.3V chua, day TX/RX, nguon E32."));
    return;
  }
  if (resp[0] != 0xC1) {
    Serial.println(F("Phan hoi sai dau. Kiem tra lai day va che do M0/M1."));
    return;
  }

  // Thông số (theo thứ tự trả về của lệnh C1 00 09)
  Serial.printf("ADDH   (dia chi cao) = 0x%02X\n", resp[3]);
  Serial.printf("ADDL   (dia chi thap) = 0x%02X\n", resp[4]);
  Serial.printf("NETID  (ma mang)      = 0x%02X\n", resp[5]);
  Serial.printf("REG0   (UART/parity/air) = 0x%02X\n", resp[6]);
  Serial.printf("CHAN   (kenh)         = 0x%02X  (tan so ~ 410 + CHAN MHz)\n", resp[7]);
  Serial.printf("REG2   (tuy chon)     = 0x%02X\n", resp[8]);
  Serial.printf("KEY_H  = 0x%02X, KEY_L = 0x%02X\n", resp[10], resp[11]);
  Serial.println(F("So sanh cac byte nay giua 3 module. Phai giong het nhau (ADDR co the khac neu co chu y)."));
}

void loop() {}
