// PengukurAmoniaKandangAyamMq137 — Pengukur amonia kandang ayam
// (ESP32 + sensor MQ-137 + LCD I2C + buzzer + 3 LED + tombol kalibrasi)
// ---------------------------------------------------------------------------
// Amonia (NH3) dari kotoran ayam menumpuk di kandang yang ventilasinya
// kurang. Di atas 25 ppm amonia mengiritasi mata dan saluran napas ayam,
// menurunkan pertumbuhan dan produksi, dan membuat ayam rentan infeksi
// pernapasan. Alat ini mengukur kadar amonia di udara kandang dan
// menampilkannya di LCD, supaya peternak tahu kapan harus membuka
// ventilasi atau mengganti alas kandang — sebelum ayam sakit.
//
// Cara kerja: sensor MQ-137 berubah hambatannya (Rs) saat mencium
// amonia. ESP32 membaca tegangan pada resistor beban modul lewat ADC
// 12-bit, menghitung Rs, lalu mengubah rasio Rs/R0 menjadi ppm memakai
// kurva datasheet (lihat hitungPpm). Hasilnya tampil di LCD tiap detik.
//
// Status di LCD (batas dari panduan peternakan — amonia kandang sebaiknya
// tidak melebihi 25 ppm; 10 ppm adalah batas konservatif):
//   AMAN     di bawah 10 ppm  -> LED hijau menyala
//   WASPADA  10 sampai 25 ppm -> LED kuning menyala
//   BAHAYA   25 ppm ke atas   -> buzzer berbunyi + LED merah menyala
//
// Kalibrasi R0 (lakukan sekali, di udara bersih, setelah sensor
// dipanaskan — datasheet: pemanasan awal lebih dari 48 jam):
//   1. Nyalakan alat di udara bersih (jauh dari kandang): R0 diukur
//      otomatis saat start dan disimpan.
//   2. Kalau angka di kandang yang baunya normal terasa tidak wajar,
//      bawa alat ke udara bersih lalu tekan tombol kalibrasi sekali:
//      R0 diukur ulang dan tampil di Serial Monitor.
//   Nilai R0 awal (30k ohm) hanya cadangan bila pengukuran start gagal;
//   tiap sensor MQ-137 punya R0 yang sedikit berbeda, jadi kalibrasi
//   di udara bersih memberi angka paling akurat.
//
// Wiring (lihat schematic.png):
//   Modul MQ-137  VCC -> 5V, GND -> GND, AO -> pembagi tegangan -> GPIO34
//   Pembagi tegangan AO: AO -> resistor 10k ohm -> GPIO34, lalu resistor
//   10k ohm dari GPIO34 ke GND (faktor 2x). WAJIB: tegangan AO modul
//   bisa mencapai 5 V, sedangkan ADC ESP32 hanya tahan 3,3 V — tanpa
//   pembagi ini pin ADC bisa rusak.
//   LCD 16x2 I2C (0x27) SDA -> GPIO21, SCL -> GPIO22, VCC -> 5V, GND -> GND
//   Buzzer aktif HIGH   +  -> GPIO25, - -> GND
//   LED hijau (seri resistor 220 ohm)   anoda -> GPIO32, katoda -> GND
//   LED kuning (seri resistor 220 ohm)  anoda -> GPIO33, katoda -> GND
//   LED merah (seri resistor 220 ohm)   anoda -> GPIO26, katoda -> GND
//   Tombol kalibrasi (tanpa resistor luar, INPUT_PULLUP) -> GPIO27, GND
//   ESP32 dicatu USB 5V.
//   PERHATIAN: modul MQ-137 memakai heater 5 V (maksimal 900 mW) —
//   jangan catu modul dari pin 3V3 ESP32, heater tidak akan panas dan
//   bacaannya salah.
//
// Library yang dipakai:
//   LiquidCrystal_I2C 1.1.2 (lihat folder libraries/)
// ---------------------------------------------------------------------------

#include <LiquidCrystal_I2C.h>
#include <Wire.h>

