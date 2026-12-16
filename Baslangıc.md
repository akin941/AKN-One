# AKN ONE — Project Initialization & V1 Development Directive

## 1. Proje tanımı

AKN ONE, ESP32 tabanlı kompakt, taşınabilir ve modüler bir **saldırı odaklı siber güvenlik test cihazıdır (cyberdeck)**. Kablosuz ağlar, RFID/NFC sistemleri, Bluetooth cihazları ve yerel network altyapılarını test etmek için kapsamlı saldırı araçları sunar.

AKN ONE uzun vadede özel PCB üzerinde çalışan, bataryalı, profesyonel bir penetration testing aracı olacaktır. Flipper Zero'dan ilham alır ancak kendi firmware mimarisini, uygulama sistemini ve donanım yönetimimizi geliştireceğiz.

Project name: AKN ONE
Firmware name: AKN OS
Repository name: https://github.com/akin941/AKN-One
CLI name: aknctl (future scope)
Desktop application name: AKN Studio (future scope)

## 2. Repository politikası

İlk olarak mevcut STARK ONE repository'sini(yani bu klasör, github üzerinden değil) kapsamlı şekilde incele.

- Mevcut firmware mimarisini analiz et.
- Git geçmişini incele.
- Tamamlanmış görevleri ve sürümleri belirle.
- Mevcut mimari kararları incele.
- Donanım profillerini incele.
- CI/CD yapılandırmalarını incele.
- Test altyapısını incele.
- Çalışan ve tamamlanmamış özellikleri belirle.
- Teknik borçları tespit et.

Orijinal STARK ONE repository'sini değiştirme, silme veya yeniden adlandırma.

AKN ONE için bağımsız bir repository oluşturdum https://github.com/akin941/AKN-One. Mevcut kaynak kodunu ve gerekli geliştirme geçmişini koru. Orijinal repository ile yanlışlıkla push veya merge yapılmasını önle.

Yeni repository içerisinde proje isimlendirmelerini, CI yapılandırmalarını, dokümantasyonu, ürün tanımlarını ve ekran üzerindeki markalamayı AKN ONE olarak güncelle.

Çalışan firmware'i gereksiz yere baştan yazma.

## 3. Mevcut fiziksel donanım

Kullanıcının mevcut çalışan breadboard prototipi:

- ESP32-S3 N16R8
- 16 MB flash
- 8 MB PSRAM
- GMT130-V1.0 1.3 inch 240×240 ST7789 SPI TFT ekran
- Dört yön butonu
- OK butonu
- BACK butonu
- Buzzer
- Heartbeat LED

Bu prototip kullanıcı tarafından fiziksel olarak çalıştırılmıştır.

Mevcut GPIO atamalarını repository üzerinden doğrula. Kullanıcı onayı veya doğrulanmış teknik gereksinim olmadan çalışan pin atamalarını değiştirme.

Ek mevcut donanımlar:

- 1 adet yedek ESP32-S3 N16R8
- 1 adet harici antenli ESP32-U
- 2 adet ESP32-C3 Super Mini
- MFRC522 / RC522 RFID okuyucu
- RFID test kartları ve anahtarlıklar
- HW-203 SPI SD kart modülü
- IR kumanda alıcı modülü
- IR LED / verici
- 2 adet Flying Fish IR engel sensörü
- CP2102 USB-TTL
- Dijital multimetre
- Breadboard güç modülleri
- LM2596 güç modülleri
- Dirençler
- Kondansatörler
- BC337-40 transistörler
- Jumper kablolar
- Breadboard ve pertinakslar

Donanımın tam modeli veya pinout bilgisi doğrulanmamışsa tahminde bulunarak fiziksel bağlantı yapma.

Flying Fish engel sensörünü IR kumanda alıcısıyla karıştırma.

ST7789 ekranı TFT olarak tanımla; OLED olarak tanımlama.

## 4. Sürüm stratejisi

Projeyi aşamalı olarak geliştir.

### V1 — Existing Hardware Edition

Yalnızca mevcut donanımlar kullanılacaktır.

Yeni donanım satın alınmasını zorunlu kılan hiçbir özellik V1 kabul kriteri olamaz.

V1 hedefleri:

