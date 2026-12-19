# Sonar Radar v5 (ESP32-C6 SuperMini، ESP-IDF 5.5)

رادار سونار با سروو + HC-SR04/HY-SRF05، دو مود کار، وب‌UI روی خود ESP، LED RGB، بازر، **OLED با ۳ دکمه**، **سنسور دما (LM35 یا دمای دستی)** و **آدرس `sonar.local`**.
پروژه آموزشی است. شماتیک سیم‌کشی: `docs/schematic.svg`

## تغییرات نسبت به v4
| | |
|---|---|
| DHT22 حذف شد | فقط **Manual / LM35** مانده؛ کد `dht22.c`، پایه‌ی `PIN_DHT22` (GPIO5)، فیلد `hum` در status و ردیف/کاشی رطوبت در وب و OLED همه حذف شدند. |
| بدون `#if` | سوییچ‌های زمان build حذف شدند: `SENSOR_MODEL` (انتخاب مدل سنسور؛ فقط offset پیش‌فرض را عوض می‌کرد)، `ENABLE_QR_PRINT` و `#if` کالیبراسیون ADC. حالا یک رفتار ثابت دارید: offset پیش‌فرض `-0.8` (همان مقدار حالت قبلی v4)، QR همیشه چاپ می‌شود. |
| mutex سونار | `sonar_sensor_acquire/release` فقط برای DHT22 بود و حذف شد. |
| وب‌UI | دکمه‌ی DHT22 و کاشی Humidity برداشته شد؛ نوار HUD پنج کاشی دارد. |
| شماتیک | DHT22، مقاومت R4 و خازن C5 برداشته شدند (C6→C5، C7→C6) و ارتفاع بوم SVG اصلاح شد تا فهرست قطعات بریده نشود. |
| NVS | مقدار magic به `SNR5` تغییر کرد (شماره‌ی منبع دما عوض شده)، پس تنظیمات ذخیره‌شده‌ی v4 یک بار نادیده گرفته می‌شود. |

بقیه‌ی پروژه (tracker، API، منوی OLED، Wi-Fi، mDNS) همان v4 است.

## تغییرات v4 نسبت به v3
| | |
|---|---|
| جبران دما | سه منبع (در v5 دو منبع): **Manual / LM35**؛ قابل انتخاب از وب و OLED، ذخیره در NVS. اگر سنسور خراب شد، مقدار دستی استفاده می‌شود. |
| mDNS | `http://sonar.local` (هم در حالت شبکه خارجی، هم در AP) |
| OLED SSD1306 128×64 | صفحه رادار، صفحه Info، صفحه Network و منوی تنظیمات با ۳ دکمه |
| وب‌UI | انگلیسی و LTR، سه تب: **Scan / Sensors / Device**، نام‌گذاری ساده‌تر |
| امنیت | SSID/رمز وای‌فای شخصی از `app_config.h` حذف شد |
| ماژولار | کامپوننت‌های جدید: `temp_sensor`، `ssd1306`، `buttons`، `oled_ui`، `net_discovery` |

تنظیمات ذخیره‌شده‌ی نسخه‌های قبل در NVS نادیده گرفته می‌شود (ساختار blob یا مقدار magic عوض شده) و پیش‌فرض‌ها برمی‌گردند.

## ساخت و فلش
```bash
. ~/esp/esp-idf/export.sh
rm -f sdkconfig
idf.py set-target esp32c6
idf.py build            # بار اول اینترنت لازم است (qrcode و mdns دانلود می‌شوند)
idf.py -p /dev/ttyACM0 flash monitor
```
اگر وای‌فای خارجی تنظیم نشده یا وصل نشد: `SonarTest` / `12345678` ← http://192.168.4.1 (یا http://sonar.local)

## پین‌ها (همه در `main/app_config.h`)
| قطعه | پایه |
|---|---|
| HC-SR04 TRIG / ECHO | GPIO0 / GPIO1 (ECHO از تقسیم‌کننده 1k/2k) |
| بازر پسیو | GPIO2 |
| LM35 (OUT ← 1k ← پایه، + ۱۰۰nF به GND) | GPIO3 (ADC) |
| سروو MG90S | GPIO4 |
| OLED SDA / SCL | GPIO6 / GPIO7 (آدرس 0x3C) |
| LED RGB داخلی | GPIO8 |
| دکمه‌ها PREV / NEXT / OK (به GND) | GPIO18 / GPIO19 / GPIO20 |

> پین‌های دکمه‌ها را با چاپ روی برد خودتان چک کنید؛ پین‌اوت SuperMini بین سازنده‌ها فرق دارد. هر پین آزاد دیگری هم جواب می‌دهد.
> LM35 باید با **5V** تغذیه شود (حداقل ۴ ولت). خروجی‌اش زیر ~1.1V می‌ماند و برای ADC امن است.