// ------------------------- Konfigurasi -------------------------------------
// Pin sensor dan aktuator.
constexpr uint8_t PIN_MQ137_AO         = 34;  // AO modul MQ-137 (ADC1)
constexpr uint8_t PIN_BUZZER           = 25;  // buzzer aktif HIGH
constexpr uint8_t PIN_LED_HIJAU        = 32;  // LED hijau (AMAN), aktif HIGH
constexpr uint8_t PIN_LED_KUNING       = 33;  // LED kuning (WASPADA), aktif HIGH
constexpr uint8_t PIN_LED_MERAH        = 26;  // LED merah (BAHAYA), aktif HIGH
constexpr uint8_t PIN_TOMBOL_KALIBRASI = 27;  // tombol aktif LOW (INPUT_PULLUP)

// Pin I2C LCD (pin default Wire ESP32).
constexpr uint8_t PIN_LCD_SDA = 21;
constexpr uint8_t PIN_LCD_SCL = 22;

// Alamat dan ukuran LCD.
constexpr uint8_t LCD_ALAMAT = 0x27;
constexpr uint8_t LCD_KOLOM  = 16;
constexpr uint8_t LCD_BARIS  = 2;

// ADC ESP32: resolusi 12 bit, referensi 3,3 V (3300 mV).
constexpr uint16_t ADC_MAKS            = 4095;
constexpr float    ADC_TEGANGAN_REF_MV = 3300.0f;

// Rangkaian ukur MQ-137: Vc modul 5 V, resistor beban (RL) 10k ohm
// (potensio pada modul, atur ke 10k ohm), dan pembagi tegangan AO
// 10k seri + 10k ke GND sehingga tegangan di pin ADC = setengah VRL.
constexpr float TEGANGAN_SENSOR_MV    = 5000.0f;   // Vc modul MQ-137
constexpr float RESISTOR_BEBAN_OHM    = 10000.0f;  // RL modul MQ-137
constexpr float FAKTOR_PEMBAGI_AO     = 2.0f;      // VRL = 2 x tegangan ADC

// Kurva datasheet MQ-137 (Winsen v1.4): sensitivitas Rs(udara) /
// Rs(50 ppm NH3) = 2 dan kemiringan kurva alfa = 0,6 (R200ppm/R50ppm).
// Dari situ: Rs/R0 = 0,5 x (ppm/50)^(-0,37), dibalik menjadi
// ppm = 50 x (Rs/R0 / 0,5)^(-2,7). R0 = Rs di udara bersih.
constexpr float PPM_ACUAN          = 50.0f;   // titik acuan kurva datasheet
constexpr float RASIO_ACUAN_50PPM  = 0.5f;    // Rs/R0 pada 50 ppm NH3
constexpr float PANGKAT_KURVA      = -2.7f;   // 1 / (log(0,6)/log(4))
constexpr float PPM_MIN_TAMPIL     = 5.0f;    // batas bawah datasheet
constexpr float PPM_MAKS_TAMPIL    = 500.0f;  // batas atas datasheet

// R0 cadangan bila kalibrasi start gagal (Rs udara bersih MQ-137
// umumnya 10k-60k ohm; 30k ohm nilai tengah).
constexpr float R0_CADANGAN_OHM = 30000.0f;

// Batas status amonia kandang ayam (ppm).
constexpr float BATAS_WASPADA_PPM = 10.0f;  // batas konservatif, LED kuning
constexpr float BATAS_BAHAYA_PPM  = 25.0f;  // batas ahli, buzzer + LED merah

// Sampling, interval ukur, dan debounce tombol.
constexpr uint8_t  JUMLAH_SAMPEL      = 10;    // sampel yang dirata-rata
constexpr uint8_t  JUMLAH_SAMPEL_R0   = 50;    // sampel saat kalibrasi R0
constexpr uint32_t JEDA_SAMPEL_MS     = 20;    // jeda antar sampel
constexpr uint32_t INTERVAL_UKUR_MS   = 1000;  // ukur dan tampil tiap 1 detik
constexpr uint32_t DEBOUNCE_TOMBOL_MS = 50;    // anti bouncing tombol
constexpr uint32_t BAUD_SERIAL        = 115200;

// ------------------------- Status amonia -----------------------------------
enum StatusAmonia : uint8_t {
  STATUS_AMAN,
  STATUS_WASPADA,
  STATUS_BAHAYA
};