- Kararlı temel firmware
- Profesyonel kullanıcı arayüzü
- Modüler uygulama mimarisi
- **Wi-Fi saldırı araçları** (deauth, evil twin, packet injection, monitor mode)
- **Bluetooth saldırı araçları** (BLE spam, connection flood, traffic capture / eavesdropping analysis)
- **RFID/NFC saldırı araçları** (card cloning, emulation, Mifare Classic attacks)
- **Network saldırı araçları** (ARP spoofing, DNS spoofing, DHCP starvation)
- **RF jamming araçları** (2.4GHz channel jamming)
- Infrared araçları
- Hardware diagnostics
- Cryptography araçları
- Sistem yönetimi
- Depolama altyapısı
- Yardımcı ESP32 test düğümlerinin değerlendirilmesi

### V2 — Peripheral Expansion

Gelecekte satın alınacak ekran ve çevre birimleriyle genişletilecek.

### V3 — Advanced Hardware

Yeni haberleşme modülleri, ölçüm araçları ve gelişmiş donanım özellikleri eklenecek.

### V4 — Portable Product

Güç yönetimi, batarya, özel PCB, cihaz kasası ve fiziksel ürün geliştirme.

V2 ve sonraki sürümlerin kesin kapsamını kullanıcıyla donanım kararları verildikten sonra oluştur.

Gelecekteki sürümleri şimdiden uygulamaya başlama.

## 5. Teknik standartlar

Mevcut proje kararlarıyla uyumlu olduğu doğrulandıktan sonra aşağıdaki standartları koru:

- ESP-IDF
- ESP-IDF v6.1 pinned toolchain
- C11
- CMake
- FreeRTOS
- Modular firmware architecture
- Component-based development
- Simulation-first development
- Host-side unit testing
- Hardware abstraction
- Reproducible builds
- Automated CI/CD
- Hardware-in-the-loop testing

Ücretli Wokwi hizmetini zorunlu bağımlılık haline getirme.

Mümkün olduğunda host-side testler, QEMU ve mevcut ücretsiz simülasyon altyapısını kullan.

Yeni bağımlılıkları gerekçesiz ekleme.

Kütüphanelerin lisanslarını kontrol et.

## 6. Firmware mimarisi

Mevcut mimariyi inceleyerek aşağıdaki katmanları oluştur veya mevcut karşılıklarını geliştir:

### AKN Core

- Application Manager
- Application Lifecycle
- Event Bus
- Resource Manager
- Module Manager
- Capability Registry
- System Monitor
- Error Manager
- Watchdog Integration

### Hardware Abstraction Layer

- GPIO
- SPI
- I2C
- UART
- RMT
- ADC
- PWM
- USB

### Drivers

- ST7789
- ILI9341 future profile
- Buttons
- Buzzer
- LED
- MFRC522
- Infrared
- SD storage

### Services

- Logging
- Settings
- Storage
- Notifications
- Networking
- Bluetooth
- Security
- Diagnostics

### Application Framework

- Application registration
- Application metadata
- Application initialization
- Application start
- Application stop
- Resource acquisition and release
- Event handling
- Cancellation
- Error handling
- Capability checking

Uygulamaların donanım kaynaklarını kontrolsüz şekilde doğrudan kullanmasına izin verme.

Her uygulamanın kapanırken kullandığı kaynakları serbest bırakmasını sağla.

Uzun süren işlemlerin kullanıcı arayüzünü kilitlemesine izin verme.

## 7. AKN OS kullanıcı arayüzü

240×240 ekran için profesyonel, tutarlı, düşük kaynak tüketimli bir arayüz oluştur.

Mevcut altı butonlu kontrol sistemini koru.

Temel arayüz özellikleri:

- AKN ONE boot screen
- Ana menü
- İkon tabanlı uygulama kategorileri
- Alt menüler
- Durum çubuğu
- Bağlantı göstergeleri
- Sistem bildirimleri
- Hata mesajları
- Progress indicators
- List views
- Confirmation dialogs
- Scrollable content
- Signal graphs
- Theme support
- Text input
- Virtual keyboard
- Back navigation
- Long-press support
- Button debounce
- Screen brightness control, donanım destekliyorsa

Ana menü kategorileri:

1. Wi-Fi Attacks
2. Network Attacks
3. Bluetooth Attacks
4. RFID / NFC Attacks
5. Infrared
6. RF Jamming
7. Hardware
8. Crypto
9. Security Lab
10. Files
11. System
12. Settings

Ekran çözünürlüğüne bağımlı sabit koordinatları sistem genelinde dağıtma.

240×240 mevcut ekran ve gelecekteki 240×320 ILI9341 ekran için ayrı display profile desteği oluştur.

Gelecekte dokunmatik giriş eklenebilecek bir input abstraction tasarla.

