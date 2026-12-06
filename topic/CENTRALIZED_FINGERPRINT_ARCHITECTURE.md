# ATOMIC ACCESS — Centralized Fingerprint Architecture

> **Dokumen konteks proyek**  
> Status: rancangan arsitektur yang disepakati; belum seluruhnya diimplementasikan atau divalidasi pada perangkat fisik.  
> Terakhir diperbarui: 2026-12-06  
> Firmware baseline: `v1.9.5-hybrid-mqtt`

Dokumen ini menjadi sumber konteks untuk pengembangan sistem fingerprint terpusat ATOMIC ACCESS. Baca dokumen ini sebelum mengubah arsitektur enrollment, distribusi template, sinkronisasi, atau autentikasi fingerprint.

---

## 1. Tujuan dan prinsip utama

ATOMIC ACCESS menggunakan autentikasi fingerprint lokal pada setiap unit ATOM, sementara pengelolaan operator dan hak akses dilakukan terpusat melalui ATOMIC-DASHBOARD.

Prinsip desain:

1. **Server adalah sumber kebenaran (source of truth)** untuk operator, template, assignment, dan versi konfigurasi akses.
2. **Pencocokan fingerprint dilakukan di sensor R503 pada ATOM**, bukan di server.
3. **Template hanya didistribusikan ke perangkat yang mendapat assignment** operator tersebut.
4. **ATOM tetap dapat melakukan autentikasi ketika offline** menggunakan template yang sudah tersimpan di sensor lokal.
5. **MQTT digunakan untuk notifikasi/perintah dan ACK**, bukan untuk mengirim payload template biner.
6. **HTTPS digunakan untuk mengambil manifest dan data template** dari server.
7. ESP32 pada perangkat adalah **client/outbound**, bukan HTTP server yang harus dapat diakses dari internet.
8. Operasi sinkronisasi harus idempotent, dapat dilanjutkan setelah restart, dan tidak boleh merusak data fingerprint valid yang sudah ada.

## 2. Keputusan yang sudah disepakati

| Area | Keputusan |
|---|---|
| Jumlah jari per operator | Dua jari, masing-masing menjadi template terpisah |
| Enrollment | Menggunakan perangkat enrollment khusus: ESP32 + R503 di Admin Room |
| Distribusi | Assigned-only; hanya ATOM yang mendapat assignment menerima template |
| Penyimpanan pusat | Database server menyimpan template fingerprint |
| Penyimpanan lokal | R503 di setiap ATOM menyimpan template untuk matching offline |
| Pengelolaan akses | ATOMIC-DASHBOARD |
| Revocation | Sync-based; pencabutan diterapkan di ATOM saat perangkat kembali online dan berhasil sinkron |
| Peran MQTT | Command/notification, status, dan ACK |
| Transfer template | HTTPS dari server ke perangkat |
| Offline | Autentikasi dan antrean event lokal tetap berjalan tanpa internet |

### Implikasi revocation offline

Jika operator dicabut ketika ATOM sedang offline, server dapat langsung menandai pencabutan sebagai **pending**, tetapi template belum terhapus dari sensor ATOM sampai perangkat menerima dan menerapkan perubahan. Selama periode offline tersebut, ATOM dapat tetap mengenali template lokal. Ini adalah konsekuensi yang diketahui dari kebijakan revocation berbasis sinkronisasi, bukan revocation instan.

Dashboard harus membedakan status seperti `pending_revocation` dan `revoked_on_device`. Jangan menampilkan seolah-olah akses sudah dicabut di perangkat yang belum menerima perubahan.

## 3. Komponen sistem

### 3.1 Enrollment Device

Perangkat khusus di Admin Room, terdiri dari ESP32 dan sensor R503.

Tanggung jawab:

- Menerima perintah dan sesi enrollment dari ATOMIC-DASHBOARD melalui USB Serial.
- Mengambil dua jari operator secara terpisah.
- Membuat template menggunakan prosedur sensor.
- Mengekspor template dari R503 dan mengirimkannya ke browser Dashboard melalui USB Serial.
- Tidak mengelola operator, assignment, akun admin, atau workflow bisnis.
- Membersihkan slot/buffer sementara hanya setelah Dashboard/backend mengonfirmasi template tersimpan dengan benar.

Enrollment Device tidak menentukan ATOM mana yang boleh mengakses operator. Assignment sepenuhnya dikelola di Dashboard/server.

