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

## Tình trạng trên RG SP

| Phần | Tình trạng |
|---|---|
| Khởi động, logo `RETRONOS` | Chạy |
| Màn hình 720×480, GPU Mali-G31 (GLES2, vsync) | Chạy |
| Nút bấm, rung | Chạy |
| Wi-Fi (RTL8821CS) | Chạy |
| Phân vùng `RETRONOS` tự mở rộng hết thẻ | Chạy |
| Âm thanh, chạy game | Đang thử |
| Bluetooth, HDMI, ngủ | Chưa thử |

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

Bản build dev chỉ cho đăng nhập SSH bằng key: key trong `plastron/local/authorized_keys` (không đưa lên git) và các file `*.pub` trong thư mục `Developer/` trên thẻ. Bản cập nhật qua Wi-Fi được kiểm tra SHA-256 ở cả hai đầu, initramfs kiểm tra lại trước khi ghi `p5` và đọc lại sau khi ghi, kết quả nằm trong `.dev/root-update.log`. Thay đổi ở initramfs (`p4`) chỉ có hiệu lực khi ghi lại toàn bộ thẻ.

Chi tiết phân vùng, credits và giấy phép: xem [README.md](README.md).

## Giấy phép và nhãn hiệu

Mã nguồn theo **[GPL-3.0](LICENSE)**, kèm [NOTICE](NOTICE) giữ bản quyền gốc và điều khoản mục 7. Theo [TRADEMARK.md](TRADEMARK.md), tên **ZyperOS**, chú chó **Zyper** cùng hình ảnh và logo của ZyperOS thuộc về Tarik Caramanico và không được dùng trong Retronos.