Sırf modern görünsün diye çalışan mevcut UI sistemini gereksiz şekilde değiştirme. LVGL kullanımını teknik gereksinimlere ve ölçümlere göre değerlendir.

## 8. V1 uygulama kataloğu

Aşağıdaki özellikleri donanım desteğine göre uygulanabilirlik açısından değerlendir.

### Wi-Fi Attacks Toolkit

- **Wi-Fi Scanner** — AP'leri tarama, sinyal gücü analizi
- **Deauthentication Attack** — Hedef istemci/AP'ye deauth frame gönderimi
- **Evil Twin / Evil Portal** — Sahte AP oluşturma, captive portal simülasyonu
- **Packet Injection** — Monitor mode'da paket enjeksiyonu
- **Monitor Mode Scanner** — Tüm kanallardaki trafiği dinleme
- **PMKID Capture** — WPA/WPA2 PMKID hash yakalama
- **WPS PIN Brute Force** — WPS destekli AP'lerde PIN kırma
- **ARP Spoofing / Poisoning** — Yerel network'te ARP spoofing
- **DNS Spoofing** — DNS yanıtlarını manipüle etme
- **DHCP Starvation** — DHCP sunucusunu tükenmeye zorlama
- **Channel Analyzer** — Kanal kullanımı ve trafik yoğunluğu analizi
- **RSSI Meter / History** — Sinyal gücü ölçümü ve geçmişi
- **Security Configuration Viewer** — AP güvenlik ayarlarını inceleme

### Network Attacks Toolkit

- **Ping Sweep** — Ağ taraması, canlı host tespiti
- **Port Scanner** — TCP/UDP port taraması
- **ARP Table Viewer** — ARP tablosu inceleme
- **MAC Address Spoofing** — MAC adresi değiştirme
- **IP Configuration** — IP yapılandırması ve yönetimi
- **DNS Lookup / Reverse DNS** — DNS sorguları
- **Subnet Calculator** — Subnet hesaplama
- **HTTP Client** — Test amaçlı HTTP istekleri
- **TLS Certificate Inspector** — TLS sertifikası inceleme
- **Connectivity Monitor** — Bağlantı durumu izleme

### Bluetooth Attacks Toolkit

- **BLE Scanner** — BLE cihazlarını tarama ve analiz
- **BLE Spam / Flooding** — Reklam paketleriyle flooding saldırısı
- **Connection Flood** — Hedef cihaza bağlantı bombardımanı
- **BLE Traffic Capture** — BLE trafiğini yakalama ve analiz etme
- **Advertisement Viewer** — BLE reklam verilerini inceleme
- **BLE Device Information** — Cihaz bilgisi toplama
- **RSSI Meter** — Sinyal gücü ölçümü
- **GATT Explorer** — GATT servis ve özelliklerini keşfetme

### RFID / NFC Attacks Toolkit

- **Tag Detection & Info** — Kart tespiti, UID okuma
- **Mifare Classic Read/Write** — Mifare Classic kart okuma/yazma
- **Card Cloning** — Kart kopyalama (UID ve veri)
- **Card Emulation** — Klonlanan kartı taklit etme
- **Nested Authentication Attack** — Mifare Classic nested authentication (key recovery)
- **UID Spoofing** — UID sahteleştirme
- **NDEF Read/Write** — NDEF veri okuma/yazma
- **Tag Type Identification** — Kart tipi tespiti

MFRC522'nin gerçek donanım sınırlarını belirle. Desteklenmeyen protokolleri veya kart özelliklerini destekleniyormuş gibi gösterme.

### Infrared Toolkit

- IR Receiver & Protocol ID
- Signal Viewer & Pulse Duration
- Remote Control (own devices)
- Remote Profile Manager
- IR Hardware Diagnostics

Mevcut alıcı ve vericinin modelini doğrulamadan sürücü uyumluluğu iddia etme.

### RF Jamming Toolkit

- **2.4GHz Channel Jamming** — Belirli kanalda jamming sinyali gönderimi
- **Channel Hopping Jammer** — Kanal atlama ile geniş bant jamming
- **Jamming Pattern Generator** — Farklı jamming desenleri oluşturma
- **RSSI Impact Monitor** — Jamming'in sinyal gücüne etkisini ölçme

ESP32'nin geniş bant SDR veya profesyonel spektrum analizörü olmadığını açıkça dokümante et.

### Hardware Toolkit

