/*
 * forecast.ino
 * ============================================================
 *  DỰ BÁO THỜI TIẾT NHÀ MÀNG – ML INFERENCE TRÊN ESP32
 * ============================================================
 *  Mô hình: ExtraTreesRegressor (emlearn, dtype=float)
 *  Features: 27 đặc trưng (lag, diff, rolling stats, hour encoding)
 *  Horizon : model dự báo trực tiếp +30 phút (horizon_steps=6 × 5 phút)
 *             +60 / +90 phút = gọi lại model 2 / 3 lần, mỗi lần nhảy 30 phút
 *  Đặc trưng phải khớp 100% với make_features() trong notebook train:
 *    - log_light = ln(1 + lux)  (np.log1p, KHÔNG phải log10)
 *    - std6 = độ lệch chuẩn mẫu (ddof=1, chia 5)
 *    - light_sat6 = tỉ lệ mẫu BH1750 bão hòa (>= 0.99 × 54612.5 lux)
 *    - hour_sin/cos theo giờ thực (nhận từ Gateway qua gói tsync)
 *
 *  Phụ thuộc:
 *    - forecast_temperature.h / forecast_humidity.h / forecast_log_light.h
 *    - g_temperature, g_humidity, g_lightLux (từ sensors.ino)
 *    - g_ntpSynced (từ SmartGreenhouse.ino)
 * ============================================================
 */

#include "forecast_temperature.h"
#include "forecast_humidity.h"
#include "forecast_log_light.h"
// forecast.h KHÔNG include ở đây — file này là nơi ĐỊNH NGHĨA các biến extern
// (forecast.h chỉ dùng cho SmartGreenhouse.ino và web_server_local.ino)

#include <math.h>

// Hằng số khớp với CONFIG trong notebook train
#define FC_MODEL_STEPS   6                                  // model dự báo trước 6 bước = 30 phút
#define FC_LIGHT_SAT_LOG 10.8981f                           // ln(1 + 0.99 × 54612.5)
#define FC_LOGL_MAX      11.0904f                           // ln(1 + 65535)

// ─────────────────────────────────────────────────────────────
//  ĐỒNG HỒ: Node không có WiFi/RTC → Gateway gửi phút trong ngày qua LoRa
// ─────────────────────────────────────────────────────────────
bool g_timeSynced = false;
static int           fc_syncMinute = 0;    // phút trong ngày tại lúc nhận
static unsigned long fc_syncMillis = 0;

void setForecastClock(int minuteOfDay) {
  if (minuteOfDay < 0 || minuteOfDay >= 1440) return;
  fc_syncMinute = minuteOfDay;
  fc_syncMillis = millis();
  if (!g_timeSynced) Serial.printf("[FORECAST] Da dong bo gio: %02d:%02d\n", minuteOfDay / 60, minuteOfDay % 60);
  g_timeSynced = true;
}

// Giờ hiện tại dạng số thực 0..24
static float fcCurrentHour() {
  unsigned long elapsedMin = (millis() - fc_syncMillis) / 60000UL;
  return (float)((fc_syncMinute + elapsedMin) % 1440UL) / 60.0f;
}

// ─────────────────────────────────────────────────────────────
//  RING BUFFER lịch sử (đọc mỗi FORECAST_INTERVAL = 5 phút)
// ─────────────────────────────────────────────────────────────
static float fc_buf_temp[FC_HISTORY];
static float fc_buf_humid[FC_HISTORY];
static float fc_buf_logL[FC_HISTORY];   // ln(1 + lux)
static int   fc_buf_head  = 0;          // Vị trí ghi tiếp theo
int          fc_buf_count = 0;          // Số mẫu hiện có (non-static: dùng trong web_server)

// ─────────────────────────────────────────────────────────────
//  KẾT QUẢ DỰ BÁO (global – dùng trong web_server + MQTT)
// ─────────────────────────────────────────────────────────────
float g_fc_temp[FC_HORIZONS]  = {NAN, NAN, NAN};  // °C
float g_fc_humid[FC_HORIZONS] = {NAN, NAN, NAN};  // %
float g_fc_lux[FC_HORIZONS]   = {NAN, NAN, NAN};  // lux (đã convert)
bool  g_forecast_ready        = false;
unsigned long g_lastForecastTime = 0;

// ─────────────────────────────────────────────────────────────
//  Lấy giá trị từ ring buffer: idx=0 → mẫu mới nhất
// ─────────────────────────────────────────────────────────────
static inline float fcGetTemp(int idx) {
  return fc_buf_temp[(fc_buf_head - 1 - idx + FC_HISTORY) % FC_HISTORY];
}
static inline float fcGetHumid(int idx) {
  return fc_buf_humid[(fc_buf_head - 1 - idx + FC_HISTORY) % FC_HISTORY];
}
static inline float fcGetLogL(int idx) {
  return fc_buf_logL[(fc_buf_head - 1 - idx + FC_HISTORY) % FC_HISTORY];
}

