# 3DCRAFT Tools — M5StickS3 Firmware

فيرموير متعدد الاستخدام للـ **M5StickS3** (ESP32-S3-N8R8)، بقائمة أدوات تختار منها بالأزرار.
By **Faisal / 3DCRAFT** · Al-Bdair, Iraq.

![board](https://img.shields.io/badge/board-M5StickS3-blue) ![lib](https://img.shields.io/badge/lib-M5Unified-green) ![version](https://img.shields.io/badge/version-2.0-orange)

---

## 🔧 الأدوات (Tools)

| # | Tool | الوصف |
|---|------|-------|
| 1 | **WiFi Scan** | مسح الشبكات: الإشارة، القناة، نوع الحماية |
| 2 | **Net Watch** | مراقبة شبكتك وكشف الشبكة المكرّرة (Evil Twin) وتغيّر الحماية |
| 3 | **Net Test** | فحص الاتصال والإنترنت مع قياس زمن الاستجابة (ms) |
| 4 | **IR Remote** | ريموت أشعة تحت حمراء (Samsung / LG / Sony / NEC) |
| 5 | **Motion IMU** | قراءات التسارع والجايروسكوب (BMI270) |
| 6 | **Level** | ميزان ماء رقمي + زوايا الميلان |
| 7 | **Timer** | مؤقت تنازلي مع صفير عند الانتهاء |
| 8 | **Recorder** | تسجيل صوت 4 ثوانٍ وتشغيله |
| 9 | **Sys Info** | معلومات الجهاز: الشريحة، الذاكرة، MAC، البطارية |

## 🎮 الأزرار (Controls)

- **A (الزر الأمامي / KEY1):** اختيار / تنفيذ
- **B (الزر الجانبي / KEY2):** التالي (بالقائمة) / رجوع (داخل الأداة)
- بأداتي **IR** و **Timer**: الرجوع بالضغط المطوّل على B

## 📦 المكتبات المطلوبة (Libraries)

- [M5Unified](https://github.com/m5stack/M5Unified) (0.2.12+)
- [IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266)

## ⚙️ إعدادات البورد (Arduino / ArduinoDroid)

| Setting | Value |
|---------|-------|
| Board | ESP32S3 Dev Module |
| PSRAM | OPI PSRAM |
| Flash Size | 8MB |
| USB CDC On Boot | Enabled |
| Partition Scheme | Huge APP (3MB) |

## 📌 الدبابيس (Pins — from device label)

- IR TX: **G46** · IR RX: G42
- Buttons: KEY1 **G11** · KEY2 **G12**
- Display ST7789P3 · IMU BMI270

## 🚀 التفليش (Flashing)

1. عدّل `WIFI_SSID` و `WIFI_PASS` بأول الكود (لأداة Net Test).
2. ترجم الكود (Compile) وصدّر ملف `.bin`.
3. ادخل وضع BOOT: اضغط الزر الأمامي واربط الـ USB.
4. فلّش بـ **ESPFlash** على العنوان `0x10000`، أو ارفع مباشرة من ArduinoDroid عبر USB OTG.

---

## ⚠️ Notice

أداة IR تُستخدم لأجهزتك الخاصة فقط. هذا الفيرموير يراقب الشبكات بشكل **سلبي (receive-only)** ولا يحتوي على أي أدوات هجوم.

## License

MIT License — see [LICENSE](LICENSE).