- UART Console for authorized test hardware
- I2C Device Discovery
- GPIO Monitor & Test
- ADC Monitor
- PWM Test
- Frequency Measurement
- Hardware Self-Test
- Peripheral Information
- USB Device Information, where supported

Harici devrelerle çalışırken lojik seviyeler ve giriş gerilimi sınırlarını dokümante et.

### Crypto Toolkit

- MD5 Calculator (educational/legacy)
- SHA-256 / SHA-512 Calculator
- HMAC Calculator
- Password Generator
- Random Bytes Generator
- Base64 Encoder / Decoder
- HEX / ASCII Converter
- File Integrity Checker

Kriptografik rastgelelik için platformun güvenli rastgele sayı üretim altyapısını kullan.

### Security Lab

Saldırı senaryolarını test etmek ve savunma mekanizmalarını doğrulamak için kontrollü laboratuvar ortamı:

- Deauthentication Event Detection & Simulation
- Wireless Disconnection Monitor
- RF Interference Detection & Jamming Visualization
- Rogue Access Point Awareness & Creation
- Captive Portal Demonstration (Evil Twin)
- NFC Authentication Education & Card Emulation Testing
- Access Control Concepts & Bypass Testing
- Wireless Security Configuration Audit
- Security Event Logger & Reports

Güvenlik laboratuvarlarının eğitim senaryolarını sentetik veriler ve açıkça yapılandırılmış test cihazları üzerinden doğrula.

### Files

- File Browser
- Text File Viewer
- File Information
- Storage Information
- Log Export
- Delete Confirmation
- Storage Diagnostics

Mevcut HW-203 modülü ve SD kartın kullanılabilirliğini doğrula. SD kart henüz yoksa mevcut internal-flash storage test double yaklaşımını koru.

### System

- CPU Information
- Internal RAM Monitor
- PSRAM Monitor
- Flash Information
- Uptime
- Task Diagnostics
- Module Manager
- System Logs
- Firmware Version
- Hardware Self-Test
- Restart
- Safe Mode
- Error History

### Settings

- Display Settings
- Sound Settings
- Input Settings
- Theme Settings
- Network Settings
- Storage Settings
- Module Settings
- Developer Settings
- Factory Reset with confirmation

## 9. Çoklu mikrodenetleyici stratejisi

Elimizde bulunan ESP32-U ve iki ESP32-C3 kartı yardımcı donanım veya bağımsız laboratuvar düğümü olarak değerlendirilebilir.

Ancak bütün mikrodenetleyicileri ilk aşamada cihaz içerisine entegre etme.

Önce ana ESP32-S3 üzerinde yapılabilecek özellikleri tamamla.

Yardımcı mikrodenetleyicilerin gerçekten gerekli olduğu durumları belirle.

Değerlendirilecek kullanım alanları:

- BLE test peripheral
- Controlled telemetry node
- Connectivity test node
- Sensor node
- Wireless observation
- Independent hardware diagnostics

Gereksiz donanım karmaşıklığından kaçın.

Yardımcı modül eklenmesi gerekiyorsa sürüm uyumluluğu, bağlantı sağlığı, capability discovery, timeout ve hata yönetimi tasarla.

## 10. Resource management

Her yeni uygulamada aşağıdaki kaynakları değerlendir:

- GPIO availability
- SPI ownership
- I2C ownership
- UART ownership
- Internal RAM consumption
- PSRAM consumption
- Flash partition usage
- FreeRTOS task usage
- Stack usage
- CPU load
- Radio coexistence
- Storage availability

Aynı kaynağı kullanan uygulamalar arasında kontrolsüz çakışma oluşmamalı.

Donanım mevcut değilse uygulama çökmemeli.

Uygulama desteklenmiyorsa kullanıcıya açık bir unavailable mesajı göster.

## 11. Test ve kalite politikası

Her uygulama için uygun testler oluştur.

- Unit tests
- Integration tests
- Driver tests
- Mock hardware tests
- Resource contention tests
- Memory leak checks
- Invalid input tests
- Timeout tests
- Application lifecycle tests
- UI navigation tests
- Storage failure tests
- Hardware disconnection tests
- Recovery tests

CI başarısı fiziksel donanım doğrulaması anlamına gelmez.

Fiziksel olarak doğrulanmayan özellikleri doğrulanmış olarak raporlama.

Her özelliği aşağıdaki durumlardan biriyle işaretle:

- PLANNED
- IMPLEMENTED
- HOST_VERIFIED
- SIM_VERIFIED
- HIL_VERIFIED
- BLOCKED

