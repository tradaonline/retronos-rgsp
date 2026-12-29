<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="res/web/retronos-mark.svg">
    <img src="res/web/retronos-mark-light.svg" width="260" alt="Retronos">
  </picture>
</p>

<h3 align="center">Firmware chơi game retro nhanh, nhẹ, dựa trên ZyperOS, port cho Anbernic RG SP (Allwinner H700).</h3>

<p align="center">
  <a href="README.md">English</a>
</p>

---

**Retronos** là bản fork mã nguồn mở của **[ZyperOS](https://github.com/tarikbc/ZyperOS)** do **Tarik Caramanico** tạo ra. Repo này là bản port cho **Anbernic RG SP**, dùng chung launcher với [Retronos cho TrimUI Smart Pro S](https://github.com/tradaonline/retronos). Retronos chạy hoàn toàn từ thẻ microSD và không đụng tới firmware gốc của máy. Đây không phải bản phát hành chính thức của ZyperOS.

## Các dòng máy Retronos khác

Bạn đang tìm Retronos cho dòng máy cầm tay khác? Tất cả các bản port đều dùng chung launcher, RomM tích hợp (đồng bộ save và điểm chơi tiếp giữa các máy), và giao diện 9 ngôn ngữ:

- **TrimUI Smart Pro S (`TG5050`)** — [tradaonline/retronos](https://github.com/tradaonline/retronos): máy ngang màn 1280×720 (Allwinner A523/T527 + Mali-G57 Vulkan cho PSP), khởi động ~5–6 giây, điều khiển quạt PWM & menu nhanh `HOME`, cập nhật OTA qua Wi-Fi.
- **Anbernic RG353V (`RK3566`)** — [tradaonline/retronos-rg353v](https://github.com/tradaonline/retronos-rg353v): máy dọc màn 640×480 cảm ứng, GPU Mali-G52 Panfrost, hỗ trợ 2 khe thẻ nhớ (`TF1`+`TF2`), Mini-HDMI và cập nhật A/B OTA qua Wi-Fi.

## RomM: thư viện game riêng của bạn, có sẵn trong máy

Retronos có **[RomM](https://romm.app) client nằm ngay trong launcher**. RomM là thư viện game tự host. Với client này, bạn duyệt thư viện, tải game về thẻ và đồng bộ save, tất cả ngay trên máy.

Trên các firmware handheld khác, RomM là một app riêng, phải mở ra dùng rồi tắt, ví dụ [Grout](https://github.com/rommapp/grout) hay app RomM của muOS. Trên Retronos, RomM là một phần của launcher, và save tự đồng bộ quanh mỗi lần chơi.

<p align="center">
  <img src="docs/romm/systems.png" width="400" alt="Thư viện RomM">
  <img src="docs/romm/results.png" width="400" alt="Tìm game trên mọi hệ máy">
</p>

- **Ghép máy không cần mật khẩu.** Máy hiện mã QR và mã 8 ký tự để bạn duyệt trên điện thoại. Trên máy chỉ cần gõ địa chỉ server. RomM liệt kê máy trong danh sách thiết bị và có thể gỡ bất cứ lúc nào.
- **Duyệt và tìm cả thư viện.** Game được xếp theo hệ máy, kèm số game đã có trên thẻ. Tìm kiếm chạy trên mọi hệ máy và cập nhật ngay khi gõ. Danh mục được lưu trên thẻ, nên khi không vào được server vẫn mở được thư viện.
- **Game tải về đúng thư mục.** Mỗi game vào đúng thư mục kệ của hệ máy, không phải chép lại. Hàng đợi tải từng game một trong **MENU > Downloads**. Game tải dở sẽ tải tiếp khi có Wi-Fi lại.
- **Save tự đồng bộ.** Trước khi vào game, máy lấy save mới hơn trên RomM, chờ tối đa 3 giây. Chơi xong thì gửi save lên. Nếu save thay đổi ở cả hai nơi, bạn chọn giữ bản nào, bản còn lại được giữ làm bản sao lưu. Mỗi game giữ 5 bản save gần nhất trên thẻ.
- **Điểm chơi tiếp giữa các máy.** Save state tự động của mỗi game RomM được gửi lên sau khi chơi và tải về máy Retronos kia trước khi game chạy, nên chơi tiếp đúng chỗ đã dừng. Thiết kế nhẹ: không chạy gì trong lúc chơi hay theo hẹn giờ, mỗi lần một tệp và chỉ sau save, mất Wi-Fi thì xếp hàng rồi gửi khi có mạng. Nếu cả hai máy cùng chơi, state mới hơn được giữ, bản bị thay được cất trong `.romm-backup`. State chỉ đi giữa các máy Retronos, vì trình chơi trên web của RomM dùng bản core khác.
- **Đồng bộ theo ý bạn.** Mọi lựa chọn của Save Sync đổi được ngay trên trang: trước khi chơi (hỏi RomM hay không), sau khi chơi (gửi hay không), khi cả hai bản cùng đổi (hỏi, giữ bản này, hay dùng bản RomM), số bản sao lưu (1, 3, 5 hoặc 10), bật tắt điểm chơi tiếp, và được đồng bộ gì khi dùng dữ liệu di động của điện thoại.
- **RetroAchievements từ tài khoản RomM.** Thư viện hiện tiến độ thành tựu của mỗi game theo RomM ("8/43 thành tựu"), không tốn thêm request. Đăng nhập RetroAchievements tự điền tên mà tài khoản RomM đã liên kết, và sau mỗi lần mở khoá RomM được nhắc cập nhật tiến độ một lần. Máy đã ghép nối trước v1.0.2 cần ghép nối lại một lần.
- **Giờ đúng để đồng bộ.** Đồng hồ được chỉnh theo mạng mỗi lần kết nối Wi-Fi, xong là dừng, không chạy nền.
- **Báo lỗi rõ ràng, game không phải chờ.** Khi có lỗi, máy nói rõ hỏng ở bước nào: Wi-Fi, DNS, hết thời gian chờ, TLS, server hay máy đã bị gỡ ghép. Game trên thẻ luôn chạy được, dù RomM có trả lời hay không.

Mở từ **MENU > Downloads > RomM Library** và **Save Sync**. Cần server RomM 5 có ghép thiết bị, trong mạng nhà hoặc trên Internet.

## Tính năng nổi bật

Kế thừa đầy đủ nền tảng từ ZyperOS và bổ sung hỗ trợ phần cứng riêng cho Anbernic RG SP:

- **Giao diện & 47 hệ máy:** Chọn kiểu Home (Spotlight, Gallery, Grid), Favorites, Recents, Collections, tìm kiếm/chọn game ngẫu nhiên; đọc trực tiếp ROM nén (`.zip`, `.7z`, LZMA) cho 47 hệ từ cổ điển đến PlayStation, PSP, Dreamcast, Nintendo 3DS *(tùy chọn qua Pocket Native)*, Arcade, PICO-8, OpenBOR, Ports.
- **9 ngôn ngữ & hiển thị:** Hỗ trợ Tiếng Việt ngay từ màn hình đầu tiên (**MENU > Language**), theme Sáng/Tối, Night Mode, cùng bộ shader GPU (**Sharp-Shimmerless**, **CRT**, **Scanlines**, **LCD Grid**).
- **Bluetooth (Loa/Tai nghe & Tay cầm):** Hỗ trợ cả **loa/tai nghe Bluetooth** (A2DP qua BlueZ 5 + `bluez-alsa`) lẫn **tay cầm Bluetooth** (Classic HID & BLE, hỗ trợ chế độ **Switch** và **Xbox** với đủ **2 cần analog** và cò analog), dùng **song song** không tự ngắt nhau. Trong **MENU > Bluetooth** có thêm 2 tùy chọn nhanh:
  - **Controller**: chuyển tay cầm thành **Player 1** (điều khiển chính trên Menu và game) hoặc **Player 2** (chơi 2 người cùng nút trên máy).
  - **Buttons**: đổi bố cục nút **Nintendo** hoặc **Xbox** theo đúng chế độ tay cầm bạn đang dùng.
- **Xuất hình & âm thanh HDMI:** Xuất hình **720p60** (tỉ lệ 3:2 chuẩn căn giữa trên màn hình 16:9) cùng âm thanh qua TV/màn hình lớn (`ahubhdmi`) cả lúc khởi động lẫn khi cắm/rút nóng cáp HDMI. Khi đang xuất HDMI, **gập nắp máy RG SP không bị ngủ**, rất tiện để chơi trên màn hình lớn bằng tay cầm Bluetooth.
- **Truyền file & tối ưu hiệu năng:** Nạp ROM/BIOS/nhạc qua trình duyệt Wi-Fi (`http://retronosflip.local`) hoặc cắm cáp USB-C dùng chế độ **USB Flash Drive**; hỗ trợ CPU power profiles (`Full` / `Medium` / `Light`) cho H700, lazy-load core nặng (`>= 8 MiB`) khi mở thư mục hệ game để tăng tốc vào Home, và nén rootfs LZ4-HC.

## Tình trạng trên RG SP

| Phần | Tình trạng | Ghi chú |
|---|---|---|
| Khởi động, logo `RETRONOS` | Chạy | Boot chain gốc + initramfs nhẹ trong `p4` |
| Màn hình 720×480, GPU Mali-G31 (GLES2/3, vsync) | Chạy | Đầy đủ shader GPU (`CRT`, `Scanlines`, `LCD`, `Sharp-Shimmerless`) |
| Nút bấm, rung | Chạy | `ANBERNIC-keys` evdev + rung `EV_FF` |
| Wi-Fi (RTL8821CS) | Chạy | `wpa_supplicant`, tự kết nối mạng đã lưu |
| Phân vùng `RETRONOS` tự mở rộng hết thẻ | Chạy | Tự mở rộng `p6` FAT32 toàn thẻ ở lần bật đầu |
| Âm thanh (Loa, tai nghe 3.5mm, Bluetooth A2DP) | Chạy | `audiocodec` + nhận jack sự kiện (`extcon0`) + `bluez-alsa` |
| Chạy game & tối ưu H700 | Chạy | Diatom, CPU power profiles, lazy-load core nặng (`>= 8 MiB`) |
| Bluetooth (Loa/tai nghe & Tay cầm) | Chạy | `rtk-hciattach` aarch64 + BlueZ 5 + `bluez-alsa`; P1/P2, 2 stick, Nintendo/Xbox |
| Cảm biến gập nắp | Chạy | Khóa/mở trên LCD; giữ máy thức khi gập nắp đang cắm HDMI |
| USB Flash Drive (`p6` FAT32) | Đang thử | Mount trực tiếp phân vùng `RETRONOS` qua cáp USB-C |
| Xuất hình & âm thanh HDMI | Đang thử | `720p60` qua `dispdbg` (`switch1`) + âm thanh `ahubhdmi`, hỗ trợ cắm/rút nóng |

Chỉ những gì đã thấy chạy trên máy thật mới được ghi là "Chạy".

## Cài đặt

1. Ghi `retronos-rgsp-ui.img` vào thẻ microSD (từ 8 GB) bằng BalenaEtcher, Rufus, Raspberry Pi Imager, hoặc trên Linux:
   ```sh
   sudo dd if=retronos-rgsp-ui.img of=/dev/sdX bs=4M status=progress conv=fsync
   ```
2. Cắm thẻ vào RG SP và bật máy. Các thư mục `Roms/`, `Bios/`, `Saves/`, `Music/` được tạo trên phân vùng `RETRONOS`.

Truyền file qua Wi-Fi: mở **File Transfer** trên máy rồi vào `http://retronosflip.local` trên trình duyệt.

## Build và cập nhật qua Wi-Fi

```sh
make -C plastron rgsp-ui DEV=1   # plastron/out/rgsp-ui-rootfs.squashfs
make -C plastron rgsp-stage2     # plastron/out/retronos-rgsp-ui.img
make -C plastron rgsp-ota HOST=retronosflip.local   # hoặc HOST=<IP của máy>
```

Bản build dev chỉ cho đăng nhập SSH bằng key: key trong `plastron/local/authorized_keys` (không đưa lên git) và các file `*.pub` trong thư mục `Developer/` trên thẻ. Bản cập nhật qua Wi-Fi (`rgsp-ota`) kiểm tra SHA-256 ở cả hai đầu, initramfs kiểm tra lại trước khi ghi `p5` và đọc lại sau khi ghi (kết quả lưu trong `.dev/root-update.log`); đồng thời nếu có thay đổi `rgsp-boot.img` (`p4`) thì file cũng được stage an toàn vào `.dev/boot-update.img` và ghi khi hệ điều hành mới khởi động (`.dev/boot-update.log`).

Chi tiết phân vùng, credits và giấy phép: xem [README.md](README.md).

## Chơi game Nintendo 3DS với Pocket Native (Tùy chọn)

Retronos không đóng gói sẵn ứng dụng giả lập hay khóa giải mã 3DS, nhưng đã tích hợp sẵn **icon máy Nintendo 3DS** trên màn hình Home cho **[Pocket Native](https://github.com/whovian64/pocket-native)** (trình biên dịch tĩnh chuyển mã game 3DS sang ARM64 chạy native, hỗ trợ Mali-G31 + `/dev/fb0` trên H700). Khi bạn cài Pocket Native lên thẻ nhớ, hệ máy **Nintendo 3DS** sẽ tự hiện ở Home, bấm **A** mở thẳng ứng dụng, hiển thị số game đã build và tự ẩn mục `Pocket Native` trùng trong kệ **Ports**.

### 1. Cài đặt Pocket Native lên thẻ nhớ

1. Tải bản `pocket-native-handheld-*-aarch64.zip` mới nhất tại **[whovian64/pocket-native Releases](https://github.com/whovian64/pocket-native/releases)**.
2. Giải nén file `Pocket Native.sh` và thư mục `Pocket Native/` vào đúng thư mục `Roms/Ports/` trên phân vùng `RETRONOS` (qua Web File Transfer, USB Flash Drive hoặc đầu đọc thẻ):
   ```text
   RETRONOS/
   └── Roms/
       ├── Ports/
       │   ├── Pocket Native.sh
       │   └── Pocket Native/
       │       └── engine/...
       └── 3ds/
           ├── <ten-game>.3ds / .cia / .cci
           └── aes_keys.txt          (chỉ cần nếu dùng ROM mã hóa)
   ```
3. Khởi động lại máy (hoặc **Quét lại thư viện**): icon **Nintendo 3DS** sẽ tự động xuất hiện trên màn hình chính.

### 2. Cài và build ROM 3DS

1. Chép các file ROM `.3ds`, `.cia` hoặc `.cci` (kèm file Update/DLC `.cia` nếu có) vào thư mục `Roms/3ds/`.
   - **ROM đã giải mã (Decrypted):** dùng được ngay, không cần file khóa.
   - **ROM còn mã hóa (Encrypted — gồm đa số bản Update/DLC `.cia`):** chép file khóa `aes_keys.txt` của bạn vào `Roms/3ds/aes_keys.txt`.
2. Từ màn hình chính, chọn icon **Nintendo 3DS** để mở thẳng Pocket Native.
3. Lần đầu mở, vào **Settings → ROM folder** và trỏ tới `/mnt/SDCARD/Roms/3ds`.
4. Chọn **Add games**, bấm **A** chọn game (hoặc **X** chọn tất cả) rồi bấm **START** để máy tự biên dịch trực tiếp ngay trên RG SP (chỉ mất vài giây/game và tốn ~50–80 MB RAM).
5. **Gợi ý hiển thị đẹp trên RG SP (720×480):** vào **Settings → Display** (hoặc bấm `L3 + R2` trong game), đặt **Layout** là **Top only** (khi cần xem màn dưới bấm **L2** để đảo nhanh) hoặc **Overlay**.

> **Lưu ý riêng trên RG SP (H700):** Luôn để máy RG SP tự build game từ file ROM (bằng **Add games** hoặc **Build again**), **không chép** thư mục `Pocket Native/games/<titleid>/title.so` đã build sẵn từ máy khác (như TrimUI Smart Pro S) sang. Driver Mali-G31 trên kernel 4.9 của H700 dùng vùng nhớ địa chỉ thấp cho tracking handle nên Pocket Native tự động biên dịch với `RECOMP_FAR=1` trên RG SP để tránh lỗi khởi tạo EGL `0x3001` (có tiếng nhưng đứng hình).

## Giấy phép và nhãn hiệu

Mã nguồn theo **[GPL-3.0](LICENSE)**, kèm [NOTICE](NOTICE) giữ bản quyền gốc và điều khoản mục 7. Theo [TRADEMARK.md](TRADEMARK.md), tên **ZyperOS**, chú chó **Zyper** cùng hình ảnh và logo của ZyperOS thuộc về Tarik Caramanico và không được dùng trong Retronos.
