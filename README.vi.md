<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="res/web/retronos-mark.svg">
    <img src="res/web/retronos-mark-light.svg" width="260" alt="Retronos">
  </picture>
</p>

# Retronos — TrimUI Smart Pro S (TG5050) (Tiếng Việt)

> [Read in English (README.md)](README.md)

**Retronos** là bản hệ điều hành mã nguồn mở tùy biến dựa trên [ZyperOS](https://github.com/tarikbc/ZyperOS) (tác giả gốc Tarik Caramanico), được port và tối ưu riêng cho **TrimUI Smart Pro S (`TG5050`)**. Toàn bộ hệ điều hành chạy độc lập trên thẻ nhớ microSD, **không đụng chạm phân vùng eMMC gốc** (tháo thẻ nhớ là máy khởi động lại vào ROM gốc bình thường).

---

## Tính năng quan trọng & Cải tiến nổi bật

- **Khởi động cực nhanh (~5–6 giây)** với splash **Retronos**: tắt `slub_debug=UFPZ` & `earlycon` (`loglevel=1 quiet`) trong U-Boot `p2`, strip gọn `mali_kbase.ko`, sắp xếp khối SquashFS (`squashfs-sort`), ép xung `performance` + `rcu_expedited=1` trong lúc boot, và hoãn nạp Wi-Fi/Bluetooth/SSH sang ngay sau khung hình UI đầu tiên qua FIFO `/tmp/zyperos_ready`.
- **Tối ưu RAM & Pin tối đa cho game**:
  - Loại bỏ dịch vụ chạy nền không cần thiết; daemon phần cứng `tg5050-fand` viết bằng **C thuần (< 300 KiB RAM, 0 fork ở trạng thái nghỉ)**.
  - **Lazy-load Wi-Fi/Bluetooth (`aic8800_*`)**: chỉ nạp driver khi bật mạng; tự động ngắt Wi-Fi & gỡ module sau 10 phút rảnh (khi không có SSH) để tiết kiệm pin.
  - Tinh chỉnh VM page cache (`vfs_cache_pressure=50`, `swappiness=20`, `dirty_writeback_centisecs=1500`).
- **Quick Controls Overlay (`HOME`) — mở mọi lúc kể cả đang chơi game**:
  - 6 ô điều khiển nhanh: **Hiệu năng**, **Quạt tản nhiệt**, **Wi-Fi**, **Bluetooth**, **Đèn cần gạt**, **Rung phản hồi**.
  - Bấm nhanh `A` trên **Wi-Fi / Bluetooth** để bật/tắt bất đồng bộ (không khựng UI); **giữ `A` (~0.65s)** để nhảy thẳng vào màn hình quét mạng / ghép đôi thiết bị.
- **3 chế độ Hiệu năng thực tế + Smart Balanced + đồng bộ với công tắc vật lý `FN`**:
  - **Êm ái (`quiet`)**: CPU `schedutil` giới hạn trần `1.032 / 1.200 GHz`, GPU `simple_ondemand` trần `400 MHz`.
  - **Cân bằng (`balanced`)**: tự động nâng xung khi chạy hệ máy nặng 3D (PS1, PSP, Dreamcast, N64, Saturn, NAOMI, Atomiswave, 3DO, NDS) và giữ mát/tiết kiệm pin cho các hệ máy nhẹ 2D.
  - **Hiệu năng cao (`performance` / gạt `FN`)**: CPU `performance` khóa tối đa `1.416 / 2.160 GHz`, GPU `performance` khóa `888 MHz`.
- **Hỗ trợ Tiếng Việt đầy đủ (`vi`)**: toàn bộ giao diện máy, Quick Controls và trang Web File Transfer, font Lexend hiển thị đầy đủ dấu tiếng Việt.
- **Hệ sinh thái game & giải trí hoàn chỉnh**:
  - 35+ core giả lập với autosave/resume, 6 slot lưu, shader CRT/LCD/Sharp-Shimmerless, RetroAchievements.
  - Trình phát nhạc/video **MP3 / MP4 (`mp4d`)** dùng ALSA `dmix` 48 kHz chia sẻ âm thanh mượt mà với tiếng bấm UI.
  - **Web File Transfer** truyền ROM/BIOS/nhạc qua trình duyệt có mã PIN bảo vệ, và **cập nhật OTA qua Wi-Fi** không cần tháo thẻ.

---

## Ưu điểm so với ROM gốc (Stock Firmware)

| Hạng mục | ROM gốc (Stock) | Retronos (TG5050) |
|---|---|---|
| **Cài đặt & an toàn eMMC** | Cài trên eMMC nội bộ | Chạy 100% từ microSD, không động eMMC |
| **Thời gian khởi động** | ~25–35 giây | **~5–6 giây**, boot splash Retronos đồng nhất |
| **RAM trống khả dụng** | ~650 MB | **~807 MB / 960 MB** |
| **Giao diện & trải nghiệm** | Cơ bản, ít tùy biến | UI 60fps hiện đại (Light/Dark, 10 màu nhấn, box art + video preview, Quick Controls `HOME`) |
| **Ngôn ngữ Tiếng Việt** | Không có / thiếu dấu | **Tiếng Việt 100%** |
| **Quản lý RAM & Pin** | Nhiều tiến trình nền | Daemon C < 300 KiB RAM, lazy-load & auto-idle `aic8800` |
| **Kiểm soát Hiệu năng & Quạt** | Hạn chế | 3 mức xung CPU/GPU thật + 6 mức quạt PWM (`Tự động` / `0..4`) + `FN` |
| **Chép game & Cập nhật OS** | Tháo thẻ nhớ | Web File Transfer + **OTA Wi-Fi** trực tiếp vào phân vùng `p5` |

---

## Cài đặt lần đầu lên thẻ microSD

File image: `plastron/out/retronos-tg5050.img.xz` (kiểm tra SHA-256 trong `plastron/out/SHA256SUMS`).

- **Windows / macOS / Linux**: dùng **BalenaEtcher**, **Rufus**, hoặc **Raspberry Pi Imager** — chọn file `.img.xz` và ghi ra thẻ (tối thiểu 8 GB).
- **Linux CLI**:
  ```bash
  xzcat plastron/out/retronos-tg5050.img.xz | sudo dd of=/dev/sdX bs=4M status=progress conv=fsync
  ```

### Bố cục 5 phân vùng GPT của thẻ nhớ
| Phân vùng | Dung lượng | Định dạng | Chức năng |
|---|---|---|---|
| `p1` | 5 GiB | FAT32 (`RETRONOS`) | `RETROLOG.ID`, `bootlogo.bmp`, ROMs, BIOS, Saves, Music, `.userdata/`, `.dev/` |
| `p2` | 16 MiB | Raw | Biến môi trường U-Boot |
| `p3` | 96 MiB | Android boot.img | Linux Kernel 5.15.147 + DTB |
| `p4` | 8 MiB | ext4 | `init` giai đoạn 1 (khôi phục độ sáng sớm + tự động nạp OTA vào `p5`) |
| `p5` | 512 MiB | SquashFS (LZ4) | Rootfs Retronos (`tg5050-ui-rootfs.squashfs`) |

---

## Build & Cập nhật OTA

```bash
make -C plastron tg5050-ui       # out/tg5050-ui-rootfs.squashfs
make -C plastron tg5050-image    # đóng gói retronos-tg5050.img.xz + retronos-tg5050-update.txt + SHA256SUMS
```

- **OTA qua Wi-Fi trực tiếp trên máy**: bật Wi-Fi → **MENU → Cập nhật hệ thống** (mặc định kiểm tra manifest từ GitHub Releases `tradaonline/retronos`; hoặc trỏ sang URL riêng qua `.userdata/tg5050/update/source`).
- **Đẩy nhanh qua Wi-Fi từ PC**: `make -C plastron tg5050-ota HOST=retronos.local`.

---

## Giấy phép (License)
Retronos được phát hành theo [GNU General Public License v3.0](LICENSE) kèm [NOTICE](NOTICE) và [TRADEMARK.md](TRADEMARK.md), phát triển dựa trên mã nguồn mở ZyperOS của Tarik Caramanico.