## 12. PCB hazırlığı

V1 aşamasında PCB üretimine geçme.

Ancak gelecekteki PCB tasarımı için aşağıdaki kayıtları düzenli tut:

- GPIO allocation table
- Pin reservation table
- Bus topology
- Voltage requirements
- Peripheral current requirements
- Module dimensions
- Connector requirements
- Hardware compatibility matrix
- Power budget
- Known hardware limitations

V1 donanımı doğrulanmadan nihai PCB şeması üretme.

## 13. Dokümantasyon

Mevcut dokümantasyon yapısını inceleyerek eşdeğer dosyaları güncelle veya eksik olanları oluştur.

- README.md
- PROJECT_STATE.md
- ROADMAP.md
- ARCHITECTURE.md
- HARDWARE_INVENTORY.md
- HARDWARE_PROFILES.md
- PIN_MAP.md
- CAPABILITY_MATRIX.md
- V1_REQUIREMENTS.md
- TEST_STRATEGY.md
- HIL_TEST_PLAN.md
- BILL_OF_MATERIALS.md
- DECISIONS.md
- CHANGELOG.md
- SECURITY.md
- BACKLOG.md

Aynı bilgilerin birden fazla dosyada kontrolsüz tekrar edilmesini önle.

Tek bir authoritative source yaklaşımı kullan.

## 14. Agent çalışma politikası

OpenCode ortamında mevcutsa bağımsız alt ajanlar kullan.

Önerilen uzmanlıklar:

- Firmware Architecture Agent
- Embedded Driver Agent
- UI/UX Agent
- Networking Agent
- Hardware Validation Agent
- QA and Testing Agent
- Documentation Agent
- Code Review Agent

Görev bağımlılıklarını belirle.

Bağımsız görevleri paralel yürüt.

Aynı dosyalar üzerinde çakışan düzenlemeleri önle.

Her görev için:

- Task ID
- Objective
- Scope
- Dependencies
- Acceptance criteria
- Implementation
- Tests
- Review
- Evidence
- Status

tanımla.

Kabul kriterleri ve gerekli CI kontrolleri başarılı olduğunda, izin verilen repository içerisinde otonom merge, branch cleanup ve sonraki göreve geçiş politikası uygulanabilir.

Fiziksel doğrulama, donanım satın alma, geri döndürülemez güvenlik yapılandırmaları veya gerçek owner kararları gerektiren işlemlerde dur.

Test başarısızlıklarını gizleme.

## 15. İlk yürütme sırası

Şimdi aşağıdaki sırayla çalış:

1. Mevcut STARK ONE projesini keşfet.
2. Repository durumunu ve çalışma ortamını doğrula.
3. Mevcut firmware'i build et.
4. Mevcut testleri çalıştır.
5. Başlangıç durumunu kaydet.
6. AKN ONE için bağımsız repository oluştur.
7. Proje markalamasını güncelle.
8. Donanım envanterini kaydet.
9. Mevcut GPIO haritasını doğrula.
10. Mevcut mimariyi hedef mimariyle karşılaştır.
11. V1 capability matrix oluştur.
12. V1 gereksinimlerini ve kabul kriterlerini oluştur.
13. V1 geliştirme backlog'unu oluştur.
14. Görevleri bağımlılıklarına göre sırala.
15. Host ve simülasyon test stratejisini doğrula.
16. Gerekli fiziksel doğrulama görevlerini ayrı listele.
17. İlk uygulanabilir geliştirme görevlerine başla.

Sadece plan hazırlayıp durma. Güvenli ve geri alınabilir geliştirme görevlerini uygulamaya başla.

Mevcut çalışan prototipi bozma.

Yeni donanım gerektiren özellikleri sonraki sürümlere ertele.

## 16. İlk rapor

İlk analiz tamamlandığında aşağıdaki bilgileri raporla:

- Original repository status
- New repository status
- Current build status
- Current CI status
- Existing implemented features
- Existing architecture assessment
- Hardware inventory
- V1 capability matrix
- V1 planned applications
- Unsupported hardware capabilities
- V1 implementation milestones
- Critical blockers
- Required owner decisions
- First implementation results

Projenin temel ilkeleri:

Reliability first.
Modularity first.
Hardware compatibility first.
Security by design.
Evidence-based verification.
No unnecessary hardware purchases.
No unnecessary complexity.

Project: AKN ONE
Firmware: AKN OS
Target release: V1 — Existing Hardware Edition