### 3.2 ATOM Device

Setiap unit ATOM memiliki ESP32 dan sensor fingerprint R503.

Tanggung jawab:

- Autentikasi fingerprint secara lokal melalui R503.
- Menyimpan template yang memang ditugaskan ke perangkat tersebut pada library internal sensor.
- Menyimpan mapping antara slot sensor dengan identitas operator/template.
- Menerima notifikasi sinkronisasi MQTT.
- Mengambil manifest dan template melalui HTTPS.
- Mengirim ACK dan status sinkronisasi ke server.
- Menyimpan antrean event akses di LittleFS saat koneksi tidak tersedia.
- Melanjutkan autentikasi offline.

### 3.3 Server / Homelabs

Komponen server yang direncanakan:

- ATOMIC-DASHBOARD: Laravel 12.
- MariaDB: database operator, template, assignment, perangkat, dan status sinkronisasi.
- Mosquitto: broker MQTT.
- HTTPS API: enrollment, manifest, pengambilan template, heartbeat, dan ACK.

ESP32 hanya membuat koneksi keluar menuju server/broker. Tidak diperlukan port inbound publik menuju ESP32. Koneksi Wi-Fi atau 4G dapat berada di balik NAT.

## 4. Alur enrollment dan distribusi

1. Admin membuat atau memilih operator di Dashboard.
2. Dashboard membuat enrollment session.
3. Admin menghubungkan Enrollment Device ke komputer Dashboard melalui USB, lalu memberikan izin port serial di browser.
4. Dashboard mengirim perintah sesi enrollment melalui Web Serial API.
5. Operator melakukan enrollment dua jari; setiap jari di-capture dua kali dan digabung menggunakan `RegModel` menjadi satu template independen.
6. ESP32 mengekspor kedua template dari R503 dan mengirimkannya ke browser melalui USB Serial.
7. Browser mengirim template ke Laravel melalui HTTPS; server memvalidasi sesi, metadata, ukuran, dan hash, lalu menyimpan template secara terenkripsi.
8. Setelah server mengonfirmasi penyimpanan kedua template, Dashboard menawarkan Save Operator atau Save & Assign to ATOM.
9. Admin menetapkan operator ke satu atau beberapa ATOM.
8. Server membuat perubahan desired-state/manifest untuk setiap ATOM yang dituju.
9. Laravel mengirim notifikasi MQTT ke topic khusus perangkat.
10. ATOM menerima notifikasi, lalu meminta manifest terbaru melalui HTTPS.
11. ATOM mengunduh template yang dibutuhkan.
12. ATOM mengimpor template ke R503 lokal dan menyimpannya pada slot sensor.
13. ATOM memverifikasi hasil, memperbarui mapping lokal, lalu mengirim ACK.
14. Server memperbarui status distribusi berdasarkan ACK.
15. Saat operator melakukan autentikasi, R503 lokal melakukan pencocokan tanpa meminta server.

### Alur revocation

1. Admin mencabut assignment/operator dari Dashboard.
2. Server mengubah desired-state untuk ATOM terkait menjadi penghapusan template.
3. Server mengirim notifikasi sync ke topic ATOM tersebut.
4. ATOM mengambil manifest dan menemukan operasi `DELETE`.
5. ATOM menghapus slot sensor yang sesuai menggunakan operasi penghapusan slot spesifik.
6. ATOM memverifikasi bahwa slot sudah tidak terpakai dan memperbarui mapping lokal.
7. ATOM mengirim ACK; server menandai revocation telah diterapkan di perangkat.

**Jangan menggunakan perintah pengosongan seluruh database sensor** untuk mencabut satu operator. Penghapusan harus menargetkan slot yang sesuai.

## 5. MQTT: topic per perangkat

Semua ATOM dapat menggunakan satu broker Mosquitto yang sama. Routing dilakukan menggunakan topic berbeda per perangkat.

Pola topic:

```text
atom/{device_id}/command
atom/{device_id}/sync
atom/{device_id}/ack
atom/{device_id}/status
```

Contoh untuk `ATOM-PC200-001`:

| Arah | Topic | Kegunaan |
|---|---|---|
| Server → ATOM | `atom/ATOM-PC200-001/command` | Perintah perangkat |
| Server → ATOM | `atom/ATOM-PC200-001/sync` | Notifikasi perubahan fingerprint/manifest |
| ATOM → Server | `atom/ATOM-PC200-001/ack` | Hasil command/sinkronisasi |
| ATOM → Server | `atom/ATOM-PC200-001/status` | Status dan heartbeat |

