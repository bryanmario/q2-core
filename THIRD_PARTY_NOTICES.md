# Licenses and Third-Party Notices

This file covers the Q2-Core source code and the `update.tar` in each release.

## 1. Q2-Core and Q2 Pod

Q2-Core is a modified version of [Q2 Pod](https://github.com/DiamondBond/q2-pod) by Diamond Bond and its contributors. It has been changed since November 2026. The changes in each version are listed in [the changelog](docs/changelog.md). This code starts from Q2 Pod's commit [5c44a4d1](https://github.com/DiamondBond/q2-pod/commit/5c44a4d163bc73c9e2c609dc2c80da8589267ada) of November 18, 2026, and includes later changes by its contributors.

Q2 Pod and Q2-Core are licensed under the GNU General Public License, version 3 only (GPL-3.0-only). The full text is in [LICENSE](LICENSE). There is no warranty.

**Source code.** The source for each release is this repository at the tag with the same version number, including the scripts that build `update.tar` (`tools/build.py`).

Parts of Q2 Pod written before version 1.7.2 were published under the MIT License (text in section 5):

> Copyright (c) 2026 Diamond Bond

## 2. Added by Q2 Pod or Q2-Core

### Inter (fonts)

> Copyright 2016 The Inter Project Authors (https://github.com/rsms/inter)

SIL Open Font License 1.1. The full text is in `assets/fonts/Inter-OFL.txt`, and in the firmware at `/release/assets/default/raw/fonts/Inter-OFL.txt`.

The fonts in the firmware are modified versions: cut to fewer characters, with changed spacing and line height, and a play mark added. They are named Q2 Core Sans.

### Surround audio

`surround-44100.wav` and `surround-48000.wav` are under the GNU General Public License, version 2. The license is in `assets/surround/surround-license.txt`. The credits, the origin, and how the files were made are in `assets/surround/surround-notice.txt`. Both texts are also in the firmware, in `/etc`. The original recording, `CCConv.flac`, is in `assets/surround`, with its two unchanged conversions, `recorded-44100.wav` and `recorded-48000.wav`. Since 2026-12-27 the two `surround` files are made from those by `tools/surround_room.py` (shorter, with left and right made alike); the notice states the changes.

### Genre data

`assets/genres.bin` (`/usr/share/q2-genres.bin` in the firmware) is made by `tools/genres.py` from:

- [MusicBrainz](https://musicbrainz.org/) genres, CC0 1.0
- [Wikidata](https://www.wikidata.org/), CC0 1.0
- the genre tree of [beets](https://github.com/beetbox/beets), MIT License (text in section 5):

> Copyright (c) 2010-2016 Adrian Sampson

### Song analyzer

`assets/ear.bin` (`/usr/share/q2-ear.bin` in the firmware) holds what the song analyzer was taught. Its first 64 detectors are from [MusiCNN](https://github.com/jordipons/musicnn), changed to whole numbers, and the rest was taught on the PC with MusiCNN's answers as the example. MusiCNN is under the ISC License:

> Copyright (c) Music Technology Group, Universitat Pompeu Fabra 2019. Code developed by Jordi Pons (www.jordipons.me).
>
> Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby granted, provided that the above copyright notice and this permission notice appear in all copies.
>
> THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

### Tabler Icons

The camera icon in the lock screen pictures, and the arrows of a shuffle button in `tools/art.py`, come from [Tabler Icons](https://github.com/tabler/tabler-icons). MIT License (text in section 5):

> Copyright (c) 2020-2026 Paweł Kuna

### Certificate authorities

`assets/scrobble-ca.pem` (`/etc/scrobble-ca.pem` in the firmware) is a selection from Mozilla's CA certificate store, [converted by curl](https://curl.se/docs/caextract.html). Mozilla Public License 2.0: https://mozilla.org/MPL/2.0/. The file itself is the source form.

### Wallpapers

The Lock Screen photos are not covered by the GPL and may not be taken out and reused.

### In the source code only

These are in this repository but not in `update.tar`:

- **Liberation Sans**, SIL Open Font License 1.1. Digitized data copyright (c) 2010 Google Corporation, Copyright (c) 2012 Red Hat, Inc. See `assets/fonts/LiberationSans-OFL.txt`.
- **TeX Gyre Heros**, GUST Font License. Copyright (c) 2006, 2009 B. Jackowski and J. M. Nowacki (on behalf of TeX Users Groups). See `assets/fonts/GUST-FONT-LICENSE.txt` and `assets/fonts/README-classic-light.txt`.

## 3. Open-source software in Shanling's firmware that Q2-Core changes

Q2-Core is built onto Shanling's Q2 firmware V1.39. These open-source parts of it are modified. The changes were made from September to December 2026, and their source is in the files named.

| Part | License | Changed by |
| --- | --- | --- |
| MPlayer 1.3.0, as `hciplayer` | GPL-2.0-or-later | `tools/peq.py`, `tools/flac.py`, `patch/peq_player.c` and the player files beside it |
| libmad 0.15.1b, Copyright (C) 2000-2004 Underbit Technologies, Inc. (the library itself is unchanged: its synthesis filter's window and arithmetic are in a faster one inside `hciplayer`) | GPL-2.0-or-later | `patch/mp3_msa.c`, `patch/mp3_window.inc` |
| BlueZ 5.66, `bluetoothd` | GPL-2.0-or-later | `tools/build.py` (`patch_avrcp`), `patch/btitem.c`, `patch/btposition.c` |
| Linux kernel modules `soc_aic.ko`, `soc_msc.ko`, `codec_cs43131.ko` | GPL-2.0 | `tools/aic_clocks.S`, `tools/msc_remove.S`, `tools/dac_filter.S` |
| BlueALSA 4.0.0 | MIT | `tools/bt_drop.S`, `tools/bt_silence.S` |
| TagLib | LGPL-2.1 or MPL-1.1 | `tools/build.py` (`patch_id3_frames`), `tools/m4b_cover.S` |
| tslib | LGPL-2.1 | `tools/build.py` (`patch_pthres`) |
| jQuery File Upload 5.40.1, Copyright 2010, Sebastian Tschan | MIT | `tools/build.py` (`WEB`) |

Files nothing uses are left out (`tools/left_out.py`), and unused debugging tables in the remaining programs are blanked.

## 4. Other open-source software in Shanling's firmware

These parts come from Shanling as they are. The Q2-Core project did not build them and does not have Shanling's source code for them, or for Shanling's versions of the parts in section 3. The original source is available from each project.

- **GPL:** Linux 5.10.21 and its modules, BusyBox 1.31.1, BlueZ library and tools, ntfs-3g, mtd-utils, libmad (Copyright (C) 2000-2004 Underbit Technologies, Inc.), GNU Readline 6.3, SACD Ripper (Copyright (c) 2010-2012 by respective authors), libopenaptx 0.2.1, libsamplerate 0.1.8
- **LGPL:** FFmpeg (libavcodec 58.54.100, LGPL-2.1-or-later), GNU C Library 2.28, GLib 2.74.4, ALSA library, AWTK, GNU FriBidi, GNU libiconv, libnl, libqrencode, libcstl
- **GPL with the GCC runtime exception:** libstdc++, libgcc
- **Permissive:** bootstrap (Copyright 2011-2014 Twitter, Inc., MIT), jQuery and jQuery UI (Copyright 2014 jQuery Foundation and other contributors, MIT), Jeditable (Copyright (c) 2006-2013 Mika Tuupola, Dylan Verheul, MIT), curl, Expat, libffi, libjpeg, libpng, zlib, PCRE2, Protocol Buffers, SQLite, ncurses, thttpd, NTP, Shairport, cJSON, wpa_supplicant (Copyright (c) 2003-2019, Jouni Malinen and contributors, BSD), LDAC encoder (Apache-2.0)
- **Other:** D-Bus (AFL-2.1 or GPL-2.0-or-later), libuchardet (MPL-1.1, GPL-2.0 or LGPL-2.1), Fraunhofer FDK AAC (FDK AAC license)

This product includes software developed by the OpenSSL Project for use in the OpenSSL Toolkit (http://www.openssl.org/). This product includes cryptographic software written by Eric Young.

Everything else in Shanling's firmware remains the property of Shanling and its suppliers. It is not covered by the GPL license of Q2-Core.

Q2-Core is not affiliated with Shanling or Apple. Product names and logos are trademarks of their owners.

## 5. MIT License

The following applies to each part above marked MIT, together with its copyright line.

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