// ─────────────────────────────────────────────────────────────
//  XÂY DỰNG VECTOR 27 FEATURES TỪ SNAPSHOT MẢNG
//  snapshot: bt[0]=hiện tại, bt[1]=5 phút trước, ...
// ─────────────────────────────────────────────────────────────
static void buildFeatures(const float* bt, const float* bh, const float* bl,
                           float feats[FC_N_FEATURES],
                           float hourSin, float hourCos)
{
  // Temperature
  feats[0]  = bt[0];
  feats[1]  = bt[0] - bt[1];
  feats[2]  = bt[0] - bt[2];
  feats[3]  = bt[0] - bt[3];
  feats[4]  = bt[0] - bt[6];
  feats[5]  = bt[0] - bt[12];
  float tM = 0;
  for (int i = 0; i < 6; i++) tM += bt[i];  tM /= 6.0f;
  float tS = 0;
  for (int i = 0; i < 6; i++) { float d = bt[i]-tM; tS += d*d; }
  feats[6]  = tM;
  feats[7]  = sqrtf(tS / 5.0f);

  // Humidity
  feats[8]  = bh[0];
  feats[9]  = bh[0] - bh[1];
  feats[10] = bh[0] - bh[2];
  feats[11] = bh[0] - bh[3];
  feats[12] = bh[0] - bh[6];
  feats[13] = bh[0] - bh[12];
  float hM = 0;
  for (int i = 0; i < 6; i++) hM += bh[i];  hM /= 6.0f;
  float hS = 0;
  for (int i = 0; i < 6; i++) { float d = bh[i]-hM; hS += d*d; }
  feats[14] = hM;
  feats[15] = sqrtf(hS / 5.0f);

  // Log-light
  feats[16] = bl[0];
  feats[17] = bl[0] - bl[1];
  feats[18] = bl[0] - bl[2];
  feats[19] = bl[0] - bl[3];
  feats[20] = bl[0] - bl[6];
  feats[21] = bl[0] - bl[12];
  float lM = 0;
  for (int i = 0; i < 6; i++) lM += bl[i];  lM /= 6.0f;
  float lS = 0;
  for (int i = 0; i < 6; i++) { float d = bl[i]-lM; lS += d*d; }
  feats[22] = lM;
  feats[23] = sqrtf(lS / 5.0f);

  // light_sat6: tỉ lệ mẫu BH1750 BÃO HÒA trong 6 bước gần nhất (khớp notebook)
  float sat = 0;
  for (int i = 0; i < 6; i++) sat += (bl[i] >= FC_LIGHT_SAT_LOG) ? 1.0f : 0.0f;
  feats[24] = sat / 6.0f;

  // Hour encoding
  feats[25] = hourSin;
  feats[26] = hourCos;
}

// ─────────────────────────────────────────────────────────────
//  ROLLING FORECAST: dự báo nCalls × 30 phút tới
//  Mỗi lần gọi model = nhảy 30 phút (6 mẫu). 6 mẫu trung gian được
//  nội suy tuyến tính giữa giá trị hiện tại và giá trị dự báo để
//  dựng lại lịch sử 5 phút/mẫu cho lần gọi kế tiếp.
// ─────────────────────────────────────────────────────────────
static void rollingForecast(int nCalls,
                             float* outTemp, float* outHumid, float* outLogL,
                             float hourNow)
{
  float bt[FC_HISTORY], bh[FC_HISTORY], bl[FC_HISTORY];
  for (int i = 0; i < FC_HISTORY; i++) {
    bt[i] = fcGetTemp(i);
    bh[i] = fcGetHumid(i);
    bl[i] = fcGetLogL(i);
  }

  float hour = hourNow;
  for (int c = 0; c < nCalls; c++) {
    float ang = 2.0f * (float)M_PI * hour / 24.0f;
    float feats[FC_N_FEATURES];
    buildFeatures(bt, bh, bl, feats, sinf(ang), cosf(ang));

    // Đầu ra model là độ thay đổi sau 30 phút so với giá trị hiện tại
    float predT = constrain(bt[0] + forecast_temperature_predict(feats, FC_N_FEATURES), (float)TEMP_MIN,  (float)TEMP_MAX);
    float predH = constrain(bh[0] + forecast_humidity_predict(feats, FC_N_FEATURES),    (float)HUMID_MIN, (float)HUMID_MAX);
    float predL = constrain(bl[0] + forecast_log_light_predict(feats, FC_N_FEATURES),   0.0f, FC_LOGL_MAX);

    if (c == nCalls - 1) {           // lần cuối: không cần dựng lịch sử nữa
      bt[0] = predT; bh[0] = predH; bl[0] = predL;
      break;
    }

    // Dịch lịch sử 6 bước, chèn 6 mẫu nội suy (index 0 = predT)
    float t0 = bt[0], h0 = bh[0], l0 = bl[0];
    for (int i = FC_HISTORY - 1; i >= FC_MODEL_STEPS; i--) {
      bt[i] = bt[i - FC_MODEL_STEPS];
      bh[i] = bh[i - FC_MODEL_STEPS];
      bl[i] = bl[i - FC_MODEL_STEPS];
    }
    for (int k = 0; k < FC_MODEL_STEPS; k++) {
      float w = (float)(FC_MODEL_STEPS - k) / FC_MODEL_STEPS;   // k=0 → 1.0
      bt[k] = t0 + (predT - t0) * w;
      bh[k] = h0 + (predH - h0) * w;
      bl[k] = l0 + (predL - l0) * w;
    }
    hour += 0.5f;
    if (hour >= 24.0f) hour -= 24.0f;
  }

  *outTemp  = bt[0];
  *outHumid = bh[0];
  *outLogL  = bl[0];
}