ATOM-001 hanya subscribe ke topic miliknya. ATOM lain tidak perlu menerima pesan ATOM-001. Laravel menentukan topic dari `device_id` pada assignment di database.

Contoh payload notifikasi:

```json
{
  "command_id": "cmd-20261206-00001",
  "command": "FINGERPRINT_SYNC",
  "device_id": "ATOM-PC200-001",
  "target_version": 18,
  "issued_at": "2026-12-06T10:00:00Z",
  "expires_at": "2026-12-06T10:30:00Z"
}
```

Contoh ACK:

```json
{
  "command_id": "cmd-20261206-00001",
  "device_id": "ATOM-PC200-001",
  "status": "SUCCESS",
  "applied_version": 18,
  "added": 2,
  "deleted": 0,
  "failed": 0
}
```

Ketentuan:

- Gunakan QoS 1 untuk notifikasi sinkronisasi dan ACK, dengan penanganan duplikasi.
- Setiap command memiliki `command_id` unik dan diproses secara idempotent.
- Jangan mengandalkan MQTT retained message untuk menjalankan command lama.
- MQTT notification adalah pemicu/wake-up; **manifest server tetap menjadi sumber kebenaran**.
- Saat reconnect, ATOM wajib memeriksa manifest walaupun tidak menerima notifikasi MQTT saat offline.
- Persistent session dapat membantu menyimpan pesan QoS saat offline, tetapi bukan satu-satunya mekanisme pemulihan.
- Terapkan MQTT TLS dan ACL. Setiap ATOM memakai kredensial unik dan hanya boleh subscribe/publish ke topic miliknya. Akun service Laravel boleh publish ke topic perangkat sesuai kewenangannya.
- Pemeriksaan `device_id` pada payload saja bukan mekanisme keamanan yang cukup.

## 6. HTTPS API yang direncanakan

Base path:

```text
/api/v1/
```

### Enrollment

| Method | Endpoint | Fungsi |
|---|---|---|
| POST | `/enrollments` | Membuat sesi enrollment |
| GET | `/enrollments/{id}` | Melihat status sesi |
| POST | `/enrollments/{id}/templates` | Mengunggah metadata dan template |
| POST | `/enrollments/{id}/complete` | Menyelesaikan sesi |
| POST | `/enrollments/{id}/cancel` | Membatalkan sesi |

### Assignment

| Method | Endpoint | Fungsi |
|---|---|---|
| POST | `/assignments` | Membuat assignment operator ke ATOM |
| GET | `/devices/{id}/assignments` | Melihat assignment perangkat |
| DELETE | `/assignments/{id}` | Mencabut assignment |
| GET | `/operators/{id}/devices` | Melihat perangkat yang ditugaskan |

### Sinkronisasi perangkat

| Method | Endpoint | Fungsi |
|---|---|---|
| POST | `/devices/{id}/sync/check` | Meminta pemeriksaan sinkronisasi |
| GET | `/devices/{id}/sync/manifest` | Mengambil desired-state/manifest |
| GET | `/devices/{id}/templates/{template_id}` | Mengambil data template |
| POST | `/devices/{id}/sync/ack` | Mengirim hasil sinkronisasi |
| POST | `/devices/{id}/sync/heartbeat` | Mengirim status/heartbeat |

Endpoint di atas adalah rancangan kontrak API, bukan klaim bahwa endpoint tersebut sudah tersedia di Laravel.

### Metadata template

Metadata yang disarankan:

- `operator_code`
- `finger_position`
- `template_format` (contoh: `r503-template`)
- `template_version`
- `sensor_model`
- `sensor_firmware`
- `template_size`
- `sha256`

Template dikirim sebagai data biner terpisah dari metadata. Jika transport mengharuskan JSON, Base64 dapat digunakan sebagai encoding transport, bukan format penyimpanan utama.

## 7. Database: rancangan entitas

Tabel inti yang disarankan:

