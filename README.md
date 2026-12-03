# Tough

Makine diline olabildiğince yakın, sıfırdan yazılmış bir 2D/3D oyun motoru.

**Kural: hazır hiçbir şey yok.** C standart kütüphanesi (libc) yok, OpenGL/Vulkan/Metal/DirectX yok,
üçüncü parti kütüphane yok. Bellek fonksiyonları, matematik, sinüs tablosu, font, 2D çizim, 3D
rasterizer: hepsini biz yazdık. İşletim sistemiyle konuşulan tek yer `engine/platform_*.c` dosyaları.
Orada da sadece pencere açılıyor, giriş okunuyor ve hazır pikseller ekrana kopyalanıyor.

| 2D: `examples/bounce.c` | 3D: `examples/bounce3d.c` |
|---|---|
| ![2D](docs/bounce.png) | ![3D](docs/bounce3d.png) |

## Platformlar

| Hedef | Ekran | Giriş | Durum |
|---|---|---|---|
| Windows x64 / ARM64 | Win32 penceresi + GDI kopyalama | pencere mesajları | ✅ derleniyor, x64 test edildi |
| Linux x64 | `/dev/fb0` (doğrudan çekirdek çağrıları) | `/dev/input/event*` | ✅ derleniyor, henüz test edilmedi |
| Raspberry Pi (Linux ARM64) | `/dev/fb0`, 16 veya 32 bit | `/dev/input/event*` | ✅ derleniyor, henüz test edilmedi |
| macOS, Android | — | — | sırada |

Linux sürümü X11 veya Wayland gerektirmez. Masaüstü olmadan, düz metin konsolundan çalışır ve
konsolu grafik moduna kendisi alır. Bunun için `/dev/fb0` ve `/dev/input` okuma izni gerekir
(`video` ve `input` grupları, ya da `sudo`).

## Derleme

Derleyici olarak [Zig](https://ziglang.org)'in içindeki Clang kullanılıyor. Zig'in kütüphanelerinden
hiçbiri kullanılmıyor (`-nostdlib -ffreestanding`). Tek bilgisayardan bütün hedeflere derleyebiliyor:

```powershell
winget install zig.zig
```

```powershell
.\build.ps1 examples\bounce3d.c -Run
```

```powershell
.\build.ps1 examples\bounce3d.c -Target linux-arm64
```

```powershell
.\build.ps1 -All
```

Çıktılar `build\<hedef>\` altına yazılır. Exe'ler 15–25 KB.

* **3D demo:** oklar kamerayı döndürür, boşluk topa vurur, F 60 FPS kilidini açar/kapatır, R sıfırlar, Esc çıkar.
* **2D demo:** tıklamak yeni top atar, boşluk bütün topları zıplatır, F 60 FPS kilidini açar/kapatır,
  R sıfırlar, Esc çıkar.
* `--shot` parametresiyle oyun 150 simülasyon adımı oynar, `tough_shot.bmp` kaydedip çıkar. Ekran yoksa
  Linux'ta da çalışır. `--shot --live` aynı şeyi gerçek zamanlı yapar, yani ekrandaki FPS gerçek değerdir.
  PNG'ye çevirmek için: `python tools\bmp2png.py tough_shot.bmp shot.png`

## Kare hızı

Varsayılan olarak **kare hızı sınırı yok**: motor donanımın verebildiği kadar kare çizer
(640x360 3D demo, Windows x64: ~345 FPS; çizimin kendisi ~1900 FPS, gerisi ekrana kopyalama).

* Oyun mantığı her makinede aynı davransın diye sabit **60 Hz** adımla çalışır.
* Her kare, son iki adım arasındaki gerçek ana göre çizilir (`tough_alpha`, `TOUGH_LERP(önceki, şimdiki)`).
  Bu yüzden 60'tan fazla her kare gerçekten daha akıcı bir kare olur.
* Sınır isteğe bağlıdır: kodda `tough_set_fps_limit(60)` (0 = sınırsız), komut satırında `--fps=60`,
  demolarda **F** tuşu.

## Motor API'si

```c
#include "tough.h"

static Mesh *ball;
static i64 y, prev_y, vy;
static void init(void)   { g3d_init(); ball = mesh_sphere(14, 20, 0xFFFFFF, 0xE94F37); }
static void update(void) {                     /* sabit 60 Hz */
    prev_y = y;                                /* çizim için bir önceki adımı sakla */
    if (key_hit(KEY_SPACE)) vy = 8000;
    /* ... */
}
static void draw(void) {                       /* olabildiğince sık */
    gfx_clear(0x202040);                       /* 2D: gfx_rect, gfx_circle, gfx_ball, gfx_shadow, gfx_text */
    g3d_begin();                               /* 3D: derinlik tamponunu temizle */
    g3d_camera(0, 0, 0, yaw, pitch, 10 * FX);  /* yörünge kamerası */
    g3d_draw(ball, 0, TOUGH_LERP(prev_y, y), 0, FX, FX, FX, 0, 0);
}
int tough_main(void) { return tough_run("Oyunum", 640, 360, init, update, draw); }
```

3D sayıları 16.16 sabit noktalıdır (`FX` = 1.0). Açılar tam tur başına 1024 birimdir (`fsin`, `fcos`).
Bütün API [engine/tough.h](engine/tough.h) dosyasında.

## Yapı

```
engine/tough.h            bütün API
engine/base.c             memset/memcpy, string, isqrt, rastgele sayı (libc'nin yerine)
engine/core.c             oyun döngüsü, giriş durumu
engine/gfx.c              2D çizim, 3x5 font, BMP kaydetme
engine/g3d.c              3D: sinüs tablosu, kamera, z-buffer üçgen rasterizer, Gouraud ışık, mesh'ler
engine/platform_win32.c   Windows
engine/platform_linux.c   Linux / Raspberry Pi: sistem çağrıları (x86-64 ve ARM64 assembly), fb0, evdev
examples/                 bounce.c, bounce3d.c
tools/bmp2png.py          ekran görüntüsü dönüştürücü
lang/                     Tough dili: kendi derleyicimiz (x86-64 makine kodu + PE yazıcı) ve
                          motorun ilk sürümü bu dilde. Bkz. lang/build.ps1, lang/tests/run_tests.py
```

## Yol haritası

* Linux ve Raspberry Pi sürümlerini gerçek donanımda denemek
* macOS (Cocoa, kütüphanesiz Objective-C çağrıları) ve Android (NativeActivity)
* Rasterizer: near-plane kırpma, doku (texture) haritalama, birden çok çekirdekle çizim
* Ses: kendi mikserimiz, platform katmanından sadece ses tamponu
* Tough dili için C üreten bir arka uç: oyun mantığını Tough ile yazıp her platformda çalıştırmak

## Lisans

[MIT](LICENSE): Tough ile yaptığın oyunları ve motorda yaptığın değişiklikleri kapalı kaynak da dahil
istediğin gibi kullanabilir, dağıtabilir ve satabilirsin; tek şart lisans metnini kodla birlikte tutmak.
