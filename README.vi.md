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