| Tabel | Peran |
|---|---|
| `operators` | Data operator dan status |
| `fingerprint_templates` | Template per jari, versi, hash, dan status |
| `devices` | Identitas ATOM, versi firmware, status, last seen |
| `access_assignments` | Relasi operator dengan ATOM |
| `device_fingerprint_sync` | Status template pada masing-masing ATOM |
| `enrollment_sessions` | Sesi enrollment |
| `sync_jobs` | Pekerjaan sinkronisasi |
| `device_commands` | Riwayat command dan status |
| `device_sync_states` | Versi desired/applied per perangkat |
| `access_logs` | Log akses |
| `audit_logs` | Audit enrollment, assignment, distribusi, dan pencabutan |

Aturan data:

- Satu operator memiliki dua record template terpisah, satu untuk setiap jari.
- Terapkan unique constraint pada pasangan operator dan posisi jari.
- Slot ID R503 bersifat lokal per sensor, bukan ID global operator.
- Mapping lokal menghubungkan `template_id/operator_code/finger_position` dengan `sensor_slot`.
- Database pusat menyimpan template terenkripsi, bukan gambar fingerprint.
- SHA-256 digunakan untuk memeriksa integritas data, bukan untuk matching fingerprint.
- Simpan versi template dan versi manifest agar perubahan dapat dilacak.

## 8. Format dan operasi template R503

Template R503 adalah data template biometrik biner yang dihasilkan sensor, bukan hash dan bukan gambar mentah.

Perintah/prosedur sensor yang relevan:

| Perintah | Kegunaan |
|---|---|
| `GenImg` | Mengambil citra jari |
| `Img2Tz` | Mengubah citra menjadi karakteristik pada buffer |
| `RegModel` | Menggabungkan dua capture menjadi satu template |
| `Store` | Menyimpan template dari buffer ke slot library sensor |
| `LoadChar` | Memuat template dari slot ke buffer |
| `UpChar` | Mengekspor template dari sensor ke ESP32 |
| `DownChar` | Mengimpor template dari ESP32 ke buffer sensor |
| `Search` | Mencocokkan jari dengan library lokal |
| `ReadIndexTable` | Membaca slot yang terpakai |
| `DeleteChar` | Menghapus slot tertentu |

Catatan penting:

- Dua jari operator berarti dua template independen. Jangan digabung menjadi satu template.
- `DownChar` hanya memindahkan data ke character buffer; `Store` tetap diperlukan untuk menyimpan ke slot library permanen.
- Komunikasi menggunakan paket protokol sensor (header, address, packet type, length, checksum), bukan mengirim blob tanpa framing.
- Ukuran template, ukuran paket, kapasitas slot, dan kompatibilitas antarunit harus diverifikasi terhadap varian serta firmware sensor aktual.
- Jangan mengasumsikan semua modul yang dijual dengan nama R503 memiliki perilaku/kompatibilitas identik.

### Uji kompatibilitas wajib (P0)

Sebelum membangun distribusi template penuh:

1. Enroll satu jari pada R503 A.
2. Ekspor template dari R503 A.
3. Impor ke R503 B menggunakan `DownChar`, lalu `Store`.
4. Periksa index table R503 B.
5. Lakukan `Search` pada R503 B menggunakan jari yang sama.
6. Ulangi untuk jari kedua dan beberapa kondisi capture.
7. Catat model/revisi/firmware sensor dan hasilnya.

**Keberhasilan ekspor-impor dan matching lintas sensor harus dibuktikan secara fisik.** Kesamaan label R503 saja tidak cukup untuk menjamin kompatibilitas.

Enrollment Device sebaiknya menggunakan slot sementara atau prosedur cleanup yang aman. Jangan menghapus template lokal sebelum server mengonfirmasi upload berhasil.

## 9. Sinkronisasi: desired-state, manifest, dan recovery

Server menyimpan desired-state untuk setiap perangkat. ATOM membandingkan kondisi lokal dengan manifest server dan menjalankan operasi yang diperlukan.

Operasi manifest minimal:

- `ADD`: template belum ada pada perangkat.
- `UPDATE`: template perlu diganti/diperbarui.
- `DELETE`: template tidak lagi ditugaskan ke perangkat.

Prinsip transaksi sinkronisasi:

1. Ambil manifest dan target version.
2. Validasi identitas perangkat, versi, metadata, ukuran, dan hash.
3. Unduh data yang dibutuhkan.
4. Terapkan perubahan secara bertahap.
5. Verifikasi slot sensor dan mapping.
6. Simpan applied version hanya setelah seluruh operasi wajib berhasil.
7. Kirim ACK yang merinci hasil add/update/delete/failure.

