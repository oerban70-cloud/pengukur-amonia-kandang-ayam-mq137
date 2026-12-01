# Pengukur Amonia Kandang Ayam — ESP32 + Sensor MQ-137 + LCD I2C

Amonia 25 ppm di kandang, ayammu sesak napas tanpa kamu sadari. Alat kecil
ini mengukur kadar amonia (NH3) di udara kandang dan menampilkannya di LCD —
plus buzzer dan LED merah begitu angka melewati 25 ppm, supaya kamu tahu
kapan membuka ventilasi atau mengganti alas kandang, sebelum ayam sakit.

> 🎥 **Video demo (YouTube Shorts):** https://www.youtube.com/shorts/ZAWsWujqJnk

## Cara kerja

Sensor MQ-137 berubah hambatannya (Rs) saat mencium amonia. ESP32 membaca
tegangan pada resistor beban modul lewat ADC 12-bit, menghitung Rs, lalu
mengubah rasio Rs/R0 menjadi ppm memakai kurva datasheet. Hasilnya tampil
di LCD 16x2 I2C tiap detik, dirata-rata dari 10 sampel supaya angka tidak
lompat-lompat.

Amonia di kandang ayam sebaiknya tidak melebihi 25 ppm: di atas 25 ppm
amonia mengiritasi mata dan saluran napas ayam, menurunkan pertumbuhan dan
produksi, dan membuat ayam rentan infeksi pernapasan. Pada 50 ppm terjadi
penurunan berat badan, nafsu makan, dan konversi pakan yang parah. Karena
itu alat ini memakai tiga status:

- **AMAN** di bawah 10 ppm (batas konservatif) — LED hijau menyala.
- **WASPADA** 10 sampai 25 ppm — LED kuning menyala, awasi ventilasi.
- **BAHAYA** 25 ppm ke atas — buzzer berbunyi dan LED merah menyala,
  segera buka ventilasi dan ganti alas kandang yang basah.

Perhitungan ppm memakai kurva datasheet Winsen MQ137 v1.4
(kisaran ukur 5–500 ppm NH3; sensitivitas Rs(udara)/Rs(50 ppm NH3) = 2;
kemiringan kurva α = 0,6 untuk R200ppm/R50ppm):
`ppm = 50 × (Rs/R0 ÷ 0,5)^(−2,7)`, dibatasi ke rentang 5–500 ppm.
R0 adalah Rs di udara bersih, dikalibrasi otomatis saat alat dinyalakan
di udara bersih, dan bisa diukur ulang kapan saja dengan tombol kalibrasi.

Pembagi tegangan AO memakai resistor 10k ohm seri + 10k ohm ke GND
(faktor 2x) — **WAJIB**, karena tegangan AO modul bisa mencapai 5 V
sedangkan ADC ESP32 hanya tahan 3,3 V; tanpa pembagi ini pin ADC bisa
rusak. Modul MQ-137 memakai heater 5 V (maksimal 900 mW) — jangan catu
modul dari pin 3V3 ESP32, heater tidak akan panas dan bacaannya salah.

## Wiring

| Komponen | Pin modul | ESP32 / lain |
|---|---|---|
| Modul MQ-137 | VCC | 5V |
| Modul MQ-137 | GND | GND |
| Modul MQ-137 | AO | Resistor 10k ohm seri → GPIO34, resistor 10k ohm dari node ke GND |
| LCD 16x2 I2C (0x27) | SDA | GPIO21 |
| LCD 16x2 I2C (0x27) | SCL | GPIO22 |
| LCD 16x2 I2C (0x27) | VCC | 5V |
| LCD 16x2 I2C (0x27) | GND | GND |
| Buzzer aktif HIGH | + | GPIO25 |
| Buzzer aktif HIGH | − | GND |
| LED hijau + resistor 220 Ω | anoda | GPIO32 |
| LED hijau | katoda | GND |
| LED kuning + resistor 220 Ω | anoda | GPIO33 |
| LED kuning | katoda | GND |
| LED merah + resistor 220 Ω | anoda | GPIO26 |
| LED merah | katoda | GND |
| Tombol kalibrasi (INPUT_PULLUP) | kaki 1 | GPIO27 |
| Tombol kalibrasi | kaki 2 | GND |
| ESP32 | USB | Adaptor USB 5V |

Skema lengkap: [`schematic.png`](schematic.png)

## Konfigurasi

Semua pengaturan ada di bagian atas sketch
[`PengukurAmoniaKandangAyamMq137/PengukurAmoniaKandangAyamMq137.ino`](PengukurAmoniaKandangAyamMq137/PengukurAmoniaKandangAyamMq137.ino):

- `RESISTOR_BEBAN_OHM = 10000` — resistor beban (RL) modul MQ-137,
  atur potensio pada modul ke 10k ohm
- `FAKTOR_PEMBAGI_AO = 2,0` — pembagi tegangan AO 10k seri + 10k ke GND
- `PPM_ACUAN = 50,0`, `RASIO_ACUAN_50PPM = 0,5`, `PANGKAT_KURVA = -2,7`
  — konstanta kurva datasheet untuk mengubah Rs/R0 menjadi ppm
- `BATAS_WASPADA_PPM = 10,0`, `BATAS_BAHAYA_PPM = 25,0` — batas status
- `JUMLAH_SAMPEL = 10`, `INTERVAL_UKUR_MS = 1000` — rata-rata dan
  interval tampil di LCD

## Kalibrasi

Lakukan sekali di udara bersih, setelah sensor dipanaskan — datasheet
mensyaratkan pemanasan awal lebih dari 48 jam sebelum kalibrasi pertama:

1. Nyalakan alat di udara bersih (jauh dari kandang): R0 diukur otomatis
   saat start dan tampil di Serial Monitor.
2. Kalau angka di kandang yang baunya normal terasa tidak wajar, bawa
   alat ke udara bersih lalu tekan tombol kalibrasi sekali: R0 diukur
   ulang dan tampil di LCD dan Serial Monitor.

Tiap sensor MQ-137 punya R0 yang sedikit berbeda, jadi kalibrasi di udara
bersih memberi angka paling akurat. Nilai R0 cadangan 30k ohm hanya
dipakai bila pengukuran saat start gagal.

## Verifikasi compile

Sketch terverifikasi compile dengan Arduino CLI 1.6.0, ESP32 core 4.0.0:

- Sketch memakai **325.921 byte (24%)** dari program storage
- Variabel global memakai **24.728 byte (7%)** dari dynamic memory
- Library: LiquidCrystal_I2C 1.1.2 (lihat folder `libraries/`)

## Library yang dipakai

- LiquidCrystal_I2C 1.1.2 — lihat `libraries/LiquidCrystal_I2C.zip`