## دکمه‌ها و OLED
| | PREV | NEXT | OK |
|---|---|---|---|
| صفحات (Radar / Info / Network / QR) | صفحه قبل | صفحه بعد | کلیک: Start/Stop (در صفحه‌ی QR: کد بعدی)، نگه‌داشتن: منو |
| منو | بالا | پایین | کلیک: انتخاب/تأیید، نگه‌داشتن: خروج |
| ویرایش عدد | کم | زیاد (نگه‌داشتن = تکرار) | تأیید |

آیتم‌های منو: RUN، MODE، RECALIBRATE، RANGE، THRESHOLD، TOLERANCE، SCAN STEP، TEMP SOURCE، MANUAL TEMP، SOUND، LED، DISPLAY OFF، EXIT MENU.
اولین کلید بعد از خاموش شدن نمایشگر فقط آن را روشن می‌کند. تغییرات منو ذخیره می‌شود و وب‌UI هم همزمان به‌روز می‌شود.

### صفحه‌ی QR
با **OK** بین کدها می‌چرخی (بالا‌راست شماره‌ی کد مثل `2/3` نوشته می‌شه):
1. **Wi-Fi** (فقط در حالت AP): اتصال به `SonarTest` با رمزش
2. **sonar.local**: `http://sonar.local`
3. **IP**: `http://<IP>`، در همه‌ی شبکه‌ها و گوشی‌ها کار می‌کنه

در شبکه‌ی خارجی فقط ۲ و ۳ هست. اگه گوشی‌ت (مثلاً اندروید) `.local` را باز نکرد، QR شماره‌ی ۳ را بخوان. QR با زمینه‌ی روشن و ماژول تیره رسم می‌شه تا دوربین گوشی راحت بخونه. SSID/رمز AP از `main.c` به `oled_ui` داده می‌شه.

## نام‌ها (v3 ← v4، در v5 تغییری نکرده)
| قبل (کلید API) | نام در UI | توضیح |
|---|---|---|
| gate | Tolerance | حداکثر پرش فاصله بین دو قرائتِ تأییدکننده |
| thr | Threshold | چقدر نزدیک‌تر از پس‌زمینه یعنی «هدف» |
| sw | Track window | عرض جست‌وجو دور هدف |
| tstep / step | Track step / Scan step | گام زاویه |
| lost | Lost after | تعداد جاروب بدون هدف تا «گم شدن» |
| settle | Servo settle | مکث بعد از حرکت سروو |
| off | Offset | تصحیح فاصله |
| temp | `temp` = دمای اعمال‌شده، `tman` = دمای دستی | |
وضعیت‌ها: Stopped / Calibrating / Scanning / Tracking / Target lost / Watching / Object found. مودها: **Radar** و **Detect**.
کلیدهای JSON عمداً کوتاه ماندند تا سازگاری حفظ شود.

## API
`GET /api/status | start | stop | recal | mode?m=radar|detect | set?thr=&gate=&sw=&step=&tstep=&rng=&off=&lost=&settle= | servo?a= | audio?freq=&mute= | beep?f=&ms= | led?on= | wifi_forget`، `POST /api/wifi`، WebSocket روی `/ws`.
جدید: `GET /api/temp?src=manual|lm35[&manual=<°C>]`، `GET /api/display?sleep=<ثانیه>`. (`/api/set?temp=` هنوز کار می‌کند و دمای دستی را تنظیم می‌کند.)
فیلدهای status: `tsrc, tman, tlive, dsleep, host` (فیلد `hum` در v5 حذف شد).

## ساختار
```
main/                  main.c (سیم‌کشی)، app_config.h (پین‌ها و پیش‌فرض‌ها)، app_events.c (چسب بین ماژول‌ها)
components/
  servo_ctrl/ sonar_sensor/ tracker/ rgb_led/ buzzer/ wifi_manager/ app_settings/ web_ui/   (مثل v3)
  temp_sensor/         Manual / LM35 (lm35.c)، callback هنگام تغییر دما
  ssd1306/             درایور I2C + فریم‌بافر + فونت 5x7 و ابزار رسم
  buttons/             ۳ دکمه با debounce؛ رویداد CLICK / LONG / REPEAT
  oled_ui/             صفحه رادار، Info، Network، منو
  net_discovery/       mDNS
```
قانون ماژولار: هیچ کامپوننتی به `web_ui` یا `oled_ui` وابسته نیست جز `app_settings`، `app_events` و `main`. `oled_ui` فقط از طریق callback `on_change` خبر می‌دهد.

## نکات فنی
- LM35 با ADC کالیبره و میانگین ۶۴ نمونه خوانده می‌شود. برای تصحیح، `LM35_OFFSET_C` را بعد از مقایسه با یک دماسنج مرجع تنظیم کنید.
- mDNS روی ویندوز ۱۰+، macOS، iOS و لینوکس (Avahi) کار می‌کند؛ بعضی مرورگرهای اندروید `.local` را نمی‌شناسند، از IP استفاده کنید.
- این نسخه روی سخت‌افزار تست نشده است. اولین بوت را با سریال مانیتور ببینید.

## License

Apache-2.0. See [LICENSE](LICENSE).