Untuk perubahan template, prioritaskan pola aman: tambahkan dan verifikasi template baru sebelum menghapus template lama jika kapasitas memungkinkan. Jika operasi gagal, jangan menghapus template lama yang masih valid.

Simpan jurnal operasi agar proses dapat dipulihkan setelah restart. Setelah boot, cocokkan jurnal/mapping dengan index table sensor sebelum melanjutkan. Jangan menganggap operasi terakhir berhasil hanya karena command pernah dikirim.

## 10. Firmware ATOM: pembagian modul

Struktur modul yang disarankan (nama konseptual, belum mengikat struktur source saat ini):

- `FingerprintManager`: komunikasi UART dan operasi R503.
- `FingerprintStorage`: pengelolaan slot dan mapping lokal.
- `FingerprintSync`: manifest, download HTTPS, dan proses add/update/delete.
- `MQTTCommandHandler`: penerimaan notifikasi dan command.
- `DeviceAuth`: identitas dan kredensial perangkat.
- `AccessController`: keputusan akses dan sesi.
- `EventQueue`: antrean log lokal dan sinkronisasi event.

File LittleFS yang dapat dipertimbangkan:

```text
device_config.json
fingerprint_map.json
sync_state.json
sync_journal.jsonl
event_queue.jsonl
```

R503 menyimpan template di flash internalnya. LittleFS terutama menyimpan mapping, status, jurnal, konfigurasi, dan antrean event; tidak perlu menjadi salinan utama template jika alur pemulihan tidak mensyaratkannya.

### Alur autentikasi lokal

1. R503 menangkap jari dan melakukan search.
2. Sensor mengembalikan slot yang cocok.
3. Firmware mencari slot pada mapping lokal.
4. Firmware memeriksa status operator/assignment lokal yang sudah tersinkron.
5. AccessController memutuskan grant/deny.
6. Event dicatat ke antrean lokal sebelum/bersamaan dengan proses pengiriman sesuai desain event.
7. Jika online, event disinkronkan; jika offline, event tetap antre.

## 11. Offline-first dan event log

Kebutuhan offline-first yang sudah ditetapkan:

- Fingerprint authentication tetap berjalan tanpa Wi-Fi/internet.
- Logging event dan manajemen sesi lokal tetap berjalan.
- Event disimpan secara append-oriented di LittleFS (misalnya JSONL).
- Setiap event memiliki `event_id` unik.
- Event dikirim ulang sampai server memberi ACK.
- Server harus idempotent terhadap event duplikat.
- Setelah koneksi kembali, event yang belum ter-ACK dikirim oldest-first.
- Perlu strategi recovery setelah mati mendadak, checkpoint, kapasitas antrean, dan pengurangan write amplification/wear.

Jangan membuat kegagalan koneksi internet menyebabkan ATOM menolak fingerprint yang sebenarnya valid menurut data lokal.

## 12. Keamanan

Template fingerprint adalah data biometrik sensitif. Minimum yang harus direncanakan:

- HTTPS/TLS untuk API dan MQTT over TLS untuk broker.
- Enkripsi template saat disimpan di database, misalnya AES-256-GCM dengan pengelolaan kunci terpisah dari database.
- Kredensial unik untuk setiap ATOM dan Enrollment Device.
- Token dapat dicabut/dirotasi; hindari satu API key bersama untuk semua perangkat.
- MQTT ACL membatasi setiap ATOM ke topic miliknya.
- Otorisasi berbasis peran pada Dashboard.
- Audit log untuk enrollment, assignment, distribusi, perubahan, dan penghapusan template.
- Jangan memasukkan gambar atau template fingerprint ke access log.
- Hash hanya untuk integritas, bukan sebagai pengganti enkripsi.
- Jangan mengirim template melalui topic MQTT.

## 13. Infrastruktur dan batas implementasi

Konteks infrastruktur yang sudah ada:

- Homelabs menjalankan Armbian Bookworm.
- MariaDB 10.11.x.
- Mosquitto 2.0.x.
- ATOMIC-DASHBOARD menggunakan Laravel 12.
- Koneksi perangkat dapat melalui Wi-Fi atau 4G.
- Infrastruktur MQTT yang pernah digunakan mencakup port MQTT dan WebSocket; endpoint TLS/port produksi harus diverifikasi sebelum firmware mengunci konfigurasi.