// ------------------------- Objek global ------------------------------------
LiquidCrystal_I2C lcd(LCD_ALAMAT, LCD_KOLOM, LCD_BARIS);

float    r0Ohm = R0_CADANGAN_OHM;  // Rs di udara bersih (hasil kalibrasi)
uint32_t waktuUkurTerakhir = 0;    // millis() pengukuran terakhir

bool     tombolTerakhir = HIGH;    // status tombol sebelumnya (INPUT_PULLUP)
uint32_t waktuTombolTerakhir = 0;  // millis() perubahan tombol terakhir

// ------------------------- Fungsi ------------------------------------------
// Baca tegangan di pin ADC (mV), rata-rata dari beberapa sampel supaya
// angka di LCD tidak lompat-lompat.
float bacaTeganganAdcMv() {
  uint32_t jumlah = 0;
  for (uint8_t i = 0; i < JUMLAH_SAMPEL; i++) {
    jumlah += analogRead(PIN_MQ137_AO);
    delay(JEDA_SAMPEL_MS);
  }
  float rataRata = jumlah / static_cast<float>(JUMLAH_SAMPEL);
  return rataRata * ADC_TEGANGAN_REF_MV / ADC_MAKS;
}

// Hitung hambatan sensor Rs (ohm) dari tegangan pada resistor beban:
// VRL = 2 x tegangan ADC (pembagi AO), Rs = (Vc - VRL) / VRL x RL.
float hitungRsOhm(float teganganAdcMv) {
  float teganganRlMv = teganganAdcMv * FAKTOR_PEMBAGI_AO;
  if (teganganRlMv <= 0.0f || teganganRlMv >= TEGANGAN_SENSOR_MV) {
    return -1.0f;  // di luar jangkauan ukur
  }
  return (TEGANGAN_SENSOR_MV - teganganRlMv) / teganganRlMv
         * RESISTOR_BEBAN_OHM;
}

// Ubah Rs menjadi ppm memakai kurva datasheet, dibatasi ke rentang
// ukur sensor 5-500 ppm.
float hitungPpm(float rsOhm) {
  if (rsOhm <= 0.0f || r0Ohm <= 0.0f) {
    return -1.0f;  // belum terkalibrasi atau Rs tidak valid
  }
  float rasio = rsOhm / r0Ohm;
  float ppm = PPM_ACUAN * pow(rasio / RASIO_ACUAN_50PPM, PANGKAT_KURVA);
  if (ppm < PPM_MIN_TAMPIL) {
    ppm = PPM_MIN_TAMPIL;
  }
  if (ppm > PPM_MAKS_TAMPIL) {
    ppm = PPM_MAKS_TAMPIL;
  }
  return ppm;
}

// Tentukan status kandang dari kadar ppm.
StatusAmonia tentukanStatus(float ppm) {
  if (ppm >= BATAS_BAHAYA_PPM) {
    return STATUS_BAHAYA;
  }
  if (ppm >= BATAS_WASPADA_PPM) {
    return STATUS_WASPADA;
  }
  return STATUS_AMAN;
}

// Nama status untuk LCD dan Serial Monitor.
const char* namaStatus(StatusAmonia status) {
  switch (status) {
    case STATUS_BAHAYA:  return "BAHAYA";
    case STATUS_WASPADA: return "WASPADA";
    default:             return "AMAN";
  }
}

// Tampilkan ppm dan status di LCD.
void tampilkanLcd(float ppm, StatusAmonia status) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("NH3 ");
  lcd.print(ppm, 1);
  lcd.print(" ppm");
  lcd.setCursor(0, 1);
  lcd.print(namaStatus(status));
  if (status == STATUS_BAHAYA) {
    lcd.print("! Ventilasi!");
  } else if (status == STATUS_WASPADA) {
    lcd.print(" Awasi!");
  }
}