// ─────────────────────────────────────────────────────────────
//  INIT: Gọi từ setup()
// ─────────────────────────────────────────────────────────────
void initForecast() {
  fc_buf_head  = 0;
  fc_buf_count = 0;
  g_forecast_ready = false;
  for (int h = 0; h < FC_HORIZONS; h++) {
    g_fc_temp[h]  = NAN;
    g_fc_humid[h] = NAN;
    g_fc_lux[h]   = NAN;
  }
  Serial.println(F("[FORECAST] Init OK — cần 65 phút thu thập dữ liệu"));
}

// ─────────────────────────────────────────────────────────────
//  UPDATE: Gọi từ loop() mỗi FORECAST_INTERVAL (5 phút)
// ─────────────────────────────────────────────────────────────
void updateForecast() {
  // Bỏ qua nếu cảm biến lỗi
  if (!g_sht30OK || !g_bh1750OK ||
      isnan(g_temperature) || isnan(g_humidity) || isnan(g_lightLux)) {
    Serial.println(F("[FORECAST] Bỏ qua: cảm biến chưa sẵn sàng"));
    return;
  }

  // Đẩy mẫu mới vào ring buffer
  float logL = log1pf(g_lightLux);   // ln(1+lux), khớp np.log1p khi train
  fc_buf_temp[fc_buf_head]  = g_temperature;
  fc_buf_humid[fc_buf_head] = g_humidity;
  fc_buf_logL[fc_buf_head]  = logL;
  fc_buf_head = (fc_buf_head + 1) % FC_HISTORY;
  if (fc_buf_count < FC_HISTORY) fc_buf_count++;

  // Chưa đủ lịch sử
  if (fc_buf_count < FC_HISTORY) {
    Serial.printf("[FORECAST] Thu thập: %d/%d mẫu (còn %d phút)\n",
                  fc_buf_count, FC_HISTORY, (FC_HISTORY - fc_buf_count) * 5);
    return;
  }

  // Giờ thực từ Gateway (gói tsync). Chưa đồng bộ → dự phòng bằng đồng hồ mềm
  // BOOT_HOUR/BOOT_MINUTE (config.h) + thời gian chạy, tránh coi như 0h nửa đêm.
  float hourNow = g_timeSynced
                    ? fcCurrentHour()
                    : fmodf((float)BOOT_HOUR + (float)BOOT_MINUTE / 60.0f
                            + (float)millis() / 3600000.0f, 24.0f);
  if (!g_timeSynced) Serial.println(F("[FORECAST] CANH BAO: chua nhan gio tu Gateway, dung BOOT_HOUR + millis()"));

  // 3 horizons: gọi model 1 / 2 / 3 lần (mỗi lần +30 phút)
  static const int steps[FC_HORIZONS]  = {1, 2, 3};
  static const int labels[FC_HORIZONS] = {30, 60, 90};

  Serial.println(F("[FORECAST] ──── Dự báo ────"));
  for (int h = 0; h < FC_HORIZONS; h++) {
    float pT, pH, pL;
    rollingForecast(steps[h], &pT, &pH, &pL, hourNow);
    g_fc_temp[h]  = pT;
    g_fc_humid[h] = pH;
    g_fc_lux[h]   = expm1f(pL);
    Serial.printf("[FORECAST] +%d min → T=%.1f°C  H=%.1f%%  Lux=%.0f\n",
                  labels[h], pT, pH, g_fc_lux[h]);
  }
  g_forecast_ready = true;
  Serial.println(F("[FORECAST] ────────────────"));
}