Jangan mengasumsikan MQTT TLS port 8883 sudah aktif/terekspos hanya karena broker Mosquitto sudah berjalan. Verifikasi listener, sertifikat, firewall/tunnel, dan konfigurasi klien pada saat implementasi.

## 14. Urutan pekerjaan yang direkomendasikan

| Prioritas | Pekerjaan | Kriteria selesai |
|---|---|---|
| P0 | Validasi export/import R503 A → B | Template berhasil diimpor dan matching pada sensor lain |
| P0 | Verifikasi ukuran, kapasitas, packet size, firmware sensor | Parameter aktual terdokumentasi |
| P1 | Proof-of-concept Enrollment Device | Dua template dapat diambil dan diunggah aman |
| P1 | Rancang skema database dan API Laravel | Kontrak endpoint, auth, dan data disepakati |
| P1 | Implementasi topic MQTT per perangkat + ACL | Perangkat hanya menerima/mengirim topic yang diizinkan |
| P2 | Implementasi manifest dan sync journal ATOM | Add/update/delete idempotent dan tahan restart |
| P2 | Implementasi ACK/status Dashboard | Status pending/synced/failed terlihat akurat |
| P2 | Implementasi revocation | Slot yang benar terhapus dan terverifikasi |
| P3 | Uji offline/reconnect dan antrean event | Auth offline dan event replay berjalan benar |
| P3 | Uji keamanan dan uji lapangan | Kredensial, transport, recovery, dan perilaku mesin tervalidasi |

## 15. Hal yang belum boleh dianggap final

Hal-hal berikut belum boleh dikunci berdasarkan asumsi:

- Kapasitas slot aktual R503.
- Ukuran template dan konfigurasi packet size untuk varian sensor yang akan dipakai.
- Kompatibilitas template antarunit R503 dari batch/revisi berbeda.
- Keberhasilan import/export lintas sensor pada perangkat fisik.
- Detail pinout, baud rate, dan firmware sensor final.
- Listener MQTT TLS dan jalur jaringan produksi.
- Nama tabel, migration, endpoint, dan struktur source Laravel final.
- Implementasi modul firmware dan hasil pengujian lapangan.

Setiap parameter hardware harus dicatat berdasarkan modul aktual dan pengujian, bukan hanya listing toko atau contoh library.

## 16. Baseline pengembangan dan aturan kerja

- Repo firmware: `endyarfian/ATOMIC-FIRMWARE`.
- Baseline stabil yang dipilih: branch `v1.9.5-hybrid-mqtt`.
- Branch `v1.9.5-all-state` sebelumnya diperlakukan sebagai eksperimen dan bukan baseline yang telah terverifikasi secara fisik.
- Jangan melakukan re-baseline ke firmware lama tanpa persetujuan.
- Jangan menganggap rancangan pada dokumen ini sudah terimplementasi hanya karena tertulis di sini.
- Sebelum mengubah kode, periksa struktur dan implementasi aktual pada baseline branch.
- Pertahankan fitur offline-first yang sudah menjadi kebutuhan inti.
- Pisahkan perubahan arsitektur, implementasi firmware, backend, dan pengujian agar setiap tahap dapat ditinjau.

---

## Ringkasan satu paragraf

ATOMIC ACCESS memakai Enrollment Device ESP32 + R503 yang dikendalikan dari ATOMIC-DASHBOARD melalui USB Serial + Web Serial API untuk mengambil dua template fingerprint per operator. Browser mengirim template ke Laravel melalui HTTPS untuk disimpan secara terenkripsi di MariaDB. Dashboard menentukan operator mana yang ditugaskan ke ATOM tertentu. Laravel memberi notifikasi melalui topic MQTT khusus perangkat; ATOM kemudian menarik manifest dan template melalui HTTPS, mengimpor template ke R503 lokal, memverifikasi, dan mengirim ACK. Autentikasi tetap dilakukan lokal pada R503 agar ATOM berfungsi offline. Revocation diterapkan saat perangkat sinkron kembali, sehingga Dashboard wajib menunjukkan status pencabutan yang masih pending untuk perangkat offline. Validasi lintas sensor R503 merupakan pengujian P0 sebelum implementasi distribusi dianggap siap.

## 17. Enrollment Device melalui USB Serial + Web Serial API

### Keputusan arsitektur terbaru