// Atur buzzer dan LED sesuai status (hanya satu LED menyala).
void aturAlarm(StatusAmonia status) {
  digitalWrite(PIN_LED_HIJAU,  status == STATUS_AMAN    ? HIGH : LOW);
  digitalWrite(PIN_LED_KUNING, status == STATUS_WASPADA ? HIGH : LOW);
  digitalWrite(PIN_LED_MERAH,  status == STATUS_BAHAYA  ? HIGH : LOW);
  digitalWrite(PIN_BUZZER,     status == STATUS_BAHAYA  ? HIGH : LOW);
}

// Ukur Rs di udara bersih dan simpan sebagai R0. Panggil saat start
// (di udara bersih) dan saat tombol kalibrasi ditekan.
void kalibrasiR0() {
  uint32_t jumlah = 0;
  for (uint8_t i = 0; i < JUMLAH_SAMPEL_R0; i++) {
    jumlah += analogRead(PIN_MQ137_AO);
    delay(JEDA_SAMPEL_MS);
  }
  float rataRata = jumlah / static_cast<float>(JUMLAH_SAMPEL_R0);
  float teganganAdcMv = rataRata * ADC_TEGANGAN_REF_MV / ADC_MAKS;
  float rs = hitungRsOhm(teganganAdcMv);
  if (rs > 0.0f) {
    r0Ohm = rs;
    Serial.print("Kalibrasi R0: ");
    Serial.print(r0Ohm, 0);
    Serial.println(" ohm (udara bersih)");
  } else {
    Serial.println("Kalibrasi R0 gagal, pakai nilai cadangan");
  }
}

// Cek tombol kalibrasi (aktif LOW, debounce): kalau ditekan, ukur
// ulang R0 di udara bersih.
void cekTombolKalibrasi() {
  bool tombolSekarang = digitalRead(PIN_TOMBOL_KALIBRASI);
  if (tombolSekarang != tombolTerakhir
      && millis() - waktuTombolTerakhir > DEBOUNCE_TOMBOL_MS) {
    waktuTombolTerakhir = millis();
    if (tombolSekarang == LOW) {
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Kalibrasi R0...");
      kalibrasiR0();
      lcd.setCursor(0, 1);
      lcd.print("R0 ");
      lcd.print(r0Ohm / 1000.0f, 1);
      lcd.print("k ohm");
      delay(1500);
    }
  }
  tombolTerakhir = tombolSekarang;
}

void setup() {
  Serial.begin(BAUD_SERIAL);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED_HIJAU, OUTPUT);
  pinMode(PIN_LED_KUNING, OUTPUT);
  pinMode(PIN_LED_MERAH, OUTPUT);
  pinMode(PIN_TOMBOL_KALIBRASI, INPUT_PULLUP);
  digitalWrite(PIN_BUZZER, LOW);
  digitalWrite(PIN_LED_HIJAU, LOW);
  digitalWrite(PIN_LED_KUNING, LOW);
  digitalWrite(PIN_LED_MERAH, LOW);

  Wire.begin(PIN_LCD_SDA, PIN_LCD_SCL);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Pengukur NH3");
  lcd.setCursor(0, 1);
  lcd.print("MQ-137 siap...");
  Serial.println("Pengukur amonia kandang ayam MQ-137");
  Serial.println("PENTING: panaskan sensor minimal 48 jam");
  Serial.println("sebelum kalibrasi pertama (datasheet).");
  Serial.println("Kalibrasi R0 di udara bersih...");

  kalibrasiR0();
  delay(1000);
}

void loop() {
  cekTombolKalibrasi();

  if (millis() - waktuUkurTerakhir < INTERVAL_UKUR_MS) {
    return;
  }
  waktuUkurTerakhir = millis();

  float teganganAdcMv = bacaTeganganAdcMv();
  float rsOhm = hitungRsOhm(teganganAdcMv);
  float ppm = hitungPpm(rsOhm);
  if (ppm < 0.0f) {
    Serial.println("Bacaan sensor tidak valid, cek wiring AO");
    return;
  }
  StatusAmonia status = tentukanStatus(ppm);
  tampilkanLcd(ppm, status);
  aturAlarm(status);

  Serial.print("NH3: ");
  Serial.print(ppm, 1);
  Serial.print(" ppm, Rs: ");
  Serial.print(rsOhm / 1000.0f, 1);
  Serial.print("k ohm, status: ");
  Serial.println(namaStatus(status));
}
