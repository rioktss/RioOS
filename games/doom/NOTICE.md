# Doom di RioOS — lisensi dan asal-usul

Doom di RioOS terdiri dari tiga bagian dengan lisensi **berbeda**. Jangan dicampur.

| Bagian | Lokasi | Lisensi |
|---|---|---|
| Kode RioOS (kernel, GUI, aplikasi Doom, lapisan platform, libc kecil) | `gui/apps/doom.cpp`, `games/doom/rioos/`, `games/doom/libc/`, semua selain dua baris di bawah | MIT (lihat `docs/LICENSE`) |
| Mesin permainan | `games/doom/engine/` | **GNU GPL versi 2** (`games/doom/COPYING`) |
| Data permainan (WAD) | `games/doom/wad/freedoom1.wad` | **BSD 3-clause**, proyek Freedoom (`games/doom/wad/FREEDOOM-COPYING.txt`, daftar kontributor `FREEDOOM-CREDITS.txt`) |

## Mesin

`games/doom/engine/` adalah **doomgeneric** (https://github.com/ozkl/doomgeneric, penulis ozkl), turunan dari kode sumber Doom
milik id Software yang dirilis di bawah GPL-2 (1997) lewat Chocolate Doom / PrBoom. Berkas asli doomgeneric ada di
`games/doom/DOOMGENERIC-README.md`.

Perubahan RioOS pada mesin kecil dan ditandai dengan komentar `RIOOS:` di sumbernya:

- `i_system.c`: keluar dari game kembali ke aplikasi (exit() melompat balik ke host).
- `d_loop.c`: `D_ResyncTiming` — waktu saat jendela game tertutup tidak dikejar.
- `m_menu.c`: nama simpanan otomatis "SAVE n" (layar sentuh tidak punya keyboard).
- `g_game.c`, `v_video.c`, `m_config.c`: tanpa bilangan pecahan (kernel tidak memakai floating point).

Karena mesin berlisensi GPL-2 dan di-*link* statis ke dalam citra kernel, **biner kernel yang berisi Doom (`build/kernel.elf`) harus dibagikan bersama kode sumber lengkapnya** (paket ini) di bawah syarat GPL-2 untuk bagian mesinnya.
Bagian MIT tetap MIT; hanya mesin Doom (dan hasil gabungan binernya) yang terikat GPL-2.

## Data permainan (WAD)

Biner kernel membawa **Freedoom Phase 1** (`freedoom1.wad`, https://freedoom.github.io), permainan bebas lisensi dengan data
sendiri (tidak berisi data milik id Software). Aslinya **bukan** Doom komersial.

Memakai WAD sendiri (mis. `doom1.wad` shareware atau `doom.wad`/`doom2.wad` yang Anda miliki):

1. Letakkan berkasnya di `~/games/doom` (untuk pengguna `root`: `/root/games/doom`; untuk pengguna lain `/home/<nama>/games/doom`).
2. Mulai Doom lagi (tutup game dengan *Quit* di menu Doom, atau `display` ke terminal lalu kembali ke GUI).

**Batas ukuran:** disk RioOS 16 MB dengan sisa ~9 MB (`df -h`), jadi WAD sendiri harus lebih kecil dari ruang kosong itu: `doom1.wad` shareware (~4 MB) muat; `doom.wad` / `doom2.wad` (12-15 MB) tidak, kecuali ruang dikosongkan lebih dulu. Berkas bisa dimasukkan dengan `cp` dari folder host yang dibagikan (`RIOOS_9P`, lihat `docs/DEVICES.md`).

Urutan pencarian: `doom2.wad`, `doom.wad`, `doom1.wad`, `plutonia.wad`, `tnt.wad`, `freedoom2.wad`, `freedoom1.wad`, `freedm.wad`,
`chex.wad`, `hacx.wad`. WAD di folder game mengalahkan WAD bawaan. WAD komersial **tidak** disertakan dan tidak boleh
disalin dari sumber yang tidak sah.

Mengganti WAD bawaan saat build: taruh berkas lain sebagai `games/doom/wad/freedoom1.wad` (nama berkas dipakai oleh
`games/doom/rioos/doom_wad.S`) lalu `bash linux/build.sh`.

## Yang belum ada

- Suara dan musik Doom belum diimplementasikan (mesin berjalan tanpa audio).
- Pengaturan Doom (sensitivitas, ukuran layar, dll.) tidak disimpan antar-sesi; simpanan permainan (*Save game*) disimpan di
  `~/games/doom`.
- Jaringan/multiplayer tidak dipakai.

Doom adalah merek dagang id Software / ZeniMax. RioOS tidak berafiliasi dengan mereka.