Enrollment Device dikendalikan langsung dari ATOMIC-DASHBOARD melalui komputer admin. Koneksi antara browser dan ESP32 menggunakan **USB Serial**, dengan **Web Serial API** sebagai antarmuka browser. Enrollment Device tidak menggunakan MQTT atau Wi-Fi untuk workflow enrollment.

Peran komponen:

| Komponen | Tanggung jawab |
|---|---|
| ATOMIC-DASHBOARD (browser) | Form operator, membuat sesi, mengendalikan proses, menampilkan progress, menerima template, dan mengirim hasil ke backend |
| Web Serial API | Menghubungkan browser dengan port serial USB ESP32 |
| Enrollment Device (ESP32 + R503) | Menjalankan capture, `Img2Tz`, `RegModel`, `UpChar`, status, LED, buzzer, dan OLED |
| Laravel API | Memvalidasi sesi dan template, menyimpan template terenkripsi, serta mengelola operator/assignment |
| MariaDB | Menyimpan data operator, sesi enrollment, metadata dan template terenkripsi |

Enrollment Device adalah terminal capture sederhana. Perangkat cukup memiliki LED, buzzer, OLED 128x64, ESP32, dan R503. Tidak diperlukan menu admin atau antarmuka pengelolaan operator di perangkat. Seluruh workflow bisnis dan kontrol berada di Dashboard.

### Alur operasional

1. Admin membuka ATOMIC-DASHBOARD dan memilih **Add New Operator**.
2. Admin mengisi data operator pada form Dashboard.
3. Admin menyolokkan Enrollment Device ke komputer menggunakan USB.
4. Admin menekan **Connect Device**. Browser menampilkan pemilih port; admin memilih port ESP32 dan memberikan izin.
5. Dashboard memeriksa identitas/versi protokol perangkat dan status sensor sebelum mengizinkan enrollment.
6. Admin menekan **Enrollment**. Dashboard membuat enrollment session di backend, kemudian mengirim `START_ENROLLMENT` ke ESP32 melalui USB.
7. ESP32 memberi prompt melalui OLED/LED/buzzer. Untuk setiap jari: capture pertama, minta jari dilepas, capture kedua, lalu jalankan `RegModel` untuk menghasilkan satu template.
8. Ulangi untuk jari kedua. Hasil akhir adalah dua template independen untuk satu operator (empat capture total).
9. ESP32 mengekspor template dari R503 menggunakan `UpChar` dan mengirim frame template ke browser melalui USB Serial.
10. Browser mengirim template ke Laravel melalui HTTPS. Template tidak dikirim melalui MQTT.
11. Laravel memvalidasi session ID, identitas perangkat, posisi jari, jumlah template tepat dua, panjang payload, checksum/hash, dan status sesi. Backend baru menandai enrollment selesai setelah kedua template tersimpan sukses.
12. Dashboard menawarkan **Save Operator** (tanpa assignment) atau **Save & Assign to ATOM**. Assignment dan distribusi tetap mengikuti alur server → MQTT notification → ATOM pull manifest/template via HTTPS.

### Protokol USB

Gunakan USB CDC/Serial dengan protokol aplikasi berframing. JSON UTF-8 cocok untuk command dan event/status; payload template dikirim sebagai frame biner terpisah agar tidak perlu Base64.

Contoh command:

```json
{
  "protocol": "atomic-enrollment",
  "version": 1,
  "command_id": "CMD-0001",
  "command": "START_ENROLLMENT",
  "session_id": "ENR-20261206-0001",
  "operator_id": "OPR-0001"
}
```

Contoh event:

```json
{
  "event": "CAPTURE_PROGRESS",
  "session_id": "ENR-20261206-0001",
  "finger": "RIGHT_INDEX",
  "capture": 1,
  "capture_count": 2
}
```

Contoh event template siap dikirim (ukuran hanya ilustrasi; ukuran aktual harus diverifikasi dari modul/firmware R503 yang dipakai):

```json
{
  "event": "TEMPLATE_READY",
  "session_id": "ENR-20261206-0001",
  "finger": "RIGHT_INDEX",
  "template_size": 512,
  "sha256": "..."
}
```

Frame biner template minimal membawa magic/header, versi protokol, message type, session ID atau correlation ID, finger/template identifier, payload length, payload, dan checksum/CRC. Implementasi harus menangani partial reads, frame terpotong, timeout, batas ukuran, dan validasi panjang sebelum alokasi buffer. Jangan menganggap satu pemanggilan serial read selalu menerima satu pesan utuh.

Command minimum yang perlu dirancang: `HELLO`, `GET_STATUS`, `START_ENROLLMENT`, `CANCEL_ENROLLMENT`, `ACK_TEMPLATE_STORED`, dan `ERROR/RESULT`. Setiap command enrollment memiliki ID unik dan session ID untuk korelasi serta idempotensi. Hanya satu sesi aktif pada satu Enrollment Device pada satu waktu; sesi kedua ditolak dengan status BUSY atau menunggu keputusan backend.

### Persyaratan Web Serial API

- Gunakan Chrome atau Edge desktop yang mendukung Web Serial API.
- Halaman Dashboard harus berada pada secure context (HTTPS atau localhost).
- Browser meminta izin port melalui tindakan eksplisit admin; akses port tidak boleh diasumsikan otomatis.
- Dashboard harus menampilkan status disconnected/connected, identitas perangkat, versi protokol, status sensor, progress capture, dan error.
- Tangani `disconnect`, kabel tercabut, browser tab ditutup, serial timeout, serta upload HTTPS gagal.
- Sesi dan status utama tetap dicatat di backend sehingga Dashboard dapat dibuka kembali dan memulihkan status.
- Upload template harus idempotent. Jika upload gagal setelah template diterima browser, simpan sementara secara aman selama sesi dan retry dengan session/template ID yang sama.
- Jangan mengirim template melalui log browser, console, analytics, atau access log.
- Setelah backend mengonfirmasi kedua template tersimpan, Dashboard mengirim `ACK_TEMPLATE_STORED`; barulah ESP32 boleh membersihkan slot/buffer sementara.
- Jika sesi dibatalkan, Dashboard mengirim `CANCEL_ENROLLMENT`; ESP32 menghentikan capture dan membersihkan data sementara secara aman.

### USB native vs USB-to-UART

Board ESP32 yang dipilih harus diperiksa apakah menyediakan USB CDC native atau memakai bridge USB-to-UART (misalnya CP210x/CH34x). Keduanya dapat terlihat sebagai serial port, tetapi driver, identitas port, perilaku reconnect, dan dukungan browser/OS dapat berbeda. Validasi pada komputer admin target sebelum mengunci hardware.

### Batas dan keamanan

USB menghilangkan kebutuhan koneksi jaringan untuk mengendalikan Enrollment Device, tetapi **tidak menghilangkan kebutuhan internet/jaringan komputer admin ke backend** untuk menyimpan template ke Homelabs. Jika backend tidak dapat dijangkau, sesi harus tetap berstatus pending/uploading dan template ditahan sementara dengan batas waktu/penyimpanan yang aman; jangan menyatakan enrollment selesai.

USB mengurangi paparan jaringan perangkat, tetapi bukan pengganti autentikasi. Backend tetap memverifikasi device identity, sesi, hak admin, dan integritas template. Jangan mempercayai `operator_id` atau metadata dari browser tanpa memvalidasi terhadap sesi server.

### Trade-off

| Aspek | USB Serial + Web Serial |
|---|---|
| Wi-Fi/MQTT pada Enrollment Device | Tidak diperlukan |
| Kendali | Langsung dari browser Dashboard |
| Instalasi komputer | Tidak perlu aplikasi desktop khusus, jika browser kompatibel |
| Koneksi fisik | Harus tersambung ke komputer admin |
| Jarak | Terbatas panjang kabel USB |
| Izin | Admin harus memilih dan mengizinkan port |
| Ketahanan koneksi | Perlu recovery jika kabel terlepas/tab ditutup |
| Backend | Browser tetap membutuhkan HTTPS untuk upload template |

### Pemisahan transport yang berlaku

- **Enrollment Device ↔ Dashboard:** USB Serial + Web Serial API.
- **Dashboard ↔ Laravel/Homelabs:** HTTPS.
- **Laravel ↔ ATOM:** MQTT untuk command/notification/ACK sesuai ACL.
- **ATOM ↔ Laravel:** HTTPS untuk manifest, template, heartbeat, dan sinkronisasi yang diperlukan.

Dengan keputusan ini, Enrollment Device tidak memiliki MQTT client dan tidak memerlukan koneksi Wi-Fi untuk proses enrollment. Arsitektur MQTT + HTTPS pada ATOM tidak berubah.
