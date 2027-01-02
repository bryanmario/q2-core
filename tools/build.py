#!/usr/bin/env python3
"""Reproducibly patch only the audited Q2 V1.39 ZIP. Requires LLVM, squashfs-tools and ImageMagick.

--logo swaps the boot splash JPEG (320x375); it defaults to assets/boot-logo.jpg.
"""
import argparse, hashlib, io, json, pathlib, re, shlex, struct, subprocess, tarfile, zipfile
from typing import TypeVar
ROOT = pathlib.Path(__file__).resolve().parents[1]
ZIP_SHA = 'e70d0d16e2bfc843f563287d3554c0f746eba31f4a74751b1353b80447ff656d'
DEMO_SHA = '64f6ffbeb8690bda210f32c8d16204fe16bb80fe0b7c10c3926703ac7352b04a'
VERSION = '2.1.0' # Q2 Core's own numbering (its base is Q2 Pod 1.8.8); major.minor.patch, single digits, shown as is (About and release tag)
BETA = 0  # a pre-release's beta number (1-9), 0 for the release itself
REPO = 'bryanmario/q2-core'  # whose releases Network Update fetches (--update-repo) and release.py publishes
# The updater's identity (firmware_v20.info and demo's version literal) must be 5 characters and
# differ from the installed one, so it packs the digits and the beta number: 1.8.0 beta 2 is V1802,
# 1.8.0 itself V1800, so each installs over the betas before it. Releases up to 1.8.0 BETA ended in I
# (1.0.1 was V101I). About shows the stock firmware version and a CFW. Version row with VERSION and
# the edition instead (ringnav_about).
TAG = 'V' + VERSION.replace('.', '') + str(BETA)

def version_ok(version, beta):
    """VERSION is three single digits and BETA one, as TAG packs them; 17.6 or 1.76 would give a 5-character tag too."""
    return bool(re.fullmatch(r'[0-9]\.[0-9]\.[0-9]', version)) and beta in range(10)

def dev_tag(number):
    """--dev build number's tag: V, three base-36 digits and i (V00Ai), so no two test builds share a
    tag, and none equals a release's, and the updater takes each."""
    digits, n = '', (number - 1) % (36**3 - 1) + 1  # 1..ZZZ, then round again
    for _ in range(3): n, d = divmod(n, 36); digits = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ'[d] + digits
    return 'V' + digits + 'i'
BASE = 0xb00000
SCRATCH = 0xc00000  # 1 MB of payload text below it
SCRATCH_MAX = 0x30000  # the most its state may fill, 192 KB: the segment is demo's last, the heap after it
RING_STEP = 48
HOOKS = {
    # USB charging is inhibited before insertion and guarded through enumeration/disconnect.
    'switch_charge_enable': (0x501e2c, 'ringnav_usb_charge', None),
    'config_init': (0x5077b0, 'ringnav_usb_config', 'usb_config'),
    'usb_detect': (0x502c20, 'ringnav_usb_detect', 'usb_detect'),
    'check_usb_status': (0x4f3da8, 'ringnav_usb_status', 'usb_status'),
    'createPlayListItem': (0x51ba8c, 'ringnav_playlist_create', None),
    'playlist_delete_click': (0x4b6438, 'ringnav_playlist_delete', None),
    'localmusic_playlistsmore_page_init': (0x4b6784, 'ringnav_playlistsmore', 'playlistsmore'),
    'on_wm_keydown_before_fun': (0x4f2b4c, 'ringnav_keydown', 'keydown'),
    'on_wm_keyup_before_fun': (0x4f2cf0, 'ringnav', 'keyup'),
    'on_wm_tsdown_before_fun': (0x4f306c, 'ringnav_touch', 'touch'),
    'widget_on_paint_border': (0x670bc0, 'ringnav_paint', 'paint'),
    'widget_invalidate': (0x6710a4, 'ringnav_invalidate', 'invalidate'),  # rowpics.c: whose picture is out of date
    'rotate_32': (0x6e4ee0, 'ringnav_rotate', 'rotate'),  # dither.c: every frame's way to the panel
    'widget_dispatch': (0x67560c, 'ringnav_dispatch', 'dispatch'),
    'on_wm_keylong_fun': (0x4f2e74, 'ringnav_keylong', 'keylong'),
    'playset_equalizer_page_init': (0x4b9e04, 'peq_page_init', None),
    'set_equalizer_value': (0x5073e4, 'peq_stock_eq', 'eq'),
    'select_timezone': (0x507564, 'ringnav_timezone', 'timezone'),
    'timezone_row': (0x4c1c1c, 'ringnav_timezone_row', 'timezone_row'),  # autotime_page's row i (0: the switch)
    # Q2 Core 1.1: Date & Time's rows (datetime_page's builder, from its init and on its return), then Time Zone's
    'datetime_rows': (0x4c62ec, 'ringnav_datetime_rows', 'datetime_rows'),
    # the scan's stop: a dialog sent to the background closes without it (classic_pages.c scan_hide)
    # Wi-Fi Transfer stays on as its page closes (wifi_transfer.c)
    'switch_wifitransport': (0x51d5e0, 'ringnav_wifi_transfer', 'wifi_transfer'),
    'toolsStopUpdateMusic': (0x5dde4c, 'ringnav_stop_update', 'stop_update'),
    # Now Playing's own buttons (Home's row, the bar's): with the queue dismissed, nothing opens (#37o)
    'on_backplay_click': (0x4f2514, 'ringnav_backplay', 'backplay'),
    'home_page_init': (0x53866c, 'coverflow_home', 'home'),
    'localmusic_page_init': (0x538e54, 'ringnav_localmusic', 'localmusic'),
    # Library lists: an Unknown row with no songs is dropped
    'load_localclass_list': (0x51702c, 'ringnav_localclass', 'localclass'),
    'toolsQueryDbTableAndSort': (0x5deef4, 'ringnav_sorted_query', 'sorted_query'),
    'toolsQueryDbTable': (0x5decc4, 'ringnav_library_query', 'dbquery'),
    # An artist's albums tab (getAlbumByAlbumArtist): the same album-artist rewrite
    'toolsQueryContentDbTable': (0x5df2bc, 'ringnav_content_query', 'content_query'),
    'keylock_rows': (0x4c9ed8, 'ringnav_keylock_rows', None),
    'quick_lock': (0x4a18a0, 'ringnav_quick_lock', None),
    'dialog_statusbar_dialog_init': (0x4a24b8, 'ringnav_quick_settings', 'quicksettings'),
    # An Albums row: the album it opens keeps only that album's songs
    'load_album_detaillist': (0x51765c, 'ringnav_album_detail', 'detail'),
    # An artist's tabs: its albums' art keys (navigation.c ringnav_artist_list)
    'load_localartist_list': (0x517b0c, 'ringnav_artist_list', 'artist'),
    # The three songtable writers; Coverflow keeps its album list until one runs.
    'scanAllMusicFile': (0x50ada8, 'coverflow_scan_all', 'scan_all'),
    'scanSpecFolder': (0x50af84, 'coverflow_scan_folder', 'scan_folder'),
    'deleteMusicFromMusicDb': (0x50f244, 'coverflow_delete_song', 'delete_song'),
    # A song's added date: the card's creation stamp, not the access time (coverflow.c)
    'toolsGetFileCreateTime': (0x5d4904, 'ringnav_file_created', 'file_created'),
    'player_play_pause': (0x523ed0, 'ringnav_play_pause', 'pause'),
    # A user's seek stamps a press for hciplayer's wait for the DAC (docs/internals.md#wired-start)
    'player_seek_time': (0x522cf4, 'ringnav_seek_time', 'seek_time'),
    'player_seek_start': (0x522b50, 'ringnav_seek_start', 'seek_start'),
    'mclSetBtVol': (0x5c2f10, 'ringnav_btvol', 'btvol'),
    'mclSetOutputWay': (0x5c1044, 'ringnav_output', 'output'),
    'write_int_config': (0x50207c, 'ringnav_write_config', 'write_config'),
    'main_loop_sleep_default': (0x660420, 'ringnav_sleep', 'sleep'),
    'systemset_about_page_init': (0x4c1500, 'ringnav_about', 'about'),
    # Network Update (patch/netupdate.c): the latest GitHub release to the card's update.tar
    'systemset_fwupdate_page_init': (0x4c89d0, 'ringnav_fwupdate', 'fwupdate'),
    # Podcasts and Audiobooks: folder_page opened at their folder, and Back there leaving it
    'folder_page_init': (0x5379d0, 'ringnav_folder', 'folder'),
    'folder_back': (0x516228, 'ringnav_folder_back', 'folder_back'),
    # Folder's roots: OTG only with a drive plugged in (g_otg_status)
    'folder_load_top': (0x515aa8, 'ringnav_folder_top', 'folder_top'),
    # Videos from Folder view: a video row plays in q2video, not as a song (navigation.c)
    'folder_click': (0x535f14, 'ringnav_folder_click', 'folder_click'),
    # Videos: no input reaches the UI while q2video plays
    'window_manager_dispatch_input_event': (0x6849fc, 'ringnav_input', 'input'),
    # SyncLink's (Eddict Player's) play/pause, previous and next pass the Buttons lock (#113)
    'main_loop_post_key_event': (0x6a2b5c, 'ringnav_post_key', 'post_key'),
    # Key Tone: no click while music plays, and none on the buzzer while headphones or Bluetooth listen
    'buzzeer_switch': (0x501df8, 'ringnav_buzzer', 'buzzer'),
    # Artists (PLAYSET ARTISTTYPE) without a saved choice is Album Artist
    'read_artistype_value': (0x502880, 'ringnav_read_artistype', None),
    # Tag reads: a FLAC's "ALBUM ARTIST" when stock's libtag finds no ALBUMARTIST
    'toolsGetMusicInfo': (0x5dcb48, 'ringnav_music_info', 'music_info'),
    # Embedded art: none from stock's TagLib for an .ogg whose comment header is over OGG_TAGS_MAX (coverflow.c)
    'toolsGetAlbumCover': (0x5db04c, 'ringnav_album_cover', 'album_cover'),
    # ... and none from the PNG or JPEG thumbnailer it calls, for a picture demo would hold whole (coverflow.c)
    'png_thumb': (0x5cf170, 'ringnav_png_thumb', 'png_thumb'),
    'jpeg_thumb': (0x5cdc58, 'ringnav_jpeg_thumb', 'jpeg_thumb'),
    # Folder images and online covers: each picture's size, read before any decoder has it, none for one demo would
    # hold whole (coverflow.c ringnav_picture_info)
    'toolsGetTidalPictureInfo': (0x5db260, 'ringnav_picture_info', 'picture_info'),
    # Power gains Charge limit; Playback gains Artists (Album Artist)
    'systemset_sysset_page_init': (0x4d4240, 'ringnav_systemset', 'systemset'),
    'systemset_display_page_init': (0x4c7268, 'ringnav_display', 'display'),
    'systemset_reset_page_init': (0x4cf1b0, 'ringnav_reset_page', 'reset_page'),  # Clear Liked Songs, and what each does
    'dmr_mainscheduling': (0x514bb4, 'ringnav_dmr_poll', 'dmr_poll'),  # dlna.c
    # Lock screen (patch/lockscreen.c): the built-in wallpapers in the picture list, the Lock screen
    # page's Clock row and the built-ins' thumbnails, and the lock window's wallpaper and Large clock
    'get_screensaver_image': (0x509144, 'lockscreen_images', 'saverlist'),
    'screensaver_rows': (0x4d05a0, 'lockscreen_rows', 'saverrows'),
    'saverscreen_page_init': (0x542f58, 'lockscreen_init', 'saver'),
    # The lock window's cover (unnamed, from its 20 ms timer): repainted once it changes
    'saver_cover': (0x542c2c, 'lockscreen_cover', 'savercover'),
    'save_memoryplay_info': (0x524b18, 'ringnav_savequeue', 'savequeue'),
    # Shutting down: a second of words first, then stock's whole init, which powers off (goodbye.c)
    'poweroff_page_init': (0x5423e8, 'ringnav_goodbye', 'goodbye'),
    # A reboot saves the queue first, as power-off does (playback.c ringnav_reboot): Restart and
    # the firmware update's dialog, which stops the player before it flashes and reboots
    'device_reboot': (0x505a04, 'ringnav_reboot', 'reboot'),
    'dialog_checkfw_dialog_init': (0x4999ac, 'ringnav_checkfw', 'checkfw'),
    'mclLoadPlayList': (0x5c0ac8, 'ringnav_load', 'load'),
    'mclNextSong': (0x5c4170, 'ringnav_next', 'next'),
    # A song put aside for a video is paused with none in hciplayer, which stock takes for a song's end (playback.c)
    'mclAutoChange': (0x5c4c74, 'ringnav_auto_change', 'auto_change'),
    # Lyrics: a local track without a .lrc takes its LYRICS tag (lyrics.c ringnav_lyric)
    'mclLoadExLyric': (0x5c0e84, 'ringnav_lyric', 'lyric'),
    # its .lrc's UTF-8 test, which read 6 bytes and no 4-byte character (lyrics.c ringnav_lrc_utf8)
    'mclIsUtf8WithoutBOM': (0x5bf74c, 'ringnav_lrc_utf8', None),
    # Now Playing's lyrics match (patch/onlinematch.c): LRCLIB alone, in place of stock's Kugou search
    # its ⋯ page: Download Album Lyrics under stock's Download Cover & Lyrics (onlinematch.c)
    'playermore_page_init': (0x53da80, 'ringnav_playermore', 'playermore'),
    # Classic's Search: its tabs' words, after stock's init writes them (navigation.c)
    'dialog_search_dialog_init': (0x4a00ec, 'ringnav_search_init', 'search_init'),
    # The sleep timer's switch as a row, under a set that hides its toolbar (navigation.c)
    'systemset_sleepshutdown_page_init': (0x4d18c4, 'ringnav_sleeptimer', 'sleeptimer'),
    # Screen Off Time: a picker with Never as its last choice, in place of stock's page (navigation.c)
    'systemset_lighttime_page_init': (0x4cb8d4, 'ringnav_lighttime', None),
    # Classic's Set Date and Set Time: the title and the selectors' changes, after stock's init (clock.c)
    'systemset_manualtime_page_init': (0x4cc93c, 'ringnav_manualtime', 'manualtime'),
    # its cover match: MusicBrainz/Cover Art Archive and iTunes candidates, then stock's Kugou search
    'mclPrevSong': (0x5c404c, 'ringnav_prev', 'prev'),
    'mclSetPlayMode': (0x5c1480, 'ringnav_mode', 'mode'),
    'mclSetPlaySpeed': (0x5c1510, 'ringnav_speed', 'speed'),
    'mcl_open_preload': (0x5beaf8, 'ringnav_open_preload', 'open_preload'),
    # Manual Next/Prev: at the queue ends stock wraps or loads the next folder without mclNextSong
    'player_change_music': (0x5237e4, 'ringnav_change', 'change'),
    'mcl_preload': (0x5bedcc, 'ringnav_preload', 'preload'),
    'memeory_startplayer': (0x524cb4, 'ringnav_memory', 'memory'),
    'systemset_powermanager_page_init': (0x4cdfd4, 'ringnav_powermanager', 'power'),
    # Standby limit: the suspend to RAM between the RTC wake alarm's set and clear
    'toolsIntoStandby': (0x5d50c0, 'ringnav_standby', 'standby'),
    # Standby's card driver reload: no removed and inserted toasts on the wake
    'check_cardmount_status': (0x4f41c4, 'ringnav_cardmount', 'cardmount'),
    # Every settings save: one at a time, on a copy that replaces the file by rename (system.c)
    'toolsWriteConfig': (0x5d4234, 'ringnav_config_write', 'config_write'),
    'playset_playset_page_init': (0x4bd640, 'ringnav_audioset', 'audioset'),
    # Bluetooth's list, rebuilt on every search and link change, gains Resume on connect
    'btmenu_rows': (0x4c4068, 'ringnav_btrows', 'btrows'),
    # The Wi-Fi page's list, rebuilt whole on every scan and link change (wifi_rows.c)
    'wifimenu_rows_build': (0x4d5fe0, 'ringnav_wifirows', 'wifirows'),
    'mclStartPlayer': (0x5c3c4c, 'ringnav_start_player', 'start_player'),
    # View Queue's row and Up Next's (navigation.c): a picked queue index, kept in advanced play's order
    'player_start_queue': (0x5248b0, 'ringnav_start_queue', 'start_queue'),
    # A list pick of the playing file only asks (playback.c)
    'player_start': (0x52460c, 'ringnav_player_start', 'player_start'),
    # Card apps (patch/addon.c): USB mode's page, before it unmounts the card, ends them first
    'usbmode_page_init': (0x546968, 'ringnav_usbmode', 'usbmode'),
    # Ratings (ratings.c rate_bind): Now Playing's heart, held, opens the picker
    'playing_page_init': (0x541e54, 'ringnav_playing', 'playing'),
    # The Wi-Fi signal (system.c ringnav_wifi_signal): the driver's rx_signal instead of an ioctl
    # that takes the radio out of power save; the status bar and the network monitor (a bal) poll it
    'networkGetWifiSignal': (0x5c6118, 'ringnav_wifi_signal', None),
    'playlist_rebuild': (0x4b55b4, 'ringnav_playlist', 'playlist'),
    'widget_on_paint_background': (0x673c9c, 'ringnav_paint_bg', 'paint_bg'),
    'bigcover_page_init': (0x531608, 'ringnav_bigcover', 'bigcover'),
    # Update Library's page: Full Update (library_scan.c)
    'updatemusic_page_init': (0x546014, 'ringnav_updatemusic', 'updatemusic'),
    # Every window's asset (window_open's): Centred Now Playing's page (navigation.c ringnav_ui_load)
    'ui_loader_load_widget_with_parent': (0x66b2b4, 'ringnav_ui_load', 'ui_load'),
    # Status bar's 1 s tick: the payload's play state, before any paint (navigation.c bar_sync)
    'systembar_showface': (0x5452d0, 'ringnav_showface', 'showface'),
    'style_get_color': (0x66148c, 'ringnav_style_color', 'color'),
    'image_manager_add': (0x65baf4, 'ringnav_image_add', 'image'),
    # Song rows: no format badge (navigation.c ringnav_badge)
    'list_get_img_pic': (0x5100ac, 'ringnav_badge', None),
    # Every scrolling label's start: its delay and pace (navigation.c ringnav_hscroll_start)
    'hscroll_label_start': (0x5ff45c, 'ringnav_hscroll_start', 'hscroll_start'),
    # Drop a row's scrolling labels from the list's focus handlers before the row loses its parent
    'widget_vtable_on_detach_parent': (0x67f7cc, 'ringnav_detach_parent', 'detach_parent'),
    # Smart Wi-Fi (smart_wifi.c smart_poll): the Wi-Fi page wakes the radio before it reads g_wififlag
    # Smart Wi-Fi (smart_wifi.c smart_hold): stock actions that check the link once, held while the
    # radio comes back. Streaming's Tidal row (stream_page_init's row click), Network service's rows
    # (Wi-Fi transfer only) and Now Playing More's Download Cover & Lyrics (its row's case); none has
    # a symbol.
    # Scan Folders' row click: a tap on a folder with no folders inside ticks it (scan_folders.c)
    'specfolder_click': (0x5434b4, 'ringnav_specfolder_click', 'specfolder_click'),
    # ... and its ticks kept from folder to folder: taken as stock leaves a folder (into one, back out), put back on
    # the one it lists, dropped by Cancel and all scanned by the Scan button's click, which has no symbol
    'specfolder_enter': (0x516900, 'ringnav_specfolder_enter', 'specfolder_enter'),
    'specfolder_back': (0x516c68, 'ringnav_specfolder_back', 'specfolder_back'),
    'on_cancelchoice_onclick': (0x543124, 'ringnav_cancelchoice', 'cancelchoice'),
    'specfolder_scan': (0x544158, 'ringnav_specfolder_scan', 'specfolder_scan'),
}
# The payload's stock_<name>_trampoline, the hooks' third element, resumes each hook past its 3-word PIC
# prologue.
# Every audited stock PIC prologue resolves this GOT base.
GP = 0xa40120
# style_get_gradient has no PIC prologue. It is a leaf that null-checks the style and its
# vtable, then tail-calls get_gradient (+0x18); its first two words (beqz a0; nop) become the jump
# and the payload does the whole of it. The third word is pinned too, so the layout is the audited one.
GRADIENT_LEAF = ('style_get_gradient', 0x66145c, 'ringnav_style_gradient', (0x10800009, 0, 0x8c820000))
# Videos: window_manager_paint is a leaf too (null-checks the manager and its vtable at +0x94, then
# tail-calls paint, +0xc); the payload does the whole of it and skips it while q2video plays.
WM_PAINT_LEAF = ('window_manager_paint', 0x6849cc, 'ringnav_wm_paint', (0x10800009, 0, 0x8c820094))
# The UI loop's input queue has one way in, main_loop_queue_event, a leaf too (null-checks the loop, its
# queue_event slot at +0x18 and the request, then tail-calls the slot); the payload does the whole of it
# and keeps the touch thread's empty events out of the queue (playback.c ringnav_queue_event).
QUEUE_LEAF = ('main_loop_queue_event', 0x6603c8, 'ringnav_queue_event', (0x10800008, 0, 0x8c990018))
# Videos' player (patch/video.c): a separate executable against the rootfs's own libraries,
# with display_logo's inode metadata.
HELPER, HELPER_LIKE = 'usr/bin/q2video', 'usr/bin/display_logo'
HELPER_LIBS = ['lib/libc-2.28.so', 'lib/libpthread-2.28.so', 'usr/lib/libasound.so.2.0.0']
# Song info for a car (Q2 Core 1.5.1): BOOT_HOOK starts q2mpris beside the player; it hands btmeta.c's record to
# bluetoothd as a media player, and sleeps between records.
MPRIS = 'usr/bin/q2mpris'
# Start Mix's song analyzer (patch/ear.c), run by analyze.c; what it was taught is assets/ear.bin.
EAR = 'usr/bin/q2ear'
EAR_LIBS = ['lib/libc-2.28.so', 'lib/libm-2.28.so', 'usr/lib/libmad.so.0.2.1']
MPRIS_LIBS = ['lib/libc-2.28.so', 'lib/libpthread-2.28.so', 'usr/lib/libdbus-1.so.3.19.15']
# Rockbox dual boot (docs/boot.md#rockbox): S90play starts Rockbox whenever the card has it, as an
# iPod with Rockbox does. Play/Pause held at power-on (patch/boot.c reads the key) or Rockbox's
# exit 0x51 (Boot stock OS) starts Q2 Pod for that session only. boot-target selects the next
# power-on default (missing or invalid retains Rockbox). ponytail: the card's mount is awaited (up to 3 s without a card)
# unless Q2 Pod was asked for, as the card probe can't tell "no card" from "not yet". Rockbox runs
# with the launcher contract in its tools/shanlingq2/README; demo starts when it exits, or when the
# card has none. demo keeps its argv[0], which checkappprocess.sh pgreps for. iPod's Home Rockbox row
# (navigation.c rockbox_open) leaves ROCKBOX_FLAG and kills demo: Rockbox runs again, its
# watchdog stopped in case demo's kill was not reached, then demo once more. Any other end of demo
# ends the loop, so the watchdog reboots as stock's would. Wi-Fi is off while Rockbox runs (WIFI_OFF).
REMOTE = 'usr/bin/q2remote'
S90PLAY = 'etc/init.d/S90play'
# Startup Screen (docs/boot.md#startup-screen): Settings makes a picked video fit (bootanim.c: at most ANIM_MAX_S, 30 fps
# and 720p; what is kept is at most 1 MB) into ANIM, or makes a picked image into STARTUP_IMAGE, filling the screen
# and turned as the framebuffer is. The splash plays the clip through q2video's boot mode, which fits it as it plays
# (LOGO_HOOK). Only one of the two is ever there. ANIM_FLAG is there from before the splash's
# background job starts until the clip's end, and S90play waits for it to go (ANIM_HOOK, BOOT_HOOK), so nothing
# takes the screen mid-way. A clip ffmpeg can't play shows the splash as if there were none.
# Until 1.6.7 the animation was a GIF (ANIM_OLD): the splash removes one left from then, with its first frame.
ANIM, ANIM_FLAG, ANIM_MAX_S = '/mnt/data/startup.mp4', '/tmp/q2-bootanim', 5  # bootanim.c CLIP_MS
ANIM_OLD = '/mnt/data/startup.gif'
ANIM_OLD_SIZE = '/mnt/data/q2-old-gif'  # 1.7.0: that GIF's and its first frame's bytes, for Reports/startup-size.txt
ANIM_FIRST = '/mnt/data/startup-first.jpg'  # 1.2.5: its first frame, shown first (bootanim.c FIRST_DST)
STARTUP_IMAGE = '/mnt/data/startup.jpg'  # startup.c IMAGE_DST: shown before a card boot logo
ANIM_HOOK = (b'        jpeg_display &\n',
             b'        [ -f %s ] && : >%s\n        jpeg_display &\n' % (ANIM.encode(), ANIM_FLAG.encode()))
BOOT_HOOK = (b'    /release/bin/demo &\n', f'''    (
        c=/mnt/data/q2-crash.log
        m=/mnt/data/q2-state
        [ -f $m ] && {{
            [ -f $c ] || {{
                echo "== date"; date
                echo "== demo did not end: a forced restart, or the battery ran out"
            }} > $c
            {{ echo "== last state"; ls -l $m; cat $m; }} >> $c
            # Coverflow's open never finished (coverflow.c cf_trace): the phase it reached
            [ -f /mnt/data/q2-cf-trace ] && {{ echo "== cover flow"; cat /mnt/data/q2-cf-trace; }} >> $c
            # The UI loop stalled (system.c stall_write): what its thread was doing
            [ -f /mnt/data/q2-stall ] && {{ echo "== stall"; cat /mnt/data/q2-stall; }} >> $c
            rm -f $m
        }}
        rm -f /mnt/data/q2-cf-trace /mnt/data/q2-stall
        [ -f $c ] && mv -f $c $c.1  # kept on /mnt/data, one start back (CARD_LOGS)
        # the boot animation plays to its end while the player loads behind it: the player shows nothing until the
        # flag goes (bootanim.c startup_held; q2video removes it as the clip ends), so no loading time follows it
        (
        i=0; while [ -e {ANIM_FLAG} ] && [ $i -lt {ANIM_MAX_S * 10 + 30} ]; do usleep 100000; i=$((i+1)); done
        # still playing (a slow Q2): the player takes the screen now, so the animation's ffmpeg (its pid is in the
        # flag, LOGO_HOOK) stops; the flag goes first, so the splash hook doesn't draw the logo over the player as it
        # would for a GIF ffmpeg can't play
        [ -e {ANIM_FLAG} ] && {{ p=$(cat {ANIM_FLAG} 2>/dev/null); rm -f {ANIM_FLAG}; [ -n "$p" ] && kill -9 $p 2>/dev/null; }}
        ) &
        # Every register in the kernel log when a signal ends demo or a helper (show_regs), where a fault otherwise
        # leaves its address, epc and ra alone; the crash log keeps the log's end (docs/boot.md#rockbox-from-home)
        echo 1 > /proc/sys/kernel/print-fatal-signals
        # demo's stderr (docs/boot.md#rockbox-from-home): stock starts its Bluetooth and Wi-Fi helpers from demo,
        # so they inherit it and their reasons for failing land here, in RAM, instead of on the serial console;
        # emptied once a minute past 512 KB (O_APPEND keeps demo writing at its end), its tail goes in the crash
        # log. stdout stays on the console as stock's; --dev takes both (LOG_HOOK)
        (while sleep 60; do n=$(wc -c 2>/dev/null </tmp/q2-demo.err); [ "${{n:-0}}" -gt 524288 ] && : >/tmp/q2-demo.err; done) &
        mkdir -m 700 -p /tmp/q2-bt  # btmeta.c's record for q2mpris (MPRIS)
        while :; do
            /usr/bin/q2mpris 2>>/tmp/q2-demo.err &
            /release/bin/demo 2>>/tmp/q2-demo.err
            s=$?
            kill $! 2>/dev/null; wait $! 2>/dev/null  # it takes its player back before it goes
            rm -f /tmp/q2-bt/nowplaying
            break  # Q2 Core: one run (Q2 Pod looped here to hand over to Rockbox and back)
        done
        # 0 and 143 are a power-off's, but a clean end (ringnav_clean_end) removes $m first: still there, it wasn't one
        case $s in 0|143) [ -f $m ] || s= ;; esac
        if [ "$s" ]; then
            {{
                echo "== date"; date
                echo "== demo exit $s"
                # the OOM killer's own lines from all of dmesg: its task dump can push them out of the tail
                echo "== oom"; dmesg | grep -E 'invoked oom-killer|oom-kill:|Killed process|oom_reaper'
                echo "== dmesg"; dmesg | tail -n 200
                echo "== meminfo"; cat /proc/meminfo
                echo "== ps"; ps
                [ -f /tmp/q2-scan-file ] && {{ echo "== last scanned"; cat /tmp/q2-scan-file; }}
                [ -f /tmp/q2-scan.log ] && {{ echo "== scan"; tail -n 60 /tmp/q2-scan.log; }}
                [ -f /tmp/q2-art-file ] && {{ echo "== last art"; cat /tmp/q2-art-file; }}
                [ -f /tmp/q2-art.log ] && {{ echo "== art"; tail -n 60 /tmp/q2-art.log; }}
                [ -f /tmp/q2-demo.err ] && {{ echo "== stderr"; tail -n 60 /tmp/q2-demo.err; }}
                [ -f /tmp/q2-demo.log ] && {{ echo "== q2-demo.log"; tail -n 200 /tmp/q2-demo.log; }}
            }} > $c.tmp 2>&1; mv $c.tmp $c
            sync
        fi
    ) &
'''.encode())
# --logs only, for test builds: the crash log and what the startup video takes go to the card's Reports folder.
CARD_LOGS = (b'        [ -f $c ] && mv -f $c $c.1  # kept on /mnt/data, one start back (CARD_LOGS)\n', f'''        [ -f $c.1 ] && (  # Q2 Core 2.0.1: the one a release kept inside, once
            i=0
            while [ $i -lt 60 ] && ! grep -q ' /mnt/mmc ' /proc/mounts; do usleep 500000; i=$((i+1)); done
            grep -q ' /mnt/mmc ' /proc/mounts && mkdir -p /mnt/mmc/Reports || exit
            cp $c.1 /mnt/mmc/Reports/q2-crash-before.log && sync && rm -f $c.1
        ) &
        [ -f $c ] && (
            i=0
            while [ $i -lt 60 ] && ! grep -q ' /mnt/mmc ' /proc/mounts; do usleep 500000; i=$((i+1)); done
            grep -q ' /mnt/mmc ' /proc/mounts || exit
            # the card keeps the two before it: q2-crash.log.1, then .2; they move only once the copy is
            # whole (a full card or a power cut leaves them, and the log stays on /mnt/data)
            # Q2 Core: in the card's Reports folder, not loose at its top
            mkdir -p /mnt/mmc/Reports || exit
            l=/mnt/mmc/Reports/q2-crash.log
            cp $c $l.new && sync || exit
            [ -f $l.1 ] && mv -f $l.1 $l.2
            [ -f $l ] && mv -f $l $l.1
            mv -f $l.new $l && sync && rm -f $c
        ) &
        # Q2 Core 1.7.0: Reports/startup-size.txt, what the startup video takes of /mnt/data beside the GIF it replaced
        # (ANIM_OLD_SIZE, noted by the splash as it removed one). Each counts its first frame too. A diagnostic, as the
        # other logs.
        [ -f {ANIM_OLD_SIZE} ] || [ -f {ANIM} ] && (
            i=0
            while [ $i -lt 60 ] && {{ [ -e {ANIM_FLAG} ] || ! grep -q ' /mnt/mmc ' /proc/mounts; }}; do usleep 500000; i=$((i+1)); done
            grep -q ' /mnt/mmc ' /proc/mounts && mkdir -p /mnt/mmc/Reports || exit
            l=/mnt/mmc/Reports/startup-size.txt; v=0; j=0; g=0; k=0
            [ -f {ANIM} ] && {{ v=$(wc -c <{ANIM}); [ -f {ANIM_FIRST} ] && j=$(wc -c <{ANIM_FIRST}); }}
            [ -f {ANIM_OLD_SIZE} ] && read g k <{ANIM_OLD_SIZE}
            {{ echo "Startup Animation: GIF vs Video"; date; echo; df -k /mnt/data | tail -n 1 | awk -v v=$v -v j=$j -v g=$g -v k=$k '
                function row(name, b) {{ printf "%s: %.2f MB (%d KB), %.1f%% of the space\\n", name, b / 1048576, (b + 1023) / 1024, 100 * b / all }}
                {{
                    all = $(NF - 4) * 1024
                    printf "Space inside the Q2: %.1f MB (%.1f MB used, %.1f MB free)\\n\\n", all / 1048576, $(NF - 3) / 1024, $(NF - 2) / 1024
                    if (g > 0) row("Old GIF", g + k); else print "Old GIF: not measured, it was gone before this version"
                    if (v > 0) row("Video", v + j); else print "Video: none picked yet. Pick one in Startup Screen, then restart."
                    if (g > 0 && v > 0) {{
                        if (g + k > v + j) printf "\\nThe video takes %.0f%% less space: %.1f times smaller.\\n", 100 - 100 * (v + j) / (g + k), (g + k) / (v + j)
                        else print "\\nThis video is not smaller than the old GIF."
                    }}
                    print "\\nEach size is the file plus the first frame the Q2 makes from it."
                    print "Most the Q2 keeps: a GIF up to 2 MB before, a video up to 1 MB now."
                }}'; }} >$l.new && mv -f $l.new $l && sync
        ) &
'''.encode())
# User boot logo (docs/boot.md#custom-boot-logo): demo copies the card's to /mnt/data, which
# S10mount_ubifs mounts before the splash; without it, the built-in one, or under Light Mode
# (LIGHT=1 in config.ini, also on /mnt/data) its light twin, which iPod builds of the default logo ship.
S11LOGO = 'etc/init.d/S11logo_display_shell'
LOGO, LOGO_LIGHT = 'release/assets/default/raw/images/xx/logo.jpg', 'release/assets/default/raw/images/xx/logo-light.jpg'
REMOTE_HOOK = (b'/usr/bin/dbus-daemon --config-file=/etc/dbus-1/system.conf\n',
               b'/usr/bin/dbus-daemon --config-file=/etc/dbus-1/system.conf\n/usr/bin/q2remote &\n')
# --dev only (docs/remote.md#log): demo's console output, and hciplayer's, which inherits it, in RAM, so
# emptied once a minute past 4 MB (O_APPEND keeps demo writing at its end), in place of the release's stderr
# file and its cap. In BOOT_HOOK's start path.
LOG_HOOK = (b'        (while sleep 60; do n=$(wc -c 2>/dev/null </tmp/q2-demo.err); [ "${n:-0}" -gt 524288 ] && : >/tmp/q2-demo.err; done) &\n'
            b'        mkdir -m 700 -p /tmp/q2-bt  # btmeta.c\'s record for q2mpris (MPRIS)\n'
            b'        while :; do\n            /usr/bin/q2mpris 2>>/tmp/q2-demo.err &\n            /release/bin/demo 2>>/tmp/q2-demo.err\n',
            b'        (while sleep 60; do n=$(wc -c 2>/dev/null </tmp/q2-demo.log); [ "${n:-0}" -gt 4000000 ] && : >/tmp/q2-demo.log; done) &\n'
            b'        mkdir -m 700 -p /tmp/q2-bt  # btmeta.c\'s record for q2mpris (MPRIS)\n'
            b'        while :; do\n            /usr/bin/q2mpris >>/tmp/q2-demo.log 2>&1 &\n            /release/bin/demo >>/tmp/q2-demo.log 2>&1\n')
# --dev only: the wheel's frame log (playback.c wl_flush) and stale-press notes (navigation.c stale_note) go to the
# card's q2-wheel.log, appended, when the card is up, up to 256 KB. In BOOT_HOOK's start path.
WHEEL_LOG_HOOK = (b'        echo 1 > /proc/sys/kernel/print-fatal-signals\n',
                  b'        w=/mnt/data/q2-wheel.log\n'
                  b'        [ -f $w ] && (\n'
                  b'            i=0\n'
                  b"            while [ $i -lt 60 ] && ! grep -q ' /mnt/mmc ' /proc/mounts; do usleep 500000; i=$((i+1)); done\n"
                  b"            grep -q ' /mnt/mmc ' /proc/mounts || exit\n"
                  b'            c=/mnt/mmc/q2-wheel.log\n'
                  b'            n=$(wc -c 2>/dev/null <$c)\n'
                  b'            [ "${n:-0}" -lt 262144 ] || { rm -f $w; exit; }\n'
                  # renamed first: a flush after this makes a new file for the next boot
                  b'            mv -f $w $w.m && cat $w.m >> $c && sync && rm -f $w.m\n'
                  b'        ) &\n'
                  b'        echo 1 > /proc/sys/kernel/print-fatal-signals\n')
BLUEALSA = 'usr/bin/bluealsa'
# Its launcher: keep the A2DP transport open 5 s after hciplayer closes the PCM (a stop, a skip, a cold start), so
# a track change doesn't restart the stream (true-wireless buds started one ear first).
# Q2 Core 1.2.9 (a car, Reports/bluetooth-log.txt from 1.2.7): with no -p, bluealsa takes both A2DP roles,
# and the car, finding a sink, streamed to the Q2 (bluealsa's "Missing RTP packets"): Shanling's receiver mode
# (receiver 1, 2) and a link dropped and made again every 2 s. 1.2.2 dropped the receiver page's event, not the
# role. Q2 Core plays its own music and receives none: the source role only, so nothing can stream to it.
BLUEALSA2 = 'usr/bin/bluealsa2'
BT_KEEPALIVE = (b'bluealsa -c LDAC', b'bluealsa -p a2dp-source --keep-alive=5 -c LDAC')
# Q2 Core 1.3.1 (a car on 1.3.0: the Q2 still a receiver): 1.2.9's -p did nothing. Shanling's bluealsa, its
# options read, writes both A2DP roles on whatever -p said (main: li a1, 0x101; sh a1, config.enable.a2dp_source,
# the sink's byte beside it), and registers a sink endpoint per codec with BlueZ, so a car found a speaker in the
# Q2 and took it. The li becomes 1: source only, no sink endpoint, nothing for the other side to stream to.
BT_ROLES = (0x403ef4, 0x24050101, 0x24050001)
# The Bluetooth daemon, BlueZ 5.66: avdtp_new's "stream_setup = TRUE; dc_timeout = DISCONNECT_TIMEOUT", for a connection
# the other side opens. BlueZ's timeout is 1 s and stock's build has 30, so a car that leaves the stream to the Q2
# was silent for 30 s. Back to 1, here only; see docs/internals.md, Bluetooth stream setup.
BLUETOOTHD = 'usr/bin/bluetoothd'
# sw $v1, 0x45c($s0); li $v1, 30 or 1; ...; bal avdtp_connect_cb; sw $v1, 0x458($s0)
BT_GRACE = tuple(bytes.fromhex(f'5c0403ae {li} 25300002 180002ae 25202002 0c82998f d4393927 b2fe1104 580403ae')
                 for li in ('1e000324', '01000324'))
SCROBBLE_CA = 'etc/scrobble-ca.pem'
# DROP is acknowledged before the encoder handles its signal. Flush in the control
# thread instead, so a delayed signal cannot discard the next track's first PCM.
BT_DROP = 0x40cb30
BT_DROP_HANDLER = 0x41478c
BT_DROP_PAYLOAD = 0x450000
# Return address -> PCM ffb_t offset from the caller's io state. The last caller
# is Q2's LDAC loop, which accumulates 256 samples in saved s6/s7 instead of ffb_t.
BT_PCM_CALLERS = ((0x40647c, 0x74), (0x4150bc, 0x34), (0x41744c, 0x98),
                  (0x4180f4, 0x34), (0x418c64, 0x60), (0x41a6cc, None))
# A skip left the encoder without PCM for ~400 ms and stock sent no packets, so the headset's buffer
# ran dry: tools/bt_silence.S, linked at BT_SILENCE, returns silence from Drain's timeout instead,
# for up to BT_SILENCE_SAMPLES (interleaved: 2 s at 48 kHz stereo, 1 s at 96 kHz) after real PCM.
BT_SILENCE, BT_SILENCE_SAMPLES = 0x450400, 192000
# (address, stock word, patched with: j or jal to a bt_silence.S symbol, or a word):
# poll's timeout, poll's timeout path (its delay slot takes the moved move a1,zero), the PCM read,
# and the signal jump table's PAUSE entry: demo pauses hciplayer before some skips, so PAUSE takes
# Drain's case (a 100 ms poll, then the fill) instead of polling again unbounded.
BT_SILENCE_SITES = ((0x41463c, 0x8e460030, 'j', 'timeout'), (0x414664, 0x00002825, 'j', 'fill'),
                    (0x414668, 0x0c10c2a8, None, 0x00002825), (0x414734, 0x0c10504b, 'jal', 'read'),
                    (0x42d07c, 0x0041461c, None, 0x00414780))
# platform_init's crash watchdog forks pgrep every 2 s; 10 s is still quick to reboot a dead UI.
WATCHDOG = 'usr/bin/checkappprocess.sh'
WATCHDOG_SLEEP = (b'\tsleep 2\n', b'\tsleep 10\n')
# The config a reset copies to /mnt/data: Enlarged Album Art (10 s wait) and Standby start off. So does stock's Wheel Function: Q2 Pod runs stock in Volume Mode whatever the key holds (WHEEL_MODE), and a Q2 reset here and returned to stock gets Menu Mode, the default stock's changelog names and a missing key gives (the shipped file says 1).
DEFAULT_CONFIG = 'release/assets/default/raw/config.ini'
DEFAULT_CONFIG_OFF = (b'COVERMODE', b'STANDBYMODE', b'WHEELMODE')
DEFAULT_ZONE = 7 # New York, in TIMEZONES
KB_T9 = 'release/assets/default/raw/ui/kb_default_t9.bin'
KB_T9_LAYOUT = ((b'default(x=0,y=60,w=100%,h=260)', b'default(x=0,y=72,w=100%,h=248)'),
                (b'default(x=0,y=40,w=100%,h=221)', b'default(x=0,y=04,w=100%,h=221)'))
def default_config(config):
    for key in DEFAULT_CONFIG_OFF:
        check(config.count(b'\n%s=1\n' % key) == 1, 'Unexpected default config.ini')
        config = config.replace(b'\n%s=1\n' % key, b'\n%s=0\n' % key)
    # Stock's ends without a newline, so the first section a save added came out as NAVHIDE=0[Q2POD], which no read
    # finds: the first Q2 Pod setting saved after a reset was lost once.
    # Q2 Core is American English only: with a LANGUAGE the first boot's guide never asks for one.
    check(config.count(b'[SYSSET]\n') == 1 and b'\nLANGUAGE=' not in config, 'Unexpected default config.ini language')
    config = config.replace(b'[SYSSET]\n', b'[SYSSET]\nLANGUAGE=2\n')
    # A new player starts on New York (TIMEZONES[7]), not stock's Shanghai (22).
    check(config.count(b'\nTIMEZONE=22\n') == 1, 'Unexpected default config.ini time zone')
    config = config.replace(b'\nTIMEZONE=22\n', b'\nTIMEZONE=%d\n' % DEFAULT_ZONE)
    # Auto Power Off starts at 10 minutes (navigation.c's apo page), not off: a player put down after its music stops
    # is found with its battery. Only a first start's or a reset's config: one already saved stays as it is.
    check(config.count(b'\nSAVEPOWERMODE=0\n') == 1, 'Unexpected default config.ini auto power off')
    config = config.replace(b'\nSAVEPOWERMODE=0\n', b'\nSAVEPOWERMODE=4\n')
    return config if config.endswith(b'\n') else config + b'\n'
# toolsSetRtcTime's command, with its padding; -u keeps the RTC in UTC. See docs/internals.md#clock.
RTC_WRITE = (b'hwclock -w\0\0', b'hwclock -wu\0')
# toolsGetRtcTime's boot read (platform_init, once select_timezone has exported TZ), with its padding: -u reads the
# RTC as the UTC RTC_WRITE keeps there, not as local time, which put the clock off by the zone's offset every boot.
RTC_READ = (b'hwclock -s\0\0', b'hwclock -su\0')
# network_checkstatus's command once Wi-Fi connects (its digit at file offset 0x389fdd): stock turns
# the radio's power save (LPS) off for the whole connection; 2 restores the driver's own default,
# PS_MODE_MAX. See docs/internals.md#battery.
WIFI_LPS = (b'rtwpriv wlan0 pm_set lps=0\0', b'rtwpriv wlan0 pm_set lps=2\0')
# Now Playing's info page: its one fill (0x53f798), a bal, becomes jal ringnav_np_info, which tidies the lines.
NP_INFO_CALL = 0x540e28
# ... and its 250 ms timer's (0x541330) one call of its update (0x540a28), a bal, becomes jal ringnav_np_tick, which
# rests it while the screen is off.
NP_TICK = 0x541360
# Now Playing's A-B markers (0x53f5c4): its three calls of their x (0x53f4f8), each a bal, become jal ringnav_ab_x,
# which puts them on Classic's bar as ipod_times fitted it to the track.
AB_X_CALLS = (0x53f698, 0x53f714, 0x53f724)
# Songs' row bind (0x4ab378): a record with no artist gets stock's "Unknown Artist" through this getFormatString jalr,
# which becomes jal ringnav_song_unknown.
SONG_UNKNOWN_CALL = 0x4ab594
# ... and its cover: the one bal to 0x4ab044 becomes jal ringnav_song_art (navigation.c).
SONG_ART_CALL = 0x4ac574
# table_client's load loop: its on_load_data jalr becomes jal ringnav_table_load, which calls it and
# then re-picks the row's faces for the text it bound (the load is lw t9, TABLE_LOAD_DATA(s4) at -0x14).
TABLE_LOAD_CALL = 0x5e0d5c
# Folder row names are text, not printf formats ("99% Invisible" crashes stock's formatter).
# tk_strncpy writes its terminator at n, so reserve the last byte of the 512-byte buffer.
FOLDER_NAME = ((0x5367b0, 0x24050200, 0x240601ff),  # a2 = 511
               (0x5367bc, 0x8f99a7c8, 0x8f99b034),  # tk_snprintf -> tk_strncpy
               (0x5367c4, 0x8e260008, 0x8e250008))  # a1 = record->name
# mclNextSong's shuffle pick; the payload calls the stock pick, then applies a pending Play next.
SHUFFLE_CALL = (0x5c43a4, 0x0411e7ca)  # bal mcl_shuffle_pick; its delay slot (a0=1) stays
# Hold Return: only on_wm_keylong_fun's final Home call (bal) changes; all stock gates and its release
# guard precede it. It becomes jal compact_now_playing (docs/ipod.md#hold-return).
HOLD_RETURN = (0x4f305c, 0x04111201)
# Hold Play/Pause and Return: input_device_status' long press is 1000 ms for every key but 232 (unused on the
# Q2). The key-down's lw $t9 timer_add becomes move $a3, $s3 (the key) and its jalr jal ringnav_hold_timer; the
# timer's bal input_device_status_find_key_long_press_info becomes jal ringnav_hold_info. Both give KEY_HOLD_MS
# to those two keys (patch/navigation.c, docs/internals.md#queue-menu).
HOLD_KEYS = ((0x6b7608, 0x8f99b228, 0x02603825, None), (0x6b7618, 0x0320f809, None, 'ringnav_hold_timer'),
             (0x6b7968, 0x0411ffa4, None, 'ringnav_hold_info'))
# V1.39's input_device_status takes a key-down for a press it has ended (should_abort: the window in front changed
# under it) as a new press: it clears the key's record and times it again, where V1.32's kept the record and dropped the
# key until its release. The Q2's buttons repeat their down while held, so a hold that opened a window came back to life
# in it: its release was delivered there (Play/Pause played or paused under its own menu, #303) and the hold fired again
# once the new time had run. The branch past the clearing is taken always, as V1.32's code
# (docs/internals.md#queue-menu).
KEY_ABORTED = (0x6b75ac, 0x10400011, 0x10000011)
# The long-press timer marks a key's record emitted once its hold's dispatch returns. Centre's hold runs Shut Down?'s
# modal loop inside that dispatch and its release empties the record there, so the mark stayed on the empty record and
# the next key to take it had no hold, once. li $v0, 1 becomes lw $v0, 0($s5), the record's key.
KEY_EMITTED = (0x6b7a78, 0x24020001, 0x8ea20000)
# device_standby's bal awake_screen after the resume from Standby becomes li $v0, 1: the screen stays dark,
# so the resuming key acts as it does dark (Play plays, centre wakes).
STANDBY_WAKE = (0x505ed8, 0x0411ff1d, 0x24020001)
# config_init reads SYSSET NAVHIDE and WHEELMODE, V1.39's Show Navigation Bar and Wheel Function, into g_navhide_flag and
# g_wheelmode. Q2 Pod's themes own the bar and every list's box, and its wheel is built on stock's Volume Mode (1): NAVHIDE's
# sb stores $zero (the bar shown) and WHEELMODE's movz $v0, $zero, $v1 becomes li $v0, 1, whatever the keys hold. Neither
# key is written, and stock's two rows are not offered (navigation.c ringnav_display, ringnav_systemset).
NAV_SHOWN = (0x50860c, 0xa0620000, 0xa0600000)  # the sb in the delay slot of config_init's 36th memset, as before
WHEEL_MODE = (0x508650, 0x0003100a, 0x24020001)
# config_init reads SYSSET LANGUAGE (0 when missing, Simplified Chinese) with atoi into g_language, which awtk_configinit
# hands switch_language at boot. Q2 Pod is English only (its Language row hidden, only en_US.bin rebuilt), so the atoi
# call becomes li $v0, 2, en_US's index, whatever an older version saved; the key is never written. ponytail: stock's
# first-boot guide (no LANGUAGE key: a new unit or a reset) still lists languages, and a pick there lasts until the next boot.
LANGUAGE_EN = (0x5082d0, 0x0320f809, 0x24020002)
# V1.39's home_page_init binds a key-up of its own on Home (0x538574: Return opens Now Playing and stops there; its wheel and
# Centre act only outside Volume Mode). Home's keys are ringnav's and on_wm_keyup_fun's, as they were: the widget_on call goes.
HOME_KEYUP = (0x538728, 0x0320f809, 0)
# V1.39's Now Playing key-up handler takes Centre: the screen goes off 350 ms on, or at once on a second release
# (power_keyup_detect), and the release ends there. ringnav takes Centre on that page first, and what it passes on is for
# on_wm_keyup_fun: the screen-off of a single press, and stock's power-key rules (a boot key's or a held key's release,
# the guard after Standby), whose flags only that function clears. So the handler's test for Centre never matches (its
# bne is a b), and Centre is one more key it knows nothing of, as until V1.34.
NP_CENTRE = (0x5416cc, 0x1443000d, 0x1000000d)
# V1.34's Update Library dialog key-up (updatemusic_dialog_on_keyup) takes Centre as it takes Return: lit, it stops the scan
# and ends the release, so a press during a scan no longer turned the screen off (#455). V1.32's took Return alone. Centre
# goes on to on_wm_keyup_fun again (its bne is a b, to the wheel's test, which passes it); Return and Cancel still stop it.
SCAN_CENTRE = (0x4a2c4c, 0x14430009, 0x10000009)
# V1.39's on_wm_keyup_before_fun applies Buttons lock on the lit lock window too (beqz g_lockscreen_pageflag past the lock).
# Buttons lock stays the dark screen's (navigation.c lock_names), as V1.32's: the branch is taken always.
KEYLOCK_LIT = (0x4f2db8, 0x10400010, 0x10000010)
# Now Playing More's Artist info (0x53d41c) asks navigator_window_is_exist for "artistinfo_page" and "albuminfo_page", then
# closes "localmusic/artistinfo_page" and "localmusic/albuminfo_page", the names it opens them by: navigator_close finds a
# window by its own name (widget_child, a strcmp), which has no folder, so neither ever closed and a second artist page
# opened over the first. The artist page's record is one global its close frees (0x4aedc4), so the older page's close freed
# the newer's strings, and the newer's freed them again (#303). Each close takes the name its check asked for, the addiu's
# immediate (docs/internals.md#queue-menu). ponytail: only this handler opens an artist page over another (qm_goto's rows are
# left out while one is open); a new opener must close the old page first, or the page's init wants the guard.
# Each name is the tail of the path stock's word forms ("localmusic/" is 11 bytes), from the same register: since V1.39
# the check's own "artistinfo_page" is out of an immediate's reach of the $s1 the open after it needs. The tails'
# addresses give the words their low halves, so a rebase carries them.
MORE_ARTIST_CLOSE = ((0x53d4f4, 0x26240cd8, 0x26240000 | 0x780ce3 & 0xffff), (0x53d520, 0x24840cbc, 0x24840000 | 0x780cc7 & 0xffff))
# on_wm_idle_status, stock's idle callback (every UI pass), calls player_mainscheduling (jalr $t9), whose
# mclAutoChange asks hciplayer for its status and waits for the answer: 40 to 125 round trips a second.
# The call goes through ringnav_mainscheduling (navigation.c), which paces it (docs/internals.md#battery).
MAINSCHEDULING_CALL = (0x4f4ac4, 0x0320f809)
# mclStartPlayer's wired mute and sleep from the idle player (crossfade.c start_mute, docs/internals.md#wired-start).
# screen_action(0)'s bal disable_fb: the framebuffer goes black first when the next wake opens the lock window
LOCK_DARK_CALL = (0x5059f0, 0x0411f0c2)
START_MUTE_CALL = (0x5c33f8, 0x0411fefa)  # bal mclSetMute; its delay slot (a0=1) stays
START_SLEEP_CALL = (0x5c3410, 0x0320f809)  # jalr usleep, a0=100000
TURN_MUTE_CALL = (0x5c33b0, 0x0411ff0c)  # bal mclSetMute, a0=2
TURN_SLEEP_CALL = (0x5c3238, 0x0320f809)  # jalr usleep, a0=150000
# checkBluetoothStatus' jalr player_save_start once a headset's A2DP comes up (a0 0: the queue restarts
# unpaused, whatever it was doing). It becomes jal ringnav_bt_connect_start (docs/internals.md#resume-on-connect).
BT_CONNECT_START = (0x5016bc, 0x0320f809)
# Q2 Core 1.3.0 (a car on 1.2.9, Reports/bluetooth-log.txt: receiver 1, 2 and the link gone, over and
# over, with not one event in headset.c's ring): stock registers btrecvA2dpFunc again after headset_bt_init, so
# 1.2.2's callback that dropped event 0x103 never ran on a Q2. btrecvA2dpFunc is the only caller of the receiver
# request (0x4fd6b0, states 0x11 and 0x12 as 1 and 2); its bltz for a negative state, to the return at 0x500190,
# becomes a plain b, so 0x103 always returns and Shanling's receiver mode can't start, whoever registered it.
BT_RECV_OFF = (0x50014c, 0x04800010, 0x10000010)
# Q2 Core 1.3.2 (on 1.3.1 a link still went back to receiver mode every time): the choice itself. Once a link is
# up checkBluetoothStatus asks getBtService what the other side offers, from libbtctl's reading of its UUIDs
# (info+0x28: 7 an audio source only, a phone; 8 a sink only, headphones; 9 both, a car): 1 for a source, 2 for a
# sink, 3 for both. 1 sets bt_a2dp_direction 2: checkBluetoothStatus returns 2, on_wm_idle_status sets
# bt__recv_pageflag and the receiver page opens (the Q2 as the other side's speaker). 2 sets direction 1: the
# headset path (g_headset_output 2, config_outputchannel(2, 3), player_save_start). 3 asks /mnt/data/bta2dpfile,
# and a link the other side made, as a car does, is kept there as a receiver's.
# Q2 Core 1.3.8: 1.3.2 had this BACKWARDS. It answered 1 for all three, taking 1 for "a sink", so from 1.3.2 to
# 1.3.7 every device, headphones too, went to the receiver page.
# It now answers 2 for all three (the li for 9, stock's own for 8, the li for 7): the direction is always
# 1, the Q2 always the player, and the file is never read or written. Read again in stock's code, both the
# function (0x4febe8) and its two uses (0x501164, 0x5013fc).
BT_SERVICE = ((0x4fec44, 0x24030003, 0x24030002), (0x4fec68, 0x24030001, 0x24030002))
# ... and the page's only way in, shut as well: on_wm_idle_status' two "sb 1, bt__recv_pageflag" when
# checkBluetoothStatus returns 2 (on_wm_timer_dialog opens bluetoothrecv_page on that 1) become nops, so no
# direction, whatever sets it, can open Shanling's receiver mode.
BT_RECV_FLAG = ((0x4f49d8, 0xa0a30000, 0), (0x4f4b14, 0xa0a30000, 0))
# Q2 Core 1.3.0 (the wheel dead after a plug or unplug at a computer; Reports/freeze-log.txt from 1.2.9: the
# UI thread asleep at 0x4a2dcc): the update-music dialog's timer (0x4a2d2c), once the scan after USB is done, calls
# sleep(2) on the UI thread before it closes the dialog, so every tap and tick in those 2 s is lost. Its li a0, 2
# becomes li a0, 0: the dialog closes at once.
SCAN_DONE_SLEEP = (0x4a2dc8, 0x24040002, 0x24040000)
# platform_init's control thread start: install callbacks before it discovers boot connections.
BT_INIT = (0x520cf8, 0x0320f809)
BT_PARAMS = (0x501be4, 0x0411f5ef)  # config_bt_init's reset moves before the control thread too
# openBluetooth's jalr btctl_device_status_callback(0x4ffb80) registers headset_bt_status instead, and
# autoLinkBluetooth's bal checkPairDev also skips while the link list holds a connected link.
BT_STATUS = (0x4fe100, 0x0320f809)
BT_AUTOLINK = (0x4ff92c, 0x0411fd04)
# sendBtHeadsetPlayInfo's one jalr btctl_notify_track_changed, at each track's start, on whichever thread started it:
# it only tells the UI thread to write the record now (btmeta.c). Stock's copy of the tags is read by nothing since btitem.
BT_TRACK = (0x4feab8, 0x0320f809)
# on_wm_timer_dialog's bal navigator_to_with_context for the pairing question (msg_paircode): headset.c's
# headset_bt_ask opens the same dialog, which then closes if the device that asked goes.
BT_ASK = 0x4f5640
# player_parsecover_thd's jalr toolsGetExternCover (lw $t9 at 0x52177c; Now Playing's folder art, after its
# embedded art failed) becomes jal coverflow_player_cover, which gives ffmpeg what stock's decoder refuses.
PLAYER_COVER = (0x52178c, 0x0320f809)
# Stock's shared database connection is opened lazily by 0x5ccb00, and again after any exec error closes it: its
# jalr sqlite3_open (lw $t9 = GOT[-0x544] at 0x5ccb30; a1 = the handle in the jalr's delay slot) becomes jal
# stock_db_open, which sets a busy timeout on it, so stock's writers wait out playlist art's reader. Stock's own
# PRAGMA auto_vacuum on the new connection (since V1.39) runs after it as before.
STOCK_DB_OPEN = (0x5ccb34, 0x0320f809)
# The QR code of About's serial number is written with a gray, c9c9c9, for its white (li $v0 at both): white.
QR_WHITE = ((0x5ccd24, 0x2402ffc9, 0x2402ffff), (0x5ccd38, 0x2402c9c9, 0x2402ffff))
# player_get_id3info's jalr strcpy of the parsed path (lw $t9 at 0x523088), which every fresh parse reaches
# before Now Playing's lines, becomes jal ringnav_id3_path: a CUE track without sheet tags takes its file's.
ID3_PATH = (0x523090, 0x0320f809)
# The Now Playing timer's jalr scroll_view_scroll_to(scroll_lrc, 0, y, 10) (lw $t9 at 0x5411f4), its lyric
# follow, becomes jal ringnav_lyric_follow, which pads the content so the view's end is a row top.
LYRIC_FOLLOW = (0x541204, 0x0320f809)
# hscroll_label's timer, at a looping label's end of pass, adds its lull with jalr widget_add_timer (lw $t9 at
# 0x5ff904): jal ringnav_hscroll_lull, which holds the end MARQUEE_HOLD_MS and snaps the label back to its
# start when the lull ends, so the start's delay (ringnav_hscroll_start) holds there instead of at the end.
HSCROLL_LULL = (0x5ff908, 0x0320f809)
# A pass of a label that doesn't loop ends at once, its timer removed (bnez loop at 0x5ff820 falls through), so
# stock paints its start with the ellipsis the moment it reaches its end. The branch goes to the lull for
# every label (b 0x5ff8e0): ringnav_hscroll_lull holds the end, and its end stops a single pass there.
HSCROLL_ONCE = (0x5ff820, 0x1440002f, 0x1000002f)
# Since V1.39 set_hscroll_label_attribute gives a label a loop_interval_distance of its own width (widget_set_prop_int,
# its jalr): the text runs off the label and comes back in after that gap, without an end to hold. Q2 Pod's labels hold
# at the start and the end and snap back (ringnav_hscroll_start, ringnav_hscroll_lull), so the call goes and the
# distance stays at its default, -1, with which hscroll_label's range, timer and paint are V1.34's.
HSCROLL_GAP = (0x4f25dc, 0x0320f809, 0)
# The same function sets only_parent_focus in Menu Mode alone, and V1.39's Albums rows call it where V1.34's set a
# focus flag outright: the list row's artist line (only_focus) and each grid cell's title (only_parent_focus). With
# neither, those four labels would scroll by themselves as the page paints. Their calls (jalr, the lw $t9 before each)
# become jal ringnav_album_label, which sets the flag after stock's call (navigation.c).
ALBUM_LABELS = (0x4a6e28, 0x4a710c, 0x4a7354, 0x4a759c)
# V1.39 puts the focus back on the row that had it once the album page or Playlists has loaded its rows again, for
# Menu Mode: widget_set_focused, which scrolls the list to that row, on a row it judges in view by stock's 78 px
# pitch. Q2 Pod's selection is ringnav's and its rows are a theme's pitch, so neither page finds a focused row: the
# album page's beqz past the look is taken always, and Playlists' bnez to it never.
FOCUS_RESTORE = ((0x4a9054, 0x1040000c, 0x1000000c), (0x4b5ab8, 0x14400061, 0))
# widget_find_target_default takes a touch to the topmost child that is enabled and sensitive (bits 0 and 3 of its flags),
# hidden or not, so a hidden one kept the touch from what shows under it: Home's rows (the hidden Streaming list),
# the Library's Search and Shuffle (its hidden rows), the top half of Quick Settings' tiles (their hidden names). It
# asks for visible (bit 2) too.
HIDDEN_TOUCH = ((0x68125c, 0x24030009, 0x2403000d), (0x68126c, 0x30420009, 0x3042000d))
# The page refresh's bal to the lyric row builder (0x53f19c, which ends at offset 0) becomes jal
# ringnav_lyric_rows, which keeps the offset: Play/Pause no longer flicks the lyrics to the top.
LYRIC_ROWS = (0x540c2c, 0x0411f95b)
# Stock's .lrc loader (0x5bf8c8) opens the file it parses with jalr fopen (lw $t9 at 0x5bfe04): jal
# ringnav_lrc_open, which keeps a copy that ringnav_lyric reads again, without its blank lines and, for iPod's
# lyrics page, with its milliseconds and word stamps.
LYRIC_OPEN = (0x5bfe0c, 0x0320f809)
# parse_albumcovertask_thd's jalr toolsGetAlbumCover (Albums grids; Folder view's folder and track rows),
# each with its lw $t9, become jal coverflow_grid_cover, which gives ffmpeg the Ogg pictures stock skips;
# the Albums grid's (first, before stock's toolsGetExternCover) jal coverflow_album_cover, and the folder
# row's jal coverflow_folder_cover, which tries the folder's first song by name first.
GRID_COVER = ((0x4f8edc, 0x4f8ed8, 'coverflow_album_cover'), (0x4f9fd8, 0x4f9fc8, 'coverflow_folder_cover'),
              (0x4fa094, 0x4fa090, 'coverflow_grid_cover'))
# Stock's three libpng routines never test their _setjmp, so a libpng error's longjmp started the read or the write
# again, forever (coverflow.c, PNG_GUARD): the reader for an embedded PNG (0x5ccf8c), and toolsGrayPngConvRgbPng's
# read and write of a PNG cover file. Each row: the jalr png_init_io after the _setjmp, which becomes jal its
# guard; the words from the _setjmp's lw $t9 up to that jalr (nothing between them writes $v0); the guard; and the
# stock ending it sends an error to (patch/offsets.inc), with the words there.
PNG_GUARDS = (
    (0x5cd0bc, (0x8f99f974, 0x0320f809, 0xafa20020, 0x8fbc0010, 0x8fa40024, 0x8f99f8c8, 0x0320f809), 'png_read_guard',
     'PNG_READ_FAIL', (0xafa00028, 0x8f99fb2c, 0x00003025, 0x27a50020, 0x0320f809, 0x27a40024, 0x8fbc0010, 0x8f99faac,
                       0x0320f809, 0x8fa4002c, 0x1000ff7f)),
    (0x5cf85c, (0x8f99f974, 0x0320f809, 0xafa20040, 0x8fbc0028, 0x8fa40044, 0x8f99f8c8, 0x0320f809), 'png_gray_guard',
     'PNG_GRAY_FAIL', (0x8fbc0028, 0x8f99fb2c, 0x00003025, 0x27a50040, 0x0320f809, 0x27a40044, 0x1000ffac, 0x8fbc0028)),
    (0x5cfb0c, (0x8f99f974, 0x0320f809, 0xafa20038, 0x00008025, 0x8fbc0028, 0x8fa4003c, 0x8f99f8c8, 0x0320f809),
     'png_rgb_guard', 'PNG_RGB_FAIL', (0x8fbc0028, 0x8fa20054, 0x0202102a, 0x1440000f, 0x8fa3004c, 0x8f99f7b4, 0x0320f809,
                                       0x8fa4004c, 0x27a50038, 0x8fbc0028, 0x8f99fb28, 0x0320f809, 0x27a4003c, 0x8fbc0028,
                                       0x8f99faac, 0x0320f809, 0x8fa40058, 0x1000feec, 0x24020001)),
)
# What png_gray_guard reads of toolsGrayPngConvRgbPng's frame: sw $v0, 0x54($sp), the height, and sw $v0, 0x4c($sp),
# the rows' array after its malloc; and PNG_GRAY_FAIL's branch lands on fclose(the file) and the return of -1.
PNG_GRAY_WORDS = ((0x5cf8d4, (0xafa20054,)), (0x5cf9a4, (0xafa2004c,)),
                  (0x5cf7d0, (0x8f99faac, 0x0320f809, 0x8fa40048, 0x1000ffec, 0x2402ffff)))
# The bal toolsTrimLeft on each name copy in the two library name comparators (0x5d0808, 0x5d1120, the
# Chinese and other-language sorts); they become jal ringnav_sort_key, which also drops a leading article.
SCAN_REFRESH = (0x5e0488, 0x0411fd8d)  # toolsLoadAllFile's existing-song check, each song's
# toolsLoadAllFile's call of itself for a subfolder (jalr) and its listing of the folder again after it (bal, its delay
# slot's move harmless), in the one deque all folders shared: ringnav_scan_subfolder gives each subfolder its own.
SCAN_SUBFOLDER = (0x5e0580, 0x0320f809)
SCAN_RELIST = (0x5e05ac, 0x0411e7c8)
# toolsLoadAllFile sleeps after each song (even unchanged) and each subfolder, in microseconds.
SCAN_SLEEPS = ((0x5e04c4, 1), (0x5e0590, 2))
AUDIO_EXTENSION_CALLS = (0x5d8c5c, 0x5da9ac)  # toolsLoadDirectory and recursive scan
M3U_DIR_CALL = 0x51c218  # importPlayList's toolsGetDirectoryM3u8 listing (card apps' own imports)
SORT_TRIMS = (0x5d0900, 0x5d096c, 0x5d1218, 0x5d1284)
# Tag text as tagged (docs/internals.md#tag-text): toolsFixId3ErrorCode (0x5dc900), which toolsGetMusicInfo
# runs on each of its six fields, took any field whose every character TagLib decoded below U+0100 ("Lo que
# la música me enseñó") for GBK bytes when they went to UTF-8 and back unchanged, and showed it in Chinese
# ("m" + 鷖...). That round trip's strcmp (jalr, with the round trip's copy in its delay slot) becomes jal
# ringnav_gbk_tag, which also asks that the bytes read as GBK; otherwise TagLib's UTF-8 copy is kept.
TAG_TEXT = (0x5dca84, 0x0320f809)
# toolsGetMusicInfo's genre strcpy (dst info+0x200 at 0x5dced8, the 0x80-byte style field before
# title at +0x280) becomes jal ringnav_genre_copy. Its delay slot still loads the joined genre into
# a1; bounding this one copy covers both the library scan and the player's tag reads.
GENRE_COPY = (0x5dcee4, 0x0320f809)
# The CUE sheet parser (the unnamed function after toolsFreeStSongInfo) ran each field through the same
# toolsIconvConvert(field, "utf-8", "gbk"); its seven bal become jal ringnav_cue_text.
CUE_TEXT = (0x5d72d8, 0x5d739c, 0x5d7454, 0x5d7510, 0x5d77d0, 0x5d7b8c, 0x5d7f14)
# dialog_modal (0x6566cc) ends by queueing its dialog's close (0x65618c) with idle_add(close, dialog): a
# bare pointer, so a dialog freed before that idle ran was read from freed memory. Its bal (the close in
# its delay slot) becomes jal ringnav_dialog_close (system.c), which closes only a dialog still open.
DIALOG_CLOSE = 0x656824
# window_manager_default_close_window (0x6a1144) starts with widget_is_window(window), a read of freed memory
# when the window is already gone. That jalr becomes jal ringnav_window_held (system.c), which says no window then.
WINDOW_CLOSE = (0x6a11b8, 0x0320f809)
# The library scan's folder walk (the unnamed recursive function toolsLoadAllFile runs, 0x5da76c) skips
# ".", "..", .LOST.DIR, lost+found and the like by name; its first strcmp (jalr, with "." in its delay
# slot) becomes jal ringnav_scan_dir, which skips every hidden folder, as Folder view's list does: a card
# app's own (q2-deezer's stream cache) never joins the Library.
SCAN_DIRS = (0x5da814, 0x0320f809)
# Library Albums' cover cache names (navigation.c art_key): the row renderer's snprintf of the name,
# with a2 the row (addiu a2,"%s" becomes move a2,s3), the Albums page's albumcoverinfo_init calls
# and the album page's big cover snprintf become jal to the payload; so do an artist page's albums
# renderer (its row in s2) and albumcoverinfo_init calls on tab entry, return and init.
ALBUM_ART = ((0x4a542c, 'ringnav_art_name'), (0x4a5d70, 'ringnav_albumcovers'), (0x4a5dd8, 'ringnav_albumcovers'),
             (0x4a76ec, 'ringnav_albumcovers'), (0x4a927c, 'ringnav_art_header'),
             (0x4adcbc, 'ringnav_artist_art_name'), (0x4aece0, 'ringnav_artist_covers'),
             (0x4b0960, 'ringnav_artist_covers'), (0x4b141c, 'ringnav_artist_covers'))
ALBUM_ART_ROW = ((0x4a5430, 0x24c6fb64, 0x02603025), (0x4adcc0, 0x24c6fb64, 0x02403025))
# albumcoverinfo_init's and foldercoverinfo_init's jalr _deque_push_back of each row's cover task becomes jal
# ringnav_cover_push, which frees the task's name and path once the list has copied them; see docs/internals.md.
COVER_PUSH = ((0x4f8264, 0x4f8258), (0x4f840c, 0x4f8404))  # the jalr, the lw t9 that loads it
# Library Artists rows: the row bind's bal to class_icon becomes jal ringnav_class_icon, which hides the head.
CLASS_ICON = 0x4b3954
# Album grids' and Songs' scroll start no longer pauses the cover worker (sw $3,0($2) -> nop); see docs/internals.md.
COVER_PAUSE = ((0x4acfc0, 0xac430000, 0), (0x4a3aa0, 0xac430000, 0), (0x4a9d90, 0xac430000, 0))
# Albums' list form binds a row only while its index is under the showlist's size, as the grid form does: stock's
# on_load_data bound one past the end (sltu $2,size,index; beqz).
ALBUM_ROW_BOUND = ((0x4a5818, 0x0050102b, 0x0202102b),   # sltu $2,$2,$16 -> sltu $2,$16,$2
                   (0x4a581c, 0x10400009, 0x14400009))   # beqz $2,bind -> bnez $2,bind
# The playlist, album and favourite-tracks threads' done store (sb $3,0($2) -> nop): their hooks
# (tidal.c tidal_pages) run them once per page and set the page's flag after the last.
TIDAL_PAGE_DONE = ((0x48c49c, 0xa0430000, 0), (0x48c62c, 0xa0430000, 0), (0x489354, 0xa0430000, 0))
# The stream-URL thread calls mcl_tidalStartPlayer, so tidal.c's tidal_start, even with no URL (beqz $2 past the
# call -> nop): Download All's song (tidal.c tidal_poll) has its answer either way. tidal_play starts nothing then.
TIDAL_NO_URL = (0x487ca0, 0x10400006, 0)
# The words at TIDAL_ALL_RET (patch/offsets.inc), where tidal_start sends the thread after a song Download All asked
# for: its id's free and its loop (lw $t9, free's slot; jalr; move $a0, $s2; b the poll; lw $gp), past the ending
# for a song started.
TIDAL_ALL_RET_WORDS = (0x8f99f7b4, 0x0320f809, 0x02402025, 0x1000fd83, 0x8fbc0020)
# An artist's albums scroll end divides yoffset by its 160 px rows, not 256; see docs/internals.md.
ARTIST_COVER_ROW = ((0x4b0c4c, 0x244400ff, 0x240400a0),   # addiu $4,$2,0xff -> li $4,160
                    (0x4b0c54, 0x28430000, 0x0044001a),   # slti $3,$2,0 -> div $zero,$2,$4
                    (0x4b0c58, 0x0043200a, 0),            # movz $4,$2,$3 -> nop
                    (0x4b0c60, 0x00042203, 0x00002012))   # sra $4,$4,8 -> mflo $4
# switchBtPriority sends LDAC quality 0x16 (SQ, 660 kbps) for both HQ (row 0) and Standard (row 1).
# The dispatch keeps 0x15 + row in its free 0x14($sp) slot, so HQ sends 0x15 (990 kbps); see docs/internals.md.
LDAC_TABLE = 0x24427b10  # stock's addiu $2,$2,<its jump table's low half>, which the lw that replaces it keeps
LDAC_HQ = ((0x4fe45c, 0x00042080, 0x00041880),   # sll $3,$4,2
           (0x4fe460, LDAC_TABLE, 0x00431021),   # addu $2,$2,$3
           (0x4fe464, 0x00442021, 0x8c420000 | LDAC_TABLE & 0xffff),   # lw $2,<the table's low half>($2)
           (0x4fe468, 0x8c820000, 0x24840015),   # addiu $4,$4,0x15
           (0x4fe474, 0x00000000, 0xafa40014),   # sw $4,0x14($sp), jr's delay slot
           (0x4fe480, 0x24040016, 0x8fa40014))   # lw $4,0x14($sp), was li $4,0x16
# check_mem_thd (platform_init's detached thread) returns NULL on entry: it never opens drop_caches,
# writes 3 to it or wakes each second. lui/addiu $gp -> jr $ra; move $v0,$zero.
DROP_CACHES = ((0x5207b0, 0x3c1c0052, 0x03e00008), (0x5207b4, 0x279cf970, 0x00001025))
# Stock V1.39's main loop starts a thread of its own on /dev/input/event4, BlueZ's AVRCP keys, and posts Play and Pause
# alike as the Play button, Next and Previous as the skip buttons. patch/headset.c's worker reads that device already,
# and tells Play from Pause, holds a connecting headset's Play for Resume on Connect and sends the keys to the player
# that has the sound, so each press would act twice. btinput_thread_run returns NULL on entry, as DROP_CACHES' thread
# does, which its caller (0x639760) takes as no such device: the thread never starts.
BT_INPUT = ((0x63d2d0, 0x3c1c0040, 0x03e00008), (0x63d2d4, 0x279c2e50, 0x00001025))
# Stock V1.39's home_page_init adds a 200 ms timer (on_wm_timer_uartpoll) whose host_uart_poll opens /dev/ttyUSB0 when a
# USB serial adapter is there and acts on its AT commands: outputs, Bluetooth connect and pair, a yes to every pairing code
# (bt_auto_pair), volume, power, Wi-Fi. Each would change what Q2 Pod's own systems set, so the timer_add call goes.
HOST_UART = (0x5389c0, 0x0320f809, 0)
# Two threads started at boot polled a start flag with usleep(10000) for the life of the player: Baidu
# Pan's (baidu_pthread_playurl) and Tidal's URL worker (after tidalGetFavoritesIdsThd). Each poll call
# (jalr $25) becomes jal to its payload function (tidal.c), which parks the thread: Tidal's wakes once
# per track URL asked for, Baidu's never.
STREAM_POLL_CALLS = ((0x480738, 'ringnav_baidu_poll'), (0x487324, 'ringnav_tidal_poll'))
# device_standby's and usbmode_page_init's system("umount /mnt/mmc"), whose result stock ignores before rmmod soc_msc
# and while a computer has the card: each jalr goes to system.c's ringnav_card_umount, the command still in $a0 from
# the delay slot.
CARD_UMOUNTS = (0x505e5c, 0x546b48)
# get_onlineid3info's player_set_coverinfo(REC_COVER, REC_NAME, type) for a 0xf1 record: its jalr, the
# REC_COVER load in its delay slot, and the stub that adds the record ($s1) for tidal.c app_coverinfo
COVERINFO_CALL = (0x493888, 0x8e240028, 'app_coverinfo_call')
# Stock routines tidal.c's URL queues call at their addresses (not FUNCTIONS, whose names test/patch.py
# stands in for everywhere: these run as stock's in its scenarios). Checked against the ELF's symbols.
APP_URL_CALLS = {'mclSetPause': 0x5c12f8, 'tidal_playurl': 0x5c0414, 'curl_stop_httpget': 0x509c18,
                 'toolsFreeStSongInfo': 0x5d6dc0, 'player_set_coverinfo': 0x5212bc}
# The jalr usleep (lw $t9,-0x4e4($gp)) of mclSyncPlayerStatus' 200 ms loop becomes jal ringnav_dark_usleep
# (its argument set in the delay slot): at least DARK_POLL_US while ringnav_sleep finds the Q2 dark, quiet and
# the DAC off, else stock's. parse_albumcovertask_thd's 50 ms and player_parsecover_thd's 100 ms waits become
# jal ringnav_dark_cover_usleep: at least DARK_POLL_US whenever the screen is off, playing or not.
DARK_POLLS = ((0x5bf73c, 'ringnav_dark_usleep'), (0x4f8ba0, 'ringnav_dark_cover_usleep'),
              (0x52171c, 'ringnav_dark_cover_usleep'))
# Download Cover & Lyrics' accept (0x539a44) snprintfs cp -rf /tmp/oslyric_N "/mnt/mmc/.downpic/<name>" for
# system(); that jalr snprintf becomes jal ringnav_lyric_save (onlinematch.c), which writes the lyrics beside
# the song instead. The word before it, addiu $a2,$a2,-0x4af0 (the format at 0x78b510), is pinned.
LYRIC_SAVE_CALL, LYRIC_SAVE_FMT = 0x539fa8, (0x539fa4, 0x24c6b510)
# The same function's other command, no lyrics chosen: rm -rf "/mnt/mmc/.downpic/<name>" for the same system().
# Its jalr snprintf becomes jal ringnav_lyric_drop (onlinematch.c), which unlinks the copy itself. The call's delay
# slot, addiu $a2,$a2,-0x4acc (the format at 0x78b534), is pinned.
LYRIC_DROP_CALL, LYRIC_DROP_FMT = 0x53a02c, (0x53a030, 0x24c6b534)
# player_parsecover_thd snprintfs cp -f "/mnt/mmc/.downpic/<file name>.jpg" '/tmp/externpic.jpg' for system() when
# that pick exists. Its jalr snprintf becomes jal ringnav_cover_copy (onlinematch.c), which copies the file itself.
# The delay slot, addiu $a2,$a2,0x2974 (the format at 0x786954), is pinned.
COVER_PICK_CALL, COVER_PICK_FMT = 0x5215d4, (0x5215d8, 0x24c66954)
# remove_file snprintfs rm -rf "<folder>" for system(). Its jalr snprintf becomes jal ringnav_folder_rm
# (folder_delete.c), which single-quotes the path. The delay slot, addiu $a2,$a2,0x2ff8 (the format at 0x787cd8), is pinned.
FOLDER_RM_CALL, FOLDER_RM_FMT = 0x503af0, (0x503af4, 0x24c67cd8)
# The encoder thread's ts_read call (jalr $t9) becomes jal ringnav_ts_read, which makes the wheel's
# ticks from the samples (playback.c wheel_sample).
WHEEL_TS_READ = (0x63c9fc, 0x0320f809)
# Smart Wi-Fi (smart_wifi.c smart_ready): networkStart and networkStop act only when initNetworkModule's
# type, the unnamed word NET_TYPE (patch/offsets.inc), is 2: lw $v1,-0x53c($v0) off GOT page 0xa50000;
# li $v0,2.
NET_TYPE_READS = ((0x5c58ac, 0x8c435d14), (0x5c58b0, 0x24020002), (0x5c5bb8, 0x8c435d14), (0x5c5bbc, 0x24020002))
# English labels renamed, as an iPod words them: Now Playing More's queue, which stock calls "Playlists"
# (player_playlist, used nowhere else); the Library's plural categories; settings rows in title case
# and plain words; the Lock screen help; and Baidu without its (BETA).
LABELS = tuple((k.encode(), o.encode(), n.encode()) for k, o, n in (
    ('msg_playlistfull', 'Playlist Is Full', "Couldn't Create Playlist"),
    ('player_playlist', 'Playlists', 'Up Next'), ('system_powermanager', 'Idle', 'Power'),
    ('powerm_deep_off', 'standby/shutdown', 'Standby'),
    ('local_songer', 'Artist', 'Artists'), ('local_album', 'Album', 'Albums'),
    ('local_allsongs', 'All Songs', 'Songs'), ('local_playlist', 'Playlist', 'Playlists'),
    ('playset_bootvol', 'Default Vol', 'Starting Volume'),
    ('playset_covermode', 'Enlarged album art(10s wait)', 'Enlarged Album Art'),
    ('playset_filter', 'Digital filters', 'Digital Filters'),
    ('playset_memplay', 'Memory playback', 'Memory Playback'),
    ('playset_noplay', 'Headphones required for playback', 'Headphones Required'),
    ('replaygain_track', 'Audio', 'Song'),
    ('small_playset', 'Playback Setting', 'Playback'), ('small_sysset', 'System Setting', 'Settings'),
    ('system_wifiset', 'Wireless Setting', 'Wireless'), ('system_display', 'Display setting', 'Display'),
    ('system_netservice', 'Network Service', 'Network'), ('system_time', 'Date and time', 'Date & Time'),
    ('netservice_wifitrans', 'Wi-Fi file transfer', 'Wi-Fi Transfer'),
    ('system_keylock', 'Buttons lock', 'Buttons Lock'), ('system_keytone', 'Key tone', 'Click Sound'),
    ('system_carmode', 'In-Vehicle mode', 'In-Vehicle Mode'), ('system_reset', 'Reset settings', 'Reset'),
    ('reset_initset', 'Reset only settings', 'Reset Settings Only'),
    ('reset_factory', 'Full factory reset', 'Full Factory Reset'),
    ('display_lighttime', 'Screen off time', 'Screen Off Time'), ('display_screenlock', 'Lock screen', 'Lock Screen'),
    ('screenlock_timeshow', 'Lockscreen Time Display', 'Show Time'),
    ('screenlock_about', 'Custom lock screen', 'Wallpaper'),
    ('screenlock_info1', '1.Custom lock screen:Images must be stored in "lockscreenimage" folder,located in root folder of micro SD card;',
     '1. Put pictures in a folder named "lockscreen" on the SD Card, or hold Center on a picture in Files.'),
    ('screenlock_info2', '2.Supports PNG and JPG，resolution exactly 375 x 320，under 1MB;',
     '2. JPG or PNG, up to 720 x 540 pixels. The player fits them to the screen.'),
    ('screenlock_info3', '3.Maximum of 5 images in folder.', '3. The last 5 pictures you used are kept on the player.'),
    ('about_sn', 'Serial number', 'Serial Number'), ('about_version', 'FW. Version', 'Version'),
    ('list_baidu', 'Baidu Netdisk(BETA)', 'Baidu Netdisk'), ('msg_poweroff', 'Confirm Shutdown?', 'Shut Down?\nYour Q2 will turn off.'),
    ('system_prove', 'Technical Proof', 'Certification'),  # Settings' FCC ID row since V1.39 (hidden: ringnav_systemset)
    ('genre', 'Genres', 'Genre'), ('player_era', 'Era', 'Year'), ('batch_addplaylist', 'Add to playlist', 'Add to Playlist'),
    ('msg_importplaylist', 'Import Playlist?', 'Import Playlists?'),  # it imports the whole folder
    # Q2 Core 1.1: a phone's words, American English, SD Card
    ('playset_gain', 'Gain', 'High Gain'),
    # Q2 Core 1.9.0: a setting is named for what it does
    ('playset_folderjump', 'Folder Skip', 'Play Next Folder'), ('playset_replaygain', 'ReplayGain', 'Volume Leveling'),
    ('playset_usbaudiovol', 'USB Audio Output', 'USB Headphone Volume'),
    ('usbvol_adjust', 'Volume Variable', 'Adjustable'), ('usbvol_fixed', 'Volume Fixed', 'Fixed'),
    ('reset_initdatabase', 'Reset Database', 'Reset Library'),
    ('small_folder', 'Folder', 'Files'),
    ('scan_updatefinish', 'Library Updated,%d Updated', 'Library Updated'),  # the count follows (classic_pages.c msg_done)
    ('msg_nosongs', 'No songs in this folder', 'Empty Folder'), ('msg_notfile', 'File Not Found', 'Empty Folder'),  # Home's row: the card's files, as a phone's Files
    ('fav', 'My Fav', 'Favorites'), ('local_fav', 'My Fav', 'Liked Songs'),
    ('local_recentplay', 'Recent', 'Recently Played'), ('recentplay', 'Recent', 'Recently Played'),
    ('memplay_track', 'Track', 'Start From the Beginning'), ('memplay_location', 'Location', 'Resume Where You Left Off'),
    ('msg_nottf', 'No TF Card Found', 'No SD Card Found'), ('msg_tfeject', 'TF Card Removed', 'SD Card Removed'),
    ('msg_tfinsert', 'TF Card Inserted', 'SD Card Inserted'),
    ('update_tf', 'TF card update', 'Update From SD Card'), ('update_online', 'Network update', 'Update Over Wi-Fi'),
    ('usbmode_audio', 'USB AUDIO', 'USB Audio'),
    ('search_tips1', 'Search for music,artists,albums,genres', 'Songs, Albums, Artists, Genres, Settings'),  # the field says Search Anything (classic_pages.c)
    ('player_albuminfo', 'Look up Album', 'Go to Album'), ('player_songerinfo', 'Look up Artist', 'Go to Artist'),
    ('msg_addfavsuccess', 'Added To Fav', 'Added to Liked Songs'), ('msg_favsuccess', 'Added To Fav', 'Added to Liked Songs'),
    ('scan_now', 'Scan music now', 'Scan Music Now'), ('scan_spec', 'Scan specified folders', 'Scan Specified Folders'),
    ('bt_search', 'Scan now', 'Scan Now'),
    # Q2 Core 1.3.8 (the unpair screen was all lowercase): stock's last unfinished English
    ('msg_unpairing', 'unpair?', 'Unpair Device?'),
    ('msg_disonnectbt', 'Please disconnect the bluetooth device', 'Disconnect the Bluetooth Device First'),
    ('msg_lowarn', 'Line Out sets max volume,continue?', 'Line Out plays at full volume. Continue?'),
    ('msg_actionnotsupport', 'Non-local songs,not currently supported', 'Not Supported for This Song'),
    ('standbyoff_deepinfo', 'After 5 minute of idle,device will go into standby mode.',
     'Goes into standby after 5 minutes of inactivity.'),
    # stock's messages, in plain words
    ('msg_importsuccess', 'Successfully imported', 'Playlists Imported'),
    ('msg_exportsuccess', 'Export successful', 'Playlists Exported'),
    ('msg_addplaylistsuccess', 'Added To Playlist', 'Added to Playlist'),
    ('msg_initsetsuccess', 'All settings initialized successfully', 'Settings Reset'),
    ('msg_factorysuccess', 'Restore to factory settings succeeded', 'Factory Reset Complete'),
    ('msg_resetdbsuccess', 'Reset completed', 'Reset Complete'),
    ('msg_shortpasswd', '8 Digits PIN At Least', 'At Least 8 Characters'),
    ('msg_linkerror', 'WiFi Connection Error', 'Wi-Fi Connection Error'),
    ('msg_latestfw', 'Latest Fw. Installed', 'Up to Date'), ('msg_notfoundfw', 'Fw. Not Found', 'No Update Found'),
    ('msg_checkfw', 'Checking FW', 'Checking for Updates'), ('msg_checkfwerr', 'FW. Check Error', "Couldn't Check for Updates"),
    ('msg_notalbuminfo', 'This file has no Album data', 'No Album Information'),
    ('msg_notsongerinfo', 'This file has no Artist data', 'No Artist Information'),
    ('msg_noheadset', 'Playback is disabled without headphones.Please insert headphones.', 'Connect Headphones to Play'),
    ('msg_no_storage', "Storage is full.Some songs couldn't be added.", "Storage is full. Some songs couldn't be added."),
    ('msg_delalbumfailed', 'Failed To Delete Album', "Couldn't Delete Album"),
    ('msg_delfilefailed', 'Failed To Delete File', "Couldn't Delete File"),
    ('msg_delplaylistfailed', 'Failed To Delete Playlist', "Couldn't Delete Playlist"),
    ('msg_delsongfailed', 'Failed To Delete Song', "Couldn't Delete Song"),
    ('msg_closesynclink', 'Please close SyncLink', 'Turn Off SyncLink First'),
    ('msg_namenull', "The name can't be empty", 'Enter a Name'),
    ('msg_notfolder', 'Folder not found', 'Folder Not Found'),
    ('msg_notspecdir', 'Folder not specified', 'No Folder Selected'),
    ('msg_unsupportformat', 'Unsupported format', 'Format Not Supported'),
    ('msg_wificancelsave', 'Delete Record?', 'Forget Network?'),
    ('msg_btabnormal', 'Bluetooth abnormal', 'Bluetooth Error'), ('renamesuccess', 'Successfully renamed', 'Renamed'),
    # Q2 Core 1.9.1: the rest of stock's English, in standard words
    ('eq_only48kmsg', 'EQ only for files below 48kHz.', 'EQ supports files up to 48 kHz.'),
    ('keylock_info', 'Only effective when the screen is off', 'Applies when the screen is off.'),
    ('keylock_info2', 'Effective on Lockscreen and when Screen Off', 'Applies on the lock screen and when the screen is off.'),
    ('msg_confirmupdate', 'Confirm Update?', 'Install Update?'), ('msg_addfailed', 'Adding Failed', "Couldn't Add"),
    ('msg_notsupportdel', "Can't be removed", "Can't Be Removed"), ('msg_netnameerr', 'Network Must Be Named', 'Enter a Network Name'),
    ('msg_nototg', 'No OTG Found', 'No USB Device Found'), ('keyboard_password', 'Please enter password', 'Enter password'),
    ('keyboard_keyword', 'Please enter keyword', 'Search'), ('keyboard_netname', 'Please enter network name', 'Network name'),
    ('msg_btinit_run', 'Bluetooth Starting', 'Starting Bluetooth'), ('title_sort', 'List sort order', 'Sort Order'),
    ('scan_startscan', 'Scanning', 'Scan')))  # Scan specified folders' button; wifi_scan keeps its "Scanning"

# Wi-Fi transfer's web page (stock thttpd on :8888): in English, an Upload Folder button, and a folder,
# picked or dropped, keeps its tree: each file's folders are made with stock's create (a plain mkdir) before
# it goes, as stock's upload only moves a file into an existing folder. The formats Q2 Pod's pages read are allowed too.
MKDIR_JS = r'''// Each folder of a folder upload is made once per batch, parents first; stock's create is a plain mkdir,
// so a folder that exists fails harmlessly and a real failure shows as its files' upload error.
// ponytail: the stock CGIs run mkdir and mv through system() in double quotes, so a name with " ` or $
// can't be uploaded (plain files too); replacing the CGIs would lift it.
var _made = {};
function _mkdir(path, base) {
  if (path == base)
    return $.Deferred().resolve();
  if (!_made[path]) {
    var made = $.Deferred();
    _mkdir(path.replace(/[^\/]*\/$/, ""), base).always(function() {
      $.ajax({url: 'create', type: 'POST', data: {path: path.slice(0, -1)}, dataType: 'json'})
        .always(function() { made.resolve(); });
    });
    _made[path] = made;
  }
  return _made[path];
}

function _showError('''
WEB = {
  'usr/share/web/index.html': [
    ('山灵音乐', 'Shanling Q2'),
    ('支持音频格式:ISO,DFF,DSF,APE,FLAC,AIF,AIFF,WAV,M4A,AAC,MP2,AC3,DTS,MP3,OGG,WMA,CUE,M3U,M3U8<br/>图片格式:PNG,JPG,JPEG<br/>歌词格式:LRC<br/>固件升级包:BIN',
     'Audio: ISO, DFF, DSF, APE, FLAC, AIF, AIFF, WAV, M4A, M4B, AAC, MP2, AC3, DTS, MP3, OGG, WMA, CUE, M3U, M3U8<br/>'
     'Pictures: PNG, JPG, JPEG<br/>Lyrics: LRC<br/>Videos: MP4, M4V, MKV, AVI, MOV, MPG<br/>Books: TXT, EPUB<br/>Firmware: BIN'),
    ('''上传文件
          <input id="fileupload" type="file" name="files[]" multiple>
        </button>''', '''Upload Files
          <input id="fileupload" type="file" name="files[]" multiple>
        </button>
        <button type="button" class="btn btn-primary fileinput-button" id="upload-folder">
          <span class="glyphicon glyphicon-folder-open"></span> Upload Folder
          <input id="folderupload" type="file" name="files[]" multiple webkitdirectory>
        </button>'''),
    ('创建文件夹', 'New Folder'), ('返回上一级', 'Up'), ('正在进行文件上传', 'Uploading'), ('新建文件夹', 'New Folder'),
    ('请输入要创建的文件夹的名称:', 'Folder name:'), ('取消', 'Cancel'), ('移动项目', 'Move'), ('请输入此项的新位置:', 'New location:')],
  'usr/share/web/js/index.js': [
    ('"LRC","BIN"];', '"LRC","BIN","M4B","MP4","M4V","MKV","AVI","MOV","MPG","TXT","EPUB"];'),
    ('function _showError(', MKDIR_JS),
    ('''  $("#upload-file").click(function(event) {
    $("#fileupload").click();
  });
''', '''  $("#upload-file").click(function(event) {
    $("#fileupload").click();
  });
  $("#upload-folder").click(function(event) {
    $("#folderupload").click();
  });
'''),
    ('$("#fileupload").click(function(event) {', '$("#fileupload, #folderupload").click(function(event) {'),
    ('    dropZone: $(document),', '    fileInput: $("#fileupload, #folderupload"),\n    dropZone: $(document),'),
    ('''      $(".uploading").hide();''', '''      if (!$("#uploads").children().length) {  // rows still waiting on their folders keep it up
        $(".uploading").hide();
        _made = {};
      }'''),
    ('''      var file = data.files[0];
      if(_isValidFileType(file.name)) {
        data.formData = {
          path: _path
        };
        data.context = $(tmpl("template-uploads", {
          path: _path + file.name
        })).appendTo("#uploads");
        var jqXHR = data.submit();
        data.context.find("button").click(function(event) {
          jqXHR.abort();
        });''', '''      var file = data.files[0];
      // a dropped folder's files carry relativePath ("Album/CD1/"), a picked one's webkitRelativePath ("Album/CD1/01.flac")
      var dir = _path + (file.relativePath || (file.webkitRelativePath || "").replace(/[^\\/]*$/, ""));
      if (dir != _path && file.name.charAt(0) == ".")
        return;  // .DS_Store, macOS's ._ copies
      if(_isValidFileType(file.name)) {
        data.formData = {
          path: dir
        };
        data.context = $(tmpl("template-uploads", {
          path: dir + file.name
        })).appendTo("#uploads");
        $(".uploading").show();  // before its upload starts: it may wait on its folders
        var jqXHR = null;
        _mkdir(dir, _path).always(function() {
          if (data.context.parent().length)  // not cancelled while its folder was made
            jqXHR = data.submit();
        });
        data.context.find("button").click(function(event) {
          if (jqXHR) jqXHR.abort(); else data.context.remove();
        });'''),
    ('"无法获取列表内容 - \\""', '"Can\'t list \\""'),
    ('"无法创建\\"" + name + "\\"到\\""', '"Can\'t create \\"" + name + "\\" in \\""'), ('"无法移动\\""', '"Can\'t move \\""'), ('"\\"到\\""', '"\\" to \\""'),
    ('"无效的命名 - \'\'"', '"Invalid name - \'\'"'), ('"你确定要删除吗?"', '"Delete this item?"'),
    ('"没有权限删除\\""', '"Not allowed to delete \\""'), ('"无法删除\\""', '"Can\'t delete \\""'),
    ('"没有权限上传内容到\\""', '"Not allowed to upload to \\""'), ('"不支持上传此类型文件 - \\""', '"Unsupported file type - \\""'),
    ('"上传文件失败 \\"" + file.name + "\\" to \\"" + _path', '"Can\'t upload \\"" + file.name + "\\" to \\"" + data.formData.path'),
    ('"没有权限添加内容到\\""', '"Not allowed to add to \\""'), ('"新建文件夹"', '"New Folder"'),
    ('"没有权限移动内容到此目录 - \\""', '"Not allowed to move to \\""'), ('"当前已是顶级目录"', '"Already at the top folder"'),
    ('//去掉后面的/', '// drop the trailing /'), ('//得到上一级目录，/结束', '// the parent folder, ending in /')],
  # A dropped folder's entries: Chromium's readEntries gives at most 100 a call, so read until it gives none.
  'usr/share/web/js/jquery.fileupload.js': [
    ('''                dirReader.readEntries(function (entries) {
                    that._handleFileTreeEntries(
                        entries,
                        path + entry.name + '/'
                    ).done(function (files) {
                        dfd.resolve(files);
                    }).fail(errorHandler);
                }, errorHandler);''', '''                var all = [], readEntries = function () {
                    dirReader.readEntries(function (entries) {
                        if (entries.length) {
                            all = all.concat(Array.prototype.slice.call(entries));
                            return readEntries();
                        }
                        that._handleFileTreeEntries(
                            all,
                            path + entry.name + '/'
                        ).done(function (files) {
                            dfd.resolve(files);
                        }).fail(errorHandler);
                    }, errorHandler);
                };
                readEntries();''')]}

def patch_web(path, data):
    text = data.decode()
    for old, new in WEB[path]:
        check(old in text, f'Unexpected {path}: {old[:40]!r}')
        text = text.replace(old, new)
    check(not re.search('[　-鿿＀-￯]', text), f'Chinese left in {path}')
    return text.encode()

# Stock's UI assets carry Chinese text (docs/internals.md#english), most of it designers' placeholders that
# stock replaces, but some shows through in every language (Search's tabs, Now Playing's info labels, Folder's
# title, Quick Settings' row names, the test-mode pages). Every Chinese text in them is given in English
# (english_ui); a per-asset entry wins over the shared one. The T9 keyboard's EN key opened its Chinese
# pinyin page: it toggles case instead (ABC on the lowercase page, abc on the capitals), so that page is
# never reached, and its 《》 key types «».
CJK = re.compile('[\u3000-\u9fff\uff00-\uffef]')
ENGLISH = {
    '文件夹': 'Folder', '正在播放': 'Now Playing', '本地音乐': 'Library', '更多': 'More', 'AB复读': 'A-B Repeat',
    '倍速': 'Speed', '*仅对含48KHz以下有效': '*Only for 48 kHz and below', '无歌词': 'No lyrics', '专辑': 'Album',
    '风格': 'Genre', '大小': 'Size', '年代': 'Year', '编码': 'Format', '位深': 'Bit Depth', '比特率': 'Bit Rate',
    '采样率': 'Sample Rate', '位置': 'Location', '流媒体': 'Streaming', '自动扫描音乐': 'Auto Scan',
    '立即更新曲库': 'Update Library Now', '指定文件夹扫描': 'Scan Folders', '确认': 'OK', '确定': 'OK',
    '取消': 'Cancel', '单曲': 'Songs', '歌手': 'Artists', '蓝牙': 'Bluetooth', '按键锁': 'Key Lock',
    '低增益': 'Low Gain', 'USB存储': 'USB Storage', '播放设置': 'Playback', '设置': 'Settings',
    '自定义': 'Custom', '重置': 'Reset', '在浏览器输入以下网址:': 'Open this address in a browser:',
    '下载中': 'Downloading', '已下载': 'Downloaded', '百度网盘': 'Baidu Netdisk', '退出登录': 'Sign Out',
    '登录': 'Sign In', '请使用百度网盘或百度App扫码登录': 'Scan with the Baidu app to sign in',
    '百度加密技术保护您的隐私安全': 'Baidu encryption protects your privacy',
    '蓝牙定频测试,请操作电脑连接': 'Bluetooth RF test: connect from a computer', '按下一曲退出': 'Press Next to exit',
    '亮度测试': 'Brightness Test', '下一步': 'Next', '蓝牙测试': 'Bluetooth Test', '右': 'Right', '左': 'Left',
    '下': 'Down', '上': 'Up', '左滑': 'Swipe Left', '右滑': 'Swipe Right', '按键测试': 'Key Test',
    '耳机输出测试': 'Headphone Test', '请插单端耳机': 'Plug in single-ended headphones',
    '播放(男左女右)': 'Play (left male, right female)', '蓝牙接收测试': 'Bluetooth Receiver Test', '完成': 'Done',
    '电池检测': 'Battery Test', '当前电量：': 'Battery:', '充电状态：': 'Charging:', 'TF测试': 'microSD Test',
    '触摸测试': 'Touch Test', 'wifi测试': 'Wi-Fi Test', '太阳之子': 'Album', '周杰伦': 'Artist',
    '播放全部': 'Play All', '导入歌单': 'Import Playlists', '导出歌单': 'Export Playlists', '测试歌单': 'Playlist',
    '共0首': '0 songs',
}
ENGLISH_IN = {'testmode/test_key.bin': {'中': 'Centre'}, 'kb_default_t9.bin': {'中': 'abc', '《》': '«»'},
              'dialog/search_dialog.bin': {'专辑': 'Albums', '风格': 'Genres'},
              'systemset/screensaver_about.bin': {}}

def english_ui(rel, data):
    """rel's widgets' Chinese text in English, and the T9 keyboard's Chinese page out of reach."""
    from ipod import decode, encode, walk
    root = decode(data)
    check(encode(root) == data, f'{rel}: UI round trip differs')
    upper = {id(n) for page in walk(root) if page[2].get('name') == 'upper' for n in walk(page)}
    for n in walk(root):
        props = n[2]
        if rel == 'kb_default_t9.bin' and props.get('name') == 'page:chinese':  # EN: the case toggle
            props['name'], props['text'] = ('page:lower', 'abc') if id(n) in upper else ('page:upper', 'ABC')
        if rel == 'kb_default_t9.bin' and props.get('name') == 'opt:《》':
            props['name'] = 'opt:«»'
        text = props.get('text', '')
        if not CJK.search(text):
            continue
        if rel == 'systemset/screensaver_about.bin':  # Polish, with a full-width comma
            props['text'] = text.replace('，', ', ')
        else:
            props['text'] = ENGLISH_IN.get(rel, {}).get(text) or ENGLISH[text]
    check(not any(CJK.search(n[2].get('text', '')) for n in walk(root)), f'Chinese left in {rel}')
    return encode(root)

# Fonts, the build's half of patch/script.c (docs/internals.md#themes, Scripts), down to neo_fonts:
# what the bundled faces keep of each script (FACE_RANGES), what stock's font gains (font_quotes,
# font_letters), and the faces' cuts and notices.

# The stock font (Arial merged with a CJK font) gives curly quotes the CJK em advance, a wide gap
# inside words wherever a tag has one; its cmaps map them to the straight glyphs instead. Its hearts
# mix too: the ratings' ♡ (CJK: smaller, higher, the em advance) is fitted to Arial's ♥ box, both a wider advance.
FONT = 'release/assets/default/raw/fonts/default.ttf'
QUOTES = {0x2018: 0x27, 0x2019: 0x27, 0x201c: 0x22, 0x201d: 0x22}

def font_quotes(data):
    """Only cmap is decompiled; fontTools copies every other table's bytes as they are, and head keeps
    its stock timestamp so the build is reproducible."""
    from fontTools.ttLib import TTFont
    font = TTFont(io.BytesIO(data), lazy=True, recalcTimestamp=False)
    for table in font['cmap'].tables:
        if table.isUnicode():
            check(all(c in table.cmap for c in QUOTES.values()), 'Font without straight quotes')
            table.cmap.update({c: table.cmap[q] for c, q in QUOTES.items()})
    glyf, hmtx, cmap = font['glyf'], font['hmtx'], font.getBestCmap()
    full, empty = glyf[cmap[0x2665]], glyf[cmap[0x2661]]
    check(not empty.isComposite() and empty.xMin == 2 and empty.yMax == 159, 'Unexpected ♡ glyph')
    sx, sy = (full.xMax - full.xMin) / (empty.xMax - empty.xMin), (full.yMax - full.yMin) / (empty.yMax - empty.yMin)
    empty.coordinates.transform(((sx, 0), (0, sy)))
    empty.coordinates.translate((full.xMin - round(empty.xMin * sx), full.yMin - round(empty.yMin * sy)))
    empty.coordinates.toInt()
    empty.recalcBounds(glyf)
    hmtx[cmap[0x2661]] = hmtx[cmap[0x2665]] = (hmtx[cmap[0x2665]][0] + 32, full.xMin)  # a gap between hearts
    out = io.BytesIO()
    font.save(out, reorderTables=False)
    return out.getvalue()

def font_unnamed(data):
    """The font without its list of glyph names (post format 3, as the Neo faces): 428 KB that only a font editor reads.
    Every glyph, its place and every other table stay; head keeps its stock timestamp."""
    from fontTools.ttLib import TTFont
    font = TTFont(io.BytesIO(data), lazy=True, recalcTimestamp=False)
    font.getGlyphOrder()
    font['post'].formatType = 3.0
    out = io.BytesIO()
    font.save(out, reorderTables=False)
    return out.getvalue()

FACE_RANGES = (       # what the two bundled faces keep of their sources: a row per script
    (0x20, 0x52f),    # Latin, Greek, Cyrillic
    (0x1ea0, 0x1ef9), # Vietnamese's letters with tone marks
    (0x2000, 0x21ff), # punctuation, arrows
)
# Letters stock's font lacks but can build from its own base letters and combining marks (font_letters):
# stock draws one font with no fallback, so they were left out on every screen. A row per script.
STOCK_LETTERS = (
    (0x1ea0, 0x1ef9),  # Vietnamese's letters with tone marks
    (0x1a0, 0x1a1),    # Ơ ơ
    (0x1af, 0x1b0),    # Ư ư
)
# Stock's combining marks have no advance: their ink is centred MARK_CX units left of the pen.
MARK_CX = -71
MARK_GAP, MARK_GAP_CAP = 16, 8  # a first mark above sits this far over a lowercase or a capital base's top
MARK_STACK = 3                  # a second mark stacked over the first
MARK_BESIDE = (-6, 12)          # a second mark beside the first: from its right edge, x in and y up; the grave mirrored, on its left
GRAVE_BESIDE = (-14, 24)        # the grave beside a circumflex: further in and higher, clear of the letter before it (đầu, Về)
MARK_TOP = 256                  # no mark above passes stock's own Â
HORN_ADVANCE = 14               # ơ ư: the horn widens its letter
DOT_Y = 24                      # the dot below ỵ sits this far right, under y's stem

def font_letters(data):
    """STOCK_LETTERS that stock's font (data) lacks, added: each a composite glyph of the plain base
    letter of its NFD (never stock's precomposed â ê ô ă, a different design from its ASCII and marks) and
    each mark, at an offset from the base's box; i under a mark above is dotless ı. A letter already in
    the font is left alone. head keeps its stock timestamp, as in font_quotes."""
    # ponytail: marks sit at fixed offsets from the base's box (stb_truetype reads no GPOS), tuned on stock
    # V1.39's font; a new base font needs them looked at again.
    import unicodedata
    from fontTools.pens.ttGlyphPen import TTGlyphPen
    from fontTools.ttLib import TTFont
    font = TTFont(io.BytesIO(data), recalcTimestamp=False)
    glyf, hmtx, cmap = font['glyf'], font['hmtx'], font.getBestCmap()
    horn, dot, grave, circumflex, tilde = '\u031b', '\u0323', '\u0300', '\u0302', '\u0303'
    for m in (circumflex, dot):
        g = glyf[cmap[ord(m)]]
        check(g.xMin + g.xMax == 2 * MARK_CX, 'Unexpected combining marks')
    o_top = glyf[cmap[ord('o')]].yMax
    for cp in (u for lo, hi in STOCK_LETTERS for u in range(lo, hi + 1) if u not in cmap):
        base, *marks = list(unicodedata.normalize('NFD', chr(cp)))
        if base == 'i' and set(marks) - {horn, dot}: base = '\u0131'
        if any(ord(c) not in cmap for c in (base, *marks)): continue  # left to the check below
        name = cmap[ord(base)]
        b = glyf[name]
        top, cx, advance = b.yMax, (b.xMin + b.xMax) / 2 - MARK_CX, hmtx[name][0]
        pen, first = TTGlyphPen(glyf), None
        pen.addComponent(name, (1, 0, 0, 1, 0, 0))
        for m in marks:
            g = glyf[cmap[ord(m)]]
            if m == horn:
                x, y = advance, top - o_top
                advance += HORN_ADVANCE
            elif m == dot:
                x, y = cx + (DOT_Y if base == 'y' else 0), 0
            else:
                check(g.yMin > 0, f'No rule for U+{ord(m):04X}')  # what follows places a mark above
                if first is None:
                    x, y = cx, top + (MARK_GAP_CAP if base.isupper() else MARK_GAP) - g.yMin
                elif m != tilde and (first[0] == circumflex or base.isupper()):
                    # ponytail: Ằ's grave keeps the mirror, level with Ắ's acute: any higher it runs into the breve's horn
                    dx, dy = GRAVE_BESIDE if (m, first[0]) == (grave, circumflex) else MARK_BESIDE
                    x = first[4] - dx - g.xMax if m == grave else first[1] + dx - g.xMin
                    y = first[2] + dy - g.yMin
                else:
                    x, y = cx, first[3] + MARK_STACK - g.yMin
                y = min(y, MARK_TOP - g.yMax)
                if first is None: first = (m, x + g.xMax, y + g.yMin, y + g.yMax, x + g.xMin)
            pen.addComponent(cmap[ord(m)], (1, 0, 0, 1, round(x), round(y)))
        letter = f'uni{cp:04X}'
        glyf[letter] = glyph = pen.glyph()
        glyph.recalcBounds(glyf)
        hmtx[letter] = (advance, glyph.xMin)
        for table in font['cmap'].tables:
            if table.isUnicode(): table.cmap[cp] = letter
    check(all(u in font.getBestCmap() for lo, hi in STOCK_LETTERS for u in range(lo, hi + 1)), "Font without its letters' parts")
    out = io.BytesIO()
    font.save(out, reorderTables=False)
    return out.getvalue()

PLAY_MARK = 0x25b6

def play_mark(font):
    """U+25B6 drawn into font, a face without one: the mark before View Queue's playing title
    (navigation.c stock_row_style), which a row could otherwise only show in stock's face. A triangle on
    the middle of the capitals, 78% of their height, its left edge a pixel in at a Classic row's size."""
    cap = font['OS/2'].sCapHeight
    x0, x1, y0, y1 = round(cap * .073), round(cap * .773), round(cap * .11), round(cap * .89)
    name, points = 'uni25B6', [(x0, y0), (x0, y1), (x1, (y0 + y1) // 2)]  # clockwise, as glyf's contours are
    def drawn(pen, points):
        pen.moveTo(points[0])
        for point in points[1:]: pen.lineTo(point)
        pen.closePath()
        return pen
    if 'CFF ' in font:
        from fontTools.pens.t2CharStringPen import T2CharStringPen
        cff = font['CFF '].cff
        top = cff.topDictIndex[0]
        pen = drawn(T2CharStringPen(x0 + x1 - top.Private.nominalWidthX, None), points[::-1])
        top.CharStrings.charStringsIndex.append(pen.getCharString(top.Private, cff.GlobalSubrs))
        top.CharStrings.charStrings[name] = len(top.CharStrings.charStringsIndex) - 1
        top.charset.append(name)
    else:
        from fontTools.pens.ttGlyphPen import TTGlyphPen
        font['glyf'][name] = drawn(TTGlyphPen(None), points).glyph()
    font['hmtx'][name] = (x0 + x1, x0)
    for table in font['cmap'].tables:
        if table.isUnicode(): table.cmap[PLAY_MARK] = name

def subset_font(src, family, ranges_macro, notice=None):
    """src given a play mark (play_mark), then cut to FACE_RANGES (its Latin, Vietnamese, Greek, Cyrillic
    and punctuation) and that mark, renamed family (its own name is the font's reserved name under OFL and GUST alike): the font's
    bytes and ranges_macro listing exactly what it keeps. notice, if any, goes in its description (name
    ID 10)."""
    from fontTools import subset
    from fontTools.ttLib import TTFont
    font = TTFont(src, recalcTimestamp=False)
    old = font['name'].getDebugName(1)
    label = ranges_macro.split('_')[0].title()
    have = sorted(u for u in font.getBestCmap() if any(a <= u <= b for a, b in FACE_RANGES))
    play_mark(font)
    have.append(PLAY_MARK)
    options = subset.Options()
    if notice: options.name_IDs.append(7)  # the trademark notice, as its licence asks
    sub = subset.Subsetter(options)
    sub.populate(unicodes=have)
    sub.subset(font)
    check(sorted(font.getBestCmap()) == have, f'{label} font subset lost characters')
    # A subset is a Modified Version: it may not carry the Reserved Font Name (its names; the notices
    # are the licence files FONT_NOTICES ships beside it)
    for rec in font['name'].names:
        if rec.nameID in (1, 3, 4, 6, 16, 17, 18, 21, 22):
            rec.string = str(rec).replace(old, family).replace(old.replace(' ', ''), family.replace(' ', ''))
            check(old.split()[0] not in str(rec), f'{label} font name {rec.nameID} keeps {old.split()[0]}')
    if notice:
        font['name'].setName(notice, 10, 3, 1, 0x409)
    if 'CFF ' in font:  # the outlines' own names (PostScript FontName, FullName, FamilyName)
        cff = font['CFF '].cff
        top = cff.topDictIndex[0]
        cff.fontNames = [n.replace(old, family).replace(old.replace(' ', ''), family.replace(' ', '')) for n in cff.fontNames]
        for key in ('FullName', 'FamilyName'):
            setattr(top, key, getattr(top, key).replace(old, family).replace(old.replace(' ', ''), family.replace(' ', '')))
        check(old.split()[0] not in ''.join(cff.fontNames + [top.FullName, top.FamilyName]), f'{label} font CFF name keeps {old.split()[0]}')
    out = io.BytesIO()
    font.save(out, reorderTables=False)
    runs = []
    for u in have:
        if runs and runs[-1][1] + 1 == u: runs[-1][1] = u
        else: runs.append([u, u])
    return out.getvalue(), f'#define {ranges_macro} {{' + ','.join(f'0x{u:x}' for r in runs for u in r) + '}'

# Neo's faces: Inter (OFL, assets/fonts; tools/inter_cut.py cuts the sources), Semibold for titles and Regular for
# second lines, each to its Latin (Vietnamese's letters with tone marks too), Greek, Cyrillic and punctuation, with a
# play mark (play_mark). NEO_RANGES, from the same cmap, lists exactly what both keep, so a label holding anything
# else (CJK, say) keeps the stock font. The digit faces are the same letters with tabular digits (a clock and a
# running time never shift) and the colon raised to the digits' middle.
# The design is drawn in CSS px: 1 px of a size is 1/1000 of the em, letters 0.01 em closer than Inter sets them.
# stb scales ascent - descent to the size, so the faces' line box is one em, its middle CSS's.
NEO_FACES = {'neo': ('SemiBold', False), 'neo-text': ('Regular', False), 'neo-num': ('SemiBold', True), 'neo-text-num': ('Regular', True),
             'neo-tight': ('SemiBold', False, -.025),  # Now Playing's title
             'neo-clock': ('Regular', True, -.055),  # the top line's time, clear of Home's divider
             'neo-huge': ('SemiBold', True, -.03),  # the lock screen's time
             'neo-note': ('Regular', False, -.022)}  # a setting's gray line
NEO_TTF = 'release/assets/default/raw/fonts/{}.ttf'
NEO_SPACING = -.01  # em, between letters
# OFL 2 asks each copy to hold its licence, and the subsets' name tables don't: it ships beside the fonts
FONT_NOTICES = ('Inter-OFL.txt',)

def neo_source(weight, digits, spacing=NEO_SPACING):
    """assets/fonts/Inter-<weight>.ttf as Neo sets it: TTF bytes subset_font cuts."""
    from fontTools.ttLib import TTFont
    font = TTFont(ROOT/f'assets/fonts/Inter-{weight}.ttf', recalcTimestamp=False)
    em, hhea, hmtx = font['head'].unitsPerEm, font['hhea'], font['hmtx']
    if digits:
        swap = {c: f'{n}.tf' for c, n in zip(range(0x30, 0x3a), 'zero one two three four five six seven eight nine'.split())}
        swap[0x3a] = 'colon.case.tf'
        for table in font['cmap'].tables:
            if table.isUnicode(): table.cmap.update({c: n for c, n in swap.items() if c in table.cmap})
    middle = (hhea.ascent + hhea.descent) / 2  # of CSS's line box, over the baseline
    hhea.ascent = round(middle + em / 2)
    hhea.descent, hhea.lineGap = hhea.ascent - em, 0
    for name, (advance, side) in list(hmtx.metrics.items()):
        if advance: hmtx[name] = (advance + round(spacing * em), side)
    out = io.BytesIO()
    font.save(out, reorderTables=False)
    return io.BytesIO(out.getvalue())

def neo_fonts():
    """{face: bytes} and NEO_RANGES, which every face shares."""
    cuts = {face: subset_font(neo_source(*how), 'Q2 Core Sans', 'NEO_RANGES') for face, how in NEO_FACES.items()}
    check(len({ranges for _, ranges in cuts.values()}) == 1, "Neo's faces keep different characters")
    return {face: data for face, (data, _) in cuts.items()}, next(ranges for _, ranges in cuts.values())

def relabel(data):
    """A strings/*.bin value replaced: after a u16 0 and a u16 pair count, a u32 offset to each key and
    value, in file order; the offsets past each change move with it."""
    for key, old, new in LABELS:
        pair = b'\0' + key + b'\0' + old + b'\0'
        times, look = 0, data.find(pair)
        while look >= 0:  # pairs one after another share a NUL: count them overlapping
            times, look = times + 1, data.find(pair, look + 1)
        # a key the table lists twice (scan_now, scan_spec) must hold the same words each time
        check(times >= 1 and data.count(b'\0' + key + b'\0') == times, f'Unexpected {key.decode()} label')
        start = 0
        for _ in range(times):
            at = data.find(pair, start)
            at += len(key) + 2
            n = 2 * struct.unpack_from('<H', data, 2)[0]
            offsets = [o + len(new) - len(old) if o > at else o for o in struct.unpack_from(f'<{n}I', data, 4)]
            data = bytearray(data[:at] + new + data[at + len(old):])
            struct.pack_into(f'<{n}I', data, 4, *offsets)
            start = at + len(new)
    return bytes(data)

# demo's .pdr section (offset, size): MIPS procedure descriptors past every LOAD segment, which nothing
# reads at run time. Zeroed, they pack to almost nothing, which keeps the rootfs within stock's size.
PDR = (0x62fe9c, 0x6b920)

def run(*args):
    return subprocess.check_output([str(a) for a in args], text=True)
def sha(b): return hashlib.sha256(b).hexdigest()

def source_sha256():
    """Hash every build input, so a test run cannot silently use a stale output directory."""
    h = hashlib.sha256()
    manual = [ROOT/'docs/manual'/f for f in ('build.py', 'guide.html')]
    for path in sorted([*(p for p in ROOT.glob('assets/**/*') if p.is_file()), *ROOT.glob('patch/*'),
                        *ROOT.glob('tools/*.py'), *ROOT.glob('tools/*.S'), *manual]):
        h.update(str(path.relative_to(ROOT)).encode() + b'\0')
        h.update(path.read_bytes())
    return h.hexdigest()

def dev_build():
    """The next --dev build number, past the untracked .build-number's and the one in the git directory
    every worktree of this checkout shares, so a second worktree's first build is not the first's V001i.
    Each file is replaced whole; an empty or unreadable one (a power loss mid-write) counts as 0."""
    counters = [ROOT/'.build-number']
    if (ROOT/'.git').exists():  # not an enclosing repo's, for a source archive unpacked inside one
      try: counters.append(ROOT/run('git', '-C', ROOT, 'rev-parse', '--git-common-dir').strip()/'build-number')
      except (OSError, subprocess.CalledProcessError): pass
    def read(counter):
        try: return int(counter.read_text())
        except (OSError, ValueError): return 0
    number = max(map(read, counters)) + 1
    for counter in counters:
        temp = counter.with_name(counter.name + '.tmp'); temp.write_text(f'{number}\n'); temp.replace(counter)
    return number

def j(addr): return 0x08000000 | addr >> 2  # MIPS j
def jal(addr): return 0x0c000000 | addr >> 2  # MIPS jal
def check(condition, message):
    if not condition: raise ValueError(message)
_T = TypeVar('_T')
def need(value: _T | None, message: str) -> _T:
    """value, or check's ValueError(message) where a search or lookup came back None."""
    if value is None: raise ValueError(message)
    return value
def jpeg_size(b):
    """Validate the splash's supported JPEG frame header and return its dimensions."""
    check(b[:2] == b'\xff\xd8', 'Logo must be a JPEG')
    i = 2
    while i < len(b):
        check(b[i] == 0xFF, 'Malformed JPEG')
        while i < len(b) and b[i] == 0xFF: i += 1
        check(i < len(b), 'Truncated JPEG marker')
        marker = b[i]
        i += 1
        if marker in (0xD9, 0xDA): break
        if marker == 0x01 or 0xD0 <= marker <= 0xD7: continue
        check(marker not in (0, 0xD8), 'Malformed JPEG marker')
        check(i + 2 <= len(b), 'Truncated JPEG segment')
        size = struct.unpack_from('>H', b, i)[0]
        check(size >= 2 and i + size <= len(b), 'Invalid JPEG segment length')
        if marker in (0xC0,0xC1,0xC2,0xC3,0xC5,0xC6,0xC7,0xC9,0xCA,0xCB,0xCD,0xCE,0xCF):
            check(size >= 8 and size == 8 + 3 * b[i+7], 'Invalid JPEG frame length')
            # Stock display_logo indexes decoded pixels as RGB triples (0x400ec0 onward),
            # but leaves libjpeg's output color space unchanged. Grayscale/CMYK are unsafe.
            check(marker == 0xC0 and b[i+2] == 8 and b[i+7] == 3,
                  'Logo must be an 8-bit, three-component baseline JPEG (not grayscale/CMYK)')
            h, w = struct.unpack_from('>HH', b, i+3)
            check(w > 0 and h > 0, 'Invalid JPEG dimensions')
            return w, h
        i += size
    raise ValueError('No JPEG size marker')
def symbols(p, table=None):
    out = {}
    for line in (table or run('readelf', '-Ws', p)).splitlines():
        s = line.split()
        if len(s) >= 8 and s[0].endswith(':'):
            try: out[s[7]] = int(s[1], 16)
            except ValueError: pass
    return out

def segments(b):
    phoff = struct.unpack_from('<I', b, 28)[0]
    size, num = struct.unpack_from('<HH', b, 42)
    check(size == 32, 'Unexpected ELF program header size')
    return [(phoff+i*size, struct.unpack_from('<8I', b, phoff+i*size)) for i in range(num)]
def fileoff(b, a):
    for _, (t, o, v, _, f, _, _, _) in segments(b):
        if t == 1 and v <= a < v+f: return o+a-v
    raise ValueError(f'Unmapped address {a:x}')

# Every saved g_time_zone index, in stock's order (0-26) then the additions: its label and TZ. Labels
# are literal, short enough for the 246 px row at 24 px; the offset is the standard one. The
# rows show the one in effect now instead, daylight saving included (ringnav_timezone_row). POSIX rules stand in where the rootfs tzdata is out of date: Mexico City
# and Tehran dropped DST in 2022, Fiji suspended it. Stock's GMT-12 row was Kwajalein, which is +12;
# its +6 Almaty is +5 since 2024, so that row is Dhaka.
TIMEZONES = (
    ('GMT-12 Baker Island', '<-12>12'), ('GMT-11 Midway', 'Pacific/Midway'),
    ('GMT-10 Honolulu', 'Pacific/Honolulu'), ('GMT-9 Anchorage', 'America/Anchorage'),
    ('GMT-8 Los Angeles', 'America/Los_Angeles'), ('GMT-7 Denver', 'America/Denver'),
    ('GMT-6 Mexico City', 'CST6'), ('GMT-5 New York', 'America/New_York'),
    ('GMT-4 Halifax', 'America/Halifax'), ("GMT-3:30 St. John's", 'America/St_Johns'),
    ('GMT-3 Buenos Aires', 'America/Argentina/Buenos_Aires'), ('GMT-1 Azores', 'Atlantic/Azores'),
    ('GMT+0 London', 'Europe/London'), ('GMT+1 Amsterdam', 'Europe/Amsterdam'),
    ('GMT+2 Bucharest', 'Europe/Bucharest'), ('GMT+3 Kuwait', 'Asia/Kuwait'),
    ('GMT+3:30 Tehran', '<+0330>-3:30'), ('GMT+4 Muscat', 'Asia/Muscat'),
    ('GMT+4:30 Kabul', 'Asia/Kabul'), ('GMT+5 Karachi', 'Asia/Karachi'),
    ('GMT+6 Dhaka', 'Asia/Dhaka'), ('GMT+7 Bangkok', 'Asia/Bangkok'),
    ('GMT+8 Shanghai', 'Asia/Shanghai'), ('GMT+9 Tokyo', 'Asia/Tokyo'),
    ('GMT+9:30 Adelaide', 'Australia/Adelaide'), ('GMT+10 Sydney', 'Australia/Sydney'),
    ('GMT+12 Fiji', '<+12>-12'),
    ('GMT-9:30 Marquesas', 'Pacific/Marquesas'), ('GMT-2 South Georgia', 'Atlantic/South_Georgia'),
    ('GMT+5:30 Colombo', 'Asia/Colombo'), ('GMT+5:45 Kathmandu', 'Asia/Kathmandu'),
    ('GMT+6:30 Yangon', 'Asia/Yangon'), ('GMT+8:45 Eucla', 'Australia/Eucla'),
    ('GMT+10:30 L. Howe', 'Australia/Lord_Howe'), ('GMT+11 Noumea', 'Pacific/Noumea'),
    ('GMT+12:45 Chatham', 'Pacific/Chatham'), ('GMT+13 Tongatapu', 'Pacific/Tongatapu'),
    ('GMT+14 Kiritimati', 'Pacific/Kiritimati'),
    ('GMT-6 Chicago', 'America/Chicago'), ('GMT-7 Phoenix', 'America/Phoenix'),
    ('GMT+5:30 Kolkata', 'Asia/Kolkata'), ('GMT+10 Brisbane', 'Australia/Brisbane'),
    ('GMT+12 Auckland', 'Pacific/Auckland'),
)
# LIGHT=2 goes by the wall clock, as demo's Auto: the boot shell has no TZ, so the saved index picks it.
# One missing or out of range is config_init's: index 22.
LOGO_ZONES = ' '.join(f"{i}) z='{zone}';;" for i, (_, zone) in enumerate(TIMEZONES)) + f" *) z='{TIMEZONES[DEFAULT_ZONE][1]}';;"
LOGO_HOOK = (b'   \tdisplay_logo /release/assets/default/raw/images/xx/logo.jpg\n',
             # Q2 Core 1.2.4: the logo first, always: stock's display_logo switches the panel on (fb_enable), which
             # nothing has done this early; then q2video's boot mode draws the animation over it, as it draws Videos
             # on the panel (1.2.0's ffmpeg fbdev and 1.2.3's q2video, without the logo first, both left the Q2 on
             # the logo). 1.2.8: its log (1.2.4's, which found that) is gone, and its old file with it.
             b'   \tl=%s; [ -f $l ] || l=/mnt/data/boot-logo.jpg; [ -f $l ] || { l=/%s; light=0; grep -qx LIGHT=1 /mnt/data/config.ini 2>/dev/null && light=1; grep -qx LIGHT=2 /mnt/data/config.ini 2>/dev/null && { case $(sed -n s/^TIMEZONE=//p /mnt/data/config.ini) in %s esac; case $(TZ=$z date +%%H) in 0[7-9]|1[0-8]) light=1;; esac; }; [ $light = 1 ] && [ -f /%s ] && l=/%s; }; '
             % (STARTUP_IMAGE.encode(), LOGO.encode(), LOGO_ZONES.encode(), LOGO_LIGHT.encode(), LOGO_LIGHT.encode()) +
             # 1.2.5 (the Q2 logo showed before the animation): with an animation, display_logo shows its
             # first frame instead (ANIM_FIRST, made from it once by stock ffmpeg, turned, a 320x375 baseline JPEG as
             # display_logo takes; Settings removes it whenever the animation changes), the logo only if that fails.
             # 1.9.5: nothing is shown once the flag is gone: the player has the screen (BOOT_HOOK's limit)
             b'rm -f /mnt/data/q2-bootanim.log; a=%s; f=%s; j=%s; o=%s; [ -f $o ] && { echo $(wc -c <$o) $(wc -c <$j) >%s; rm -f $o $j; }; if [ -f $a ]; then [ -s $j ] || { /usr/bin/ffmpeg -nostdin -v quiet -y -i $a -vf scale=375:320:force_original_aspect_ratio=increase:flags=fast_bilinear,format=yuvj444p,crop=375:320,transpose=clock -frames:v 1 -q:v 2 -f mjpeg $j.tmp && mv -f $j.tmp $j; }; rm -f $j.tmp; [ -e $f ] && { display_logo $j || display_logo $l; /%s -b $a 2>/dev/null & [ -e $f ] && echo $! >$f; wait $!; }; else display_logo $l; fi; rm -f $f\n'
             % (ANIM.encode(), ANIM_FLAG.encode(), ANIM_FIRST.encode(), ANIM_OLD.encode(), ANIM_OLD_SIZE.encode(), HELPER.encode()))
def wallpaper(path):
    """A Lock Screen picture as packed: the screen's own 375 x 320, a baseline JPEG with nothing in it but the picture."""
    data = path.read_bytes()
    check(len(path.name) <= 40 and data[:2] == b'\xff\xd8', f'{path.name}: not a JPEG, or its name is too long')
    at = 2
    while data[at] == 0xff and data[at + 1] != 0xda:
        kind, size = data[at + 1], struct.unpack_from('>H', data, at + 2)[0]
        check(kind not in range(0xe1, 0xf0) and kind != 0xfe, f'{path.name}: carries metadata (tools/wallpaper.py strips it)')
        if kind in (0xc0, 0xc2):
            check(kind == 0xc0 and struct.unpack_from('>HH', data, at + 5) == (320, 375), f'{path.name}: not a baseline 375 x 320')
        at += 2 + size
    return data
def timezone_offset(label):
    sign, h, m = need(re.match(r'GMT([+-])(\d+)(?::(\d+))?', label), f'Unexpected time zone {label}').groups()
    return (1 if sign == '+' else -1) * (int(h) * 60 + int(m or 0))
# The rows, west to east: the saved index each row shows.
TIMEZONE_ORDER = sorted(range(len(TIMEZONES)), key=lambda i: (timezone_offset(TIMEZONES[i][0]), TIMEZONES[i][0]))

def patch_timezones(demo):
    # Keep the stock indices so saved zones survive; fit the extra rows in the existing table.
    start = fileoff(demo, 0x782f90)
    original = demo[start:start+28*64]
    labels = [original[i:i+64].split(b'\0')[0] for i in range(0, len(original), 64)]
    check(labels[0] == b'timedate_auto' and labels[-1] == b'timezone_gmt+12', 'Unexpected timezone labels')
    labels = labels[:1] + [label.encode() for label, _ in TIMEZONES]
    check(len(labels)*32 <= len(original) and all(len(label) < 32 for label in labels), 'Timezone labels exceed stock table')
    demo[start:start+len(original)] = b''.join(label.ljust(32, b'\0') for label in labels).ljust(len(original), b'\0')
    for address, old, new in (
        (0x4c1d48, 0x00102980, 0x00102940),  # label stride: 64 -> 32
        (0x4c2048, 0x2402001c, 0x24020000 | len(labels)),
        (0x4c2564, 0x2402001c, 0x24020000 | (len(labels)-1)),
        (0x508998, 0x2c43001b, 0x2c430000 | (len(labels)-1)),  # boot accepts saved additions
    ):
        off = fileoff(demo, address)
        check(struct.unpack_from('<I', demo, off)[0] == old, f'Unexpected timezone code at {address:x}')
        struct.pack_into('<I', demo, off, new)

FUNCTIONS = {
 '_create_vector': ('void *', 'const char *'),
 'vector_init': ('void', 'void *'),
 '_vector_push_back': ('void', 'void *, ...'),
 'sqlite3_open': ('int', 'const char *, void **'),
 'sqlite3_close': ('int', 'void *'),
 'sqlite3_exec': ('int', 'void *, const char *, int (*)(void *, int, char **, char **), void *, char **'),
 'getMusicByPlayList': ('int', 'int'),
 'sort_playlist_addtime': ('int', 'int'),
 'getAllPlayList': ('int', 'void'),  # every playlist's header, into tools_pdeq_directory (coverflow.c's playlists)
 'checkPlayListExist': ('int', 'void *, int'),
 'toolsSetTimeZone': ('int', 'const char *'),
 'widget_on': ('unsigned', 'void *, unsigned, int (*)(void *, void *), void *'),
 'widget_set_visible': ('int', 'void *, int, int'),
 'widget_set_opacity': ('int', 'void *, unsigned'),
 'widget_set_enable': ('int', 'void *, int'),
 # Crossfade's page (crossfade.c): stock's Boot volume slider, its value a double
 'slider_set_min': ('int', 'void *, double'), 'slider_set_max': ('int', 'void *, double'),
 'slider_set_step': ('int', 'void *, double'), 'slider_set_value': ('int', 'void *, double'),
 'widget_set_text_utf8': ('int', 'void *, const char *'),
 'text_selector_count_options': ('unsigned', 'void *'),
 'text_selector_set_selected_index': ('int', 'void *, unsigned'),
 'widget_use_style': ('int', 'void *, const char *'),
 'widget_set_name': ('int', 'void *, const char *'),
 'widget_set_sensitive': ('int', 'void *, int'),
 'widget_to_local': ('int', 'void *, void *'),
 'widget_dispatch_event_to_target_recursive': ('int', 'void *, void *'),
 'label_create': ('void *', 'void *, int, int, int, int'),
 'label_resize_to_content': ('int', 'void *, unsigned, unsigned, unsigned, unsigned'),  # Classic's toast (navigation.c toast_paint)
 'stock_search': ('int', 'void *, void *'),
 'stock_search_history': ('int', 'void *'),  # Search's recent searches read again, or its tip with none (search.c)
 'widget_set_children_layout': ('int', 'void *, const char *'),
 'widget_get_canvas': ('void *', 'void *'),  # the lyrics page measures its lines (lyrics.c)
 'widget_resize': ('int', 'void *, int, int'),
 'widget_layout_children': ('int', 'void *'),
 'widget_lookup': ('void *', 'void *, const char *, int'),
 'scroll_bar_scroll_to': ('int', 'void *, int, unsigned'),
 'navigator_back_to_home': ('int', 'void'),
 'navigator_switch_to_with_context': ('int', 'const char *, const void *, int'),
 'window_manager': ('void *', 'void'),
 'window_manager_get_top_window': ('void *', 'void *'),
 'window_manager_is_animating': ('int', 'void *'),
 'window_manager_get_pointer_pressed': ('int', 'void *'),
 'main_loop': ('void *', 'void'),  # +LOOP_PRESSED: the touch thread's own down flag (navigation.c stale_note)
 'widget_get_visible': ('int', 'void *'),
 'widget_get_prop_bool': ('int', 'void *, const char *, int'),
 'widget_get_prop_int': ('int', 'void *, const char *, int'),
 'style_get_int': ('int', 'void *, const char *, int'),
 'widget_get_prop_str': ('const char *', 'void *, const char *, const char *'),
 'widget_get_text': ('const unsigned *', 'void *'),
 'widget_get_text_utf8': ('int', 'void *, char *, unsigned'),
 'widget_get_type': ('const char *', 'void *'),
 'widget_count_children': ('unsigned', 'void *'),
 'widget_is_window': ('int', 'void *'),
 'widget_get_child': ('void *', 'void *, unsigned'),
 'widget_set_prop_int': ('int', 'void *, const char *, int'),
 'widget_set_prop_str': ('int', 'void *, const char *, const char *'),
 'pages_set_active_by_name': ('int', 'void *, const char *'),
 'edit_set_select': ('int', 'void *, unsigned, unsigned'),
 'widget_invalidate_force': ('int', 'void *, void *'),
 'widget_animator_start': ('int', 'void *'),
 'widget_animator_prop_create': ('void *', 'void *, unsigned, unsigned, int, const char *'),  # Home's Settings slide
 'widget_animator_prop_set_params': ('int', 'void *, double, double'),
 'widget_animator_scroll_set_params': ('int', 'void *, int, int, int, int'),
 'slide_menu_set_value': ('int', 'void *, int'),
 'slide_menu_item_width': ('int', 'void *'),
 'slide_menu_on_scroll_done': ('int', 'void *, void *'),
 'widget_animator_scroll_create': ('void *', 'void *, unsigned, unsigned, int'),
 'widget_animator_on': ('unsigned', 'void *, unsigned, int (*)(void *, void *), void *'),
 'widget_set_focused': ('int', 'void *, int'),
 'input_method': ('void *', 'void'),
 'input_method_request': ('int', 'void *, void *'),
 'widget_animator_pause': ('int', 'void *'),
 'widget_animator_destroy': ('int', 'void *'),
 'easing_get': ('void *', 'int'),  # Coverflow's glides set a reused animator's easing
 'canvas_get_clip_rect': ('int', 'void *, void *'),
 'canvas_set_clip_rect': ('int', 'void *, const void *'),
 'canvas_set_fill_color': ('int', 'void *, unsigned'),
 'canvas_set_stroke_color': ('int', 'void *, unsigned'),
 'canvas_stroke_rect': ('int', 'void *, int, int, int, int'),
 'canvas_fill_rect': ('int', 'void *, int, int, int, int'),
 'canvas_draw_icon': ('int', 'void *, void *, int, int'),
 'canvas_set_font': ('int', 'void *, const char *, unsigned'),
 'canvas_set_text_color': ('int', 'void *, unsigned'),
 'canvas_draw_text_in_rect': ('int', 'void *, const unsigned *, unsigned, const void *'),
 'canvas_draw_text': ('int', 'void *, const unsigned *, unsigned, int, int'),  # Books (books.c)
 'canvas_measure_text': ('float', 'void *, const unsigned *, unsigned'),
 'canvas_fill_rounded_rect': ('int', 'void *, const void *, const void *, const void *, unsigned'),
 'canvas_stroke_rounded_rect': ('int', 'void *, const void *, const void *, const void *, unsigned, unsigned'),
 # The PEQ curve (peq_ui.c) and the visualizer (visualizer.c): AWTK's software nanovg, float_t float, color_t by value
 'canvas_get_vgcanvas': ('void *', 'void *'),
 'vgcanvas_save': ('int', 'void *'), 'vgcanvas_restore': ('int', 'void *'),
 'vgcanvas_translate': ('int', 'void *, float, float'),
 'vgcanvas_begin_path': ('int', 'void *'), 'vgcanvas_close_path': ('int', 'void *'),
 'vgcanvas_move_to': ('int', 'void *, float, float'), 'vgcanvas_line_to': ('int', 'void *, float, float'),
 'vgcanvas_arc': ('int', 'void *, float, float, float, float, float, int'),
 'vgcanvas_fill': ('int', 'void *'), 'vgcanvas_stroke': ('int', 'void *'),
 'vgcanvas_set_fill_color': ('int', 'void *, unsigned'), 'vgcanvas_set_stroke_color': ('int', 'void *, unsigned'),
 'vgcanvas_set_fill_linear_gradient': ('int', 'void *, float, float, float, float, unsigned, unsigned'),
 'vgcanvas_set_line_width': ('int', 'void *, float'), 'vgcanvas_set_line_cap': ('int', 'void *, const char *'),
 'vgcanvas_set_line_join': ('int', 'void *, const char *'),
 'pointer_event_init': ('void *', 'void *, int, void *, int, int'),
 'time_now_ms': ('unsigned', 'void'),
 'sleep_ms': ('int', 'unsigned'),
 'timer_add': ('unsigned', 'int (*)(const void *), void *, unsigned'),
 'idle_add': ('unsigned', 'int (*)(const void *), void *'),
 'timer_remove': ('int', 'unsigned'),
 'tk_strcmp': ('int', 'const char *, const char *'),
 'tk_sha256_init': ('int', 'void *'),
 'tk_sha256_hash': ('int', 'void *, const void *, unsigned'),
 'tk_sha256_done': ('int', 'void *, unsigned char *'),
 'slide_menu_scroll_to_next': ('int', 'void *'),
 'slide_menu_scroll_to_prev': ('int', 'void *'),
 'table_client_stop_animator_scroll': ('int', 'void *'),
 'table_client_set_yoffset': ('int', 'void *, int'),
 'table_row_set_index': ('int', 'void *, int'),
 'widget_dispatch_recursive': ('int', 'void *, void *'),
 'event_init': ('void *', 'void *, unsigned, void *'),
 'table_row_of': ('void *', 'void *'),  # the table row holding a widget, or 0
 'widget_dispatch_simple_event': ('int', 'void *, unsigned'),
 'scroll_view_set_offset': ('int', 'void *, int, int'),
 'slide_view_set_active_ex': ('int', 'void *, unsigned, int'),  # its page, with or without the slide (upnext.c)
 'scroll_view_scroll_to': ('int', 'void *, int, int, int'),
 'table_client_scroll_to': ('int', 'void *, int'),
 'table_client_get_virtual_h': ('int', 'void *'),
 'scroll_view_scroll_delta_to': ('int', 'void *, int, int, int'),
 'widget_destroy_children': ('int', 'void *'),
 'widget_destroy': ('int', 'void *'),  # Streaming's Baidu Netdisk row (home.c ringnav_stream)
 'list_item_create': ('void *', 'void *, int, int, int, int'),
 'hscroll_label_create': ('void *', 'void *, int, int, int, int'),
 'set_hscroll_label_attribute': ('void', 'void *'),
 'hscroll_label_set_only_focus': ('int', 'void *, int'),
 'hscroll_label_set_only_parent_focus': ('int', 'void *, int'),
 'hscroll_label_set_ellipses': ('int', 'void *, int'),
 'hscroll_label_set_xoffset': ('int', 'void *, int'),
 'hscroll_label_start': ('int', 'void *'),
 'hscroll_label_cast': ('void *', 'void *'),
 'hscroll_label_stop': ('int', 'void *'),
 'widget_add_timer': ('unsigned', 'void *, int (*)(const void *), unsigned'),
 'widget_set_text': ('int', 'void *, const unsigned *'),
 'widget_off_by_func': ('int', 'void *, unsigned, void *, void *'),
 'widget_off_by_tag': ('int', 'void *, unsigned'),
 'widget_off_by_ctx': ('int', 'void *, void *'),  # Home's Library list (home.c library_rows)
 'on_home_music_onclick': ('int', 'void *, void *'),  # stock's Library card, which Home's Full keeps (coverflow.c home_library)
 'on_home_stream_onclick': ('int', 'void *, void *'),  # stock's Streaming card, the same (coverflow.c home_streaming)
 'window_close': ('int', 'void *'),
 'dialog_quit': ('int', 'void *, unsigned'),  # quick settings' close, as its swipe up ends (0x4a2158)
 'window_manager_close_window_force': ('int', 'void *, void *'),
 'navigator_to': ('int', 'const char *'),
 'navigator_to_with_context': ('int', 'const char *, const void *'),
 'window_manager_get_input_device_status': ('char *', 'void *'),
 'airplayGetFlag': ('int', 'void'),
 'tk_snprintf': ('int', 'char *, unsigned, const char *, ...'),
 'toolsTimeItoa': ('int', 'char *, int'),
 'getMusicByAlbum': ('int', 'const char *'),
 'getMusicByAlbumAndSonger': ('int', 'const char *, const char *, int'),
 'getMusicByAlbumAndAlbumSonger': ('int', 'const char *, const char *, int'),
 'toolsLoadDirectory': ('int', 'const char *'),
 'toolsCheckTypeDeque': ('int', 'void *, int'),
 'get_specfolderurl': ('void', 'int, char *, int'),
 'get_specfoldersize': ('int', 'void'),  # the folders Scan Folders lists
 'clear_specfoldervariate': ('void', 'void'),  # frees that list, its path and its scroll stack
 # Queue menu rows (navigation.c): artist/composer/genre queries, My Fav, the batch selection record
 'getMusicBySonger': ('int', 'const char *'),
 'getMusicByAlbumArtist': ('int', 'const char *'),
 'getMusicByComposer': ('int', 'const char *'),
 'getMusicByGenre': ('int', 'const char *'),
 'getMusicByAlbumAndComposer': ('int', 'const char *, const char *, int'),
 'getMusicByAlbumAndGenre': ('int', 'const char *, const char *, int'),
 'checkFavExist': ('int', 'void *'),
 'getAllFav': ('int', 'void'),
 # Long Songs (library_lists.c): a file's length, probed once, as stock's scanner reads tags
 'taglib_file_new': ('void *', 'const char *, int'),
 'taglib_file_tag': ('void *', 'void *'),
 'toolsCheckItemExist': ('int', 'void *, const char *, int'),
 'toolsGetMusicInfo': ('int', 'int, char *, const char *'),
 'toolsFixId3ErrorCode': ('void', 'int, const char *, char *, char *, int'),  # tags.c ogg_music_info
 'toolsUpdateDbTable': ('int', 'const char *, const char *'),
 'toolsTrimRight': ('void', 'char *'),
 'toolsHanziToPinyin': ('int', 'const char *, char *'),
 'toolsInitDatabase': ('int', 'const char *, const char *, int, int'),  # library_scan.c: db, table, drop, 0
 'toolsClearDbCount': ('void', 'void'),
 'toolsLoadAllFile': ('int', 'const char *, const char *, int'),  # dir, table, check; scan_subfolder.c too
 'toolsDatabaseCommit': ('void', 'void'),
 'toolsGetFreeSpace': ('int', 'const char *'),  # over 1 MB
 'toolsGetUserStop': ('int', 'void'),  # toolsStopUpdateMusic's flag: the scan dialog's Back
 # Q2 Core 1.1's Quick Settings cards: the scan's running count and its Cancel, Wi-Fi transfer's Stop
 'toolsGetMusicNum': ('int', 'void'),
 'toolsStopUpdateMusic': ('int', 'void'),
 'switch_wifitransport': ('int', 'int'),
 'navigator_close': ('int', 'const char *'),
 # the lock picture grid's camera tile (lockscreen.c), clickable and on the wheel as stock's tiles
 'image_base_set_clickable': ('int', 'void *, int'),
 'widget_set_focusable': ('int', 'void *, int'),
 'taglib_file_audioproperties': ('void *', 'void *'),
 'taglib_file_free': ('void', 'void *'),
 'deleteMusicFromFav': ('int', 'void *'),
 'batch_init_selectrecord': ('int', 'int'),
 'batch_set_selectitem': ('int', 'int'),
 'batch_get_selectitem': ('int', 'int'),
 'batch_add_file': ('int', 'int, int, void *, void *, int'),
 'navigator_window_is_exist': ('int', 'const char *'),
 'mclStartPlayer': ('int', 'void'),
 'player_start_queue': ('int', 'int'),
 'mclStop': ('int', 'void'),
 'mclGetPlayTime': ('int', 'int *, int *'),
 'mclSetStartSeekTime': ('int', 'int'),
 'mcl_open_preload': ('int', 'void'),
 'mclLoadPlayList': ('int', 'void *, int, int'),
 'mcl_shuffle_pick': ('int', 'int'),
 'getAllAlbum': ('int', 'void'),
 # Shuffle Songs (library_lists.c): every song, shuffle saved as the play-mode setting does, a random start
 'getAllMusic': ('int', 'int'),
 'music_nagvation_title': ('int', 'int'),  # Library -> Songs' load (navigation.c songs_load)
 'mclGetPlayM3uFlag': ('int', 'void'),  # stock ignores Folder Skip on an M3U (playback.c change_restarts)
 'config_playmode': ('int', 'int, int'),
 'config_lighttime': ('int', 'int'),  # Screen Off Time's choice, 0 to 5: set, saved, its countdown begun
 'toolsRandnum': ('int', 'int'),
 'widget_restack': ('int', 'void *, unsigned'),
 'widget_index_of': ('int', 'void *'),  # Centred Now Playing's column back in its place (np_lyrics.c np_full)
 'toolsThumbSpecCover': ('int', 'const char *, const char *, int, int'),
 'toolsGetAlbumCover': ('int', 'const char *, const char *, int, int'),
 'toolsGetExternCover': ('int', 'const char *, const char *, int, int'),
 'window_create': ('void *', 'void *, int, int, int, int'),
 'widget_factory': ('void *', 'void'),
 'widget_factory_create_widget': ('void *', 'void *, const char *, void *, int, int, int, int'),
 'image_create': ('void *', 'void *, int, int, int, int'),
 'image_set_draw_type': ('int', 'void *, int'),
 'image_base_set_image': ('int', 'void *, const char *'),
 'widget_load_image': ('int', 'void *, const char *, void *'),
 'widget_unload_image': ('int', 'void *, void *'),
 'list_view_create': ('void *', 'void *, int, int, int, int'),
 'scroll_view_create': ('void *', 'void *, int, int, int, int'),
 'navigator_back': ('int', 'void'),
 'write_int_config': ('int', 'int, const char *, const char *'),
 'toolsWriteConfig': ('int', 'const char *, const char *, const char *, const char *'),
 'toolsReadConfig': ('int', 'const char *, const char *, const char *, char *, const char *'),
 'toolsCopyFile': ('int', 'const char *, const char *'),  # the bytes read, -1 when either can't open (system.c)
 'button_create': ('void *', 'void *, int, int, int, int'),
 'widget_move_resize': ('int', 'void *, int, int, int, int'),
 # The artist page's toolbar (navigation.c artist_bar): its tabs move down under it
 'widget_set_self_layout_params': ('int', 'void *, const char *, const char *, const char *, const char *'),
 'widget_layout': ('int', 'void *'),
 'tk_str_end_with': ('int', 'const char *, const char *'),
 'tk_str_start_with': ('int', 'const char *, const char *'),
 'image_manager': ('void *', 'void'),
 'image_manager_unload_all': ('int', 'void *'),
 'image_manager_unload_bitmap_by_name': ('int', 'void *, const char *'),
 'bitmap_get_line_length': ('unsigned', 'void *'),
 'bitmap_lock_buffer_for_write': ('unsigned char *', 'void *'),
 'bitmap_unlock_buffer': ('int', 'void *'),
 'bitmap_lock_buffer_for_read': ('const unsigned char *', 'void *'),
 'bitmap_get_bpp': ('unsigned', 'void *'),
 'bitmap_get_physical_line_length': ('unsigned', 'void *'),
 # Coverflow depth (coverflow.c): its frame bitmap, reading decoded covers, and the slide_menu stride
 'bitmap_create_ex': ('void *', 'unsigned, unsigned, unsigned, unsigned'),
 'bitmap_destroy': ('int', 'void *'),
 'bitmap_lock_buffer_for_read': ('const unsigned char *', 'void *'),
 'canvas_draw_image': ('int', 'void *, void *, const void *, const void *'),
 'widget_paint': ('int', 'void *, void *'),  # the system bar, under a dialog that covers it (classic_pages.c search_paint)
 # Cover Flow's flip paints the tracks panel to a bitmap as stock's window snapshots do (coverflow.c flip_capture)
 'canvas_offline_create': ('void *', 'unsigned, unsigned, unsigned'),
 'canvas_offline_begin_draw': ('int', 'void *'),
 'canvas_offline_end_draw': ('int', 'void *'),
 'canvas_offline_destroy': ('int', 'void *'),
 'canvas_translate': ('int', 'void *, int, int'),
 'widget_vtable_on_paint_self': ('int', 'void *, void *'),  # native foreground for fallback weight
 'widget_on_paint_children': ('int', 'void *, void *'),  # a wallpaper thumbnail's check badge (lockscreen.c)
 'slide_menu_set_spacer': ('int', 'void *, int'),
 'playing_timer_start': ('int', 'void *'),
 'playing_timer_clear': ('int', 'void *'),
 'player_seek_time': ('int', 'int'),
 'player_playtime': ('int', 'void'),
 'prev_quick_click': ('int', 'void'), 'next_quick_click': ('int', 'void'),
 'player_mainscheduling': ('int', 'void'),
 'player_playtime_and_length': ('int', 'int *, int *'),  # elapsed, total: track seconds; -1 none
 'player_start': ('int', 'void *, int, int, int'),
 'buzzeer_switch': ('int', 'int'),  # the stock key click; it reads g_keytone_flag
 # Headphones required (g_block_withoutphone_flag) with no output: toasts (0) and returns 1, as before each stock start
 'check_forbid_play_no_headset': ('int', 'int'),
 'on_wm_keyup_fun': ('int', 'void *, void *'),  # stock key-up: np_single replays a centre release
 'get_wifisignal': ('int', 'void'),  # the status bar's Wi-Fi bars, 1-4; -1 when not connected
 'get_tfcard_memory': ('void', 'void'),  # refresh the card's space for About and the cover worker
 'fwupdate_tf': ('int', 'void'),  # System Update's TF card update: battery check, confirm, flash
 'widget_set_tr_text': ('int', 'void *, const char *'),
 # Podcasts and Audiobooks (navigation.c): folder_page's reload of g_folder_path, title and list rebuild
 'folder_reload_data': ('int', 'void'),
 'folder_reset_variable': ('int', 'void'),  # a fresh visit: layer 0, no path, enter history or CUE
 'folder_reinit_navbarname': ('int', 'void'),
 'folder_refresh': ('int', 'void *'),
 # Q2 Core 1.2.1: Files' folder menu's Delete (queue_menu.c); a folder by rm -rf, quoted (FOLDER_RM_CALL)
 'remove_file': ('int', 'const char *'),
 'album_covermode': ('int', 'void *, void *'),  # album_page's list/grid switch's click (library_lists.c album_view_toggle)
 # Videos (books.c): stop the music, the DAC's power, and the screen and standby timeouts held off
 'mclGetOutputWay': ('int', 'void'),
 'mclGetLyricSize': ('int', 'void'),  # the playing track's lyric lines, 0 without
 'player_play_pause': ('int', 'void'),
 'player_next_music': ('int', 'void'), 'player_prev_music': ('int', 'void'),
 'getBtLinkSize': ('int', 'void'), 'getBtLinkItem': ('int', 'int, int *, char *'),
 'getBtLinkStatus': ('int', 'char *'), 'addBtLinkItem': ('void', 'char *, int'),
 'updateBtLinkStatus': ('int', 'int, char *'), 'checkPairDev': ('int', 'char *'),
 # Q2 Core 1.6.1: a Bluetooth device row's own click (connect, disconnect; unpair with its confirm from x 276 on),
 # and the codec's name as the Bluetooth page's Quality row shows it
 'btdev_click': ('int', 'void *, void *'), 'get_bluetoothcoding_text': ('int', 'int, char *, int'),
 # a Wi-Fi row's own click (connect, password, disconnect; forget with its confirm from x 276 on); 1 for a saved network
 'wifi_net_click': ('int', 'void *, void *'), 'networkCheckConnectedSsid': ('int', 'char *'),
 # stock's PNG writer: 8-bit RGB from row pointers, 1 when written (recap.inc's saved screens)
 'write_png_file': ('int', 'const char *, unsigned char **, int, int'),
 'btctl_create_daemon_thread': ('int', 'void *'),
 'initBluetoothParam': ('void', 'void'),
 'btctl_set_prompt_callback': ('void', 'void *, void *'),
 'btctl_device_status_callback': ('void', 'void *, void *'),
 'btctl_set_a2dp_callback': ('void', 'void *, void *'),
 'btrecvA2dpFunc': ('int', 'int, void *, void *'),
 'mclGetCueFlag': ('int', 'void'),  # the playing record has a CUE start or end
 'mclGetPlayStatus': ('int', 'void'),  # 1 stopped, 2 playing, 3 paused (mclStop, mclSetResume, mclSetPause)
 'player_stop': ('int', 'void'),
 'player_save_start': ('int', 'int'),  # pause: mclStartPlayer at the saved seek, then paused if set
 'mclGetSavePlayStatus': ('int', 'void'),  # player_save_stop's mclGetPlayStatus, unless that was 1
 'save_memoryplay_info': ('int', 'void'),  # Memory playback's queue and position, as into_poweroff saves them
 'mclSetDacPwr': ('int', 'int'),
 # the power-off page's own calls (goodbye.c): the backlight's level (0 off), the screen on or off, all saved and
 # stopped, and off, which never returns
 'toolSetBackLight': ('int', 'int'), 'screen_action': ('int', 'int'),
 'into_poweroff': ('int', 'void'), 'device_poweroff': ('int', 'void'),
 'reset_poweroptions_timer': ('int', 'int, int, int'),
 'get_mountdev': ('int', 'char *'),  # the card's partition (/dev/mmcblk0p1) into 64 bytes, "" without one
 'btctl_transport_get_volume': ('int', 'void'),
 'btctl_transport_set_volume': ('int', 'int'),
 'device_set_volume': ('int', 'int, int'),  # volume, notify: the DAC's or hciplayer's, as the volume dialog
 # Spotify (spotify.c): the headphone output as a headset insert sets it, then PCM mode and unmuted, as AirPlay's page
 'config_outputchannel': ('int', 'int, int'),  # g_headset_output, 2
 'config_filtermode': ('int', 'int'),  # sound_effects.c: the DAC's filter, set and saved
 'mclSetPcmMode': ('int', 'void'),
 'mclSetMute': ('int', 'int'),
 'toolsTrimLeft': ('void', 'char *'),
 'switch_charge_enable': ('int', 'int'),  # 1 charges: the active-low charge enable on GPIO PE22 (usbmode_page_init)
 'toolsGpioSetValue': ('int', 'const char *, int'),
 'toolsGpioGetValue': ('int', 'const char *'),  # USB charge inhibit readback, not a current measurement
 # Coverflow's Sort: another ORDER BY over getAllAlbum's grouping, filled by its own row callback
 'toolsQueryDbTable': ('int', 'const char *, const char *, void *, int'),  # db, sql, row, name sort
 'album_row': ('int', 'void *, int, char **, char **'),
 'db_song_row_callback': ('int', 'void *, int, char **, char **'),  # select * rows of songtable: a song record each (songs_by_path)
 'albumcoverinfo_init': ('int', 'void *'),  # a list's cover tasks, each a copy of its row's name and path
 'class_icon': ('int', 'void *, int'),  # Artists, Composers and Genres rows' img_icon (CLASS_ICON)
 'song_art_stock': ('int', 'void *, unsigned'),
 'np_info': ('int', 'void *'),  # Now Playing's info page labels (ringnav_np_info)
 'toolsGpioSetValue': ('int', 'const char *, int'),  # Playback's USB Mode and Output rows (navigation.c usb_click, out_click)
 'mclSetGainMode': ('int', 'int, int'), 'mclGetGainMode': ('int', 'void'), 'mclSetLineOut': ('int', 'int'),
 'toolsMd5String': ('int', 'const char *, char *, int'), 'add_albumcover_task': ('int', 'int, int'), 'check_albumcover_flag': ('int', 'int, int'),  # stock's small covers' names (navigation.c ringnav_badge)
 'view_create': ('void *', 'void *, int, int, int, int'),  # np_more.c's box
 'disable_fb': ('int', 'void'),  # FBIOBLANK powerdown (lockscreen_dark)
 'saver_unlock': ('int', 'void *, void *'),  # the lock window's slide handler: its window as ctx (lockscreen.c ls_open)
 'ab_x': ('int', 'int'),  # an A-B marker's x for a point (ringnav_ab_x)
 'getFormatString': ('int', 'const char *, char *, int'),  # a string's label in the language: key, out, size
 # Lyrics and cover search (onlinematch.c): demo's cJSON, a node's valuestring at +16
 'cJSON_Parse': ('void *', 'const char *'), 'cJSON_Delete': ('void', 'void *'),
 'cJSON_GetArraySize': ('int', 'void *'), 'cJSON_GetArrayItem': ('void *', 'void *, int'),
 'cJSON_GetObjectItem': ('void *', 'void *, const char *'),
 'online_getkeyword_info': ('void', 'char *'),  # stock's lyric keywords (0x600 bytes), copied under its lock
 # the cover match's candidate URLs (onlinematching_page shows each), under the same lock
 'online_addcoverlist': ('void', 'const char *'), 'online_getsize_coverlist': ('int', 'void'),
 # Tidal's list replies (tidal.c tidal_pages): /tmp/tidal_<thread> parsed into stTidalTracks
 'parseTidalPlaylistDetailJson': ('int', 'const char *'), 'parseTidalAlbumDetailJson': ('int', 'const char *'),
 'parseTidalColTracksJson': ('int', 'const char *'),
 # A card app's library update (addon_library.c): stock's Import Playlists, and its folder listing
 'importPlayList': ('int', 'void'), 'toolsGetDirectoryM3u8': ('int', 'const char *, void *'),
 'mclSetSeek': ('int', 'int'),  # the player's seek in file seconds; it plays on from there, or on Play once paused
 # Smart Wi-Fi (smart_wifi.c smart_poll): stock's Wi-Fi switch, a toggle of g_wififlag (its callers pass 1,
 # the background connect), the link and the queue's type
 'wifi_switch': ('int', 'int'),
 'dmrStopService': ('int', 'void'),  # dlna.c: on a worker, after a disconnect
 'networkGetConnectStatus': ('int', 'void'),  # 0 no link (networkStop), above 0 connected
 'mclGetPlayType': ('int', 'void'),  # the queue's type: 2, 3, 0xf1 and 0xf2 stream (on_wm_timer_networkstatus)
}
# Local stock routines in the SHA-256-pinned V1.39 executable.
PRIVATE_FUNCTIONS = {
    "png_thumb": HOOKS['png_thumb'][0],  # stock's PNG and JPEG thumbnailers (coverflow.c embedded_big)
    "jpeg_thumb": HOOKS['jpeg_thumb'][0],
    "playlist_delete_click": 0x4b6438,
    'keylock_rows': HOOKS['keylock_rows'][0],
    'timezone_row': HOOKS['timezone_row'][0],
    'datetime_rows': HOOKS['datetime_rows'][0],
    'quick_lock': HOOKS['quick_lock'][0],
    "playlist_rebuild": HOOKS['playlist_rebuild'][0],  # picker init and re-entry rebuild all rows
    "stock_search": 0x538bf4,
    "stock_search_history": 0x49edd8,
    "slide_menu_item_width": 0x609e80,
    "slide_menu_on_scroll_done": 0x60a494,
    "mcl_preload": HOOKS['mcl_preload'][0],
    "mcl_open_preload": HOOKS['mcl_open_preload'][0],
    "btmenu_rows": HOOKS['btmenu_rows'][0],  # systemset_bluetooth_page's list: rows, paired, found
    "btdev_click": 0x4c4514,  # a device row's click there (its button as ctx): stock's link, unlink and unpair
    "wifimenu_rows_build": HOOKS['wifimenu_rows_build'][0],
    "wifi_net_click": 0x4d6968,  # a network row's click there (its button as ctx)
    "mcl_shuffle_pick": 0x5be2d0,
    "album_row": 0x50a944,  # getAllAlbum's sqlite3_exec callback: id, album, songer, fileurl to a record
    "db_song_row_callback": 0x509ed8,  # select * rows' sqlite3_exec callback: a song record from each songtable row
    "folder_refresh": 0x5359fc,  # folder_page's navbar and table from p_deque_showlist (its init, back)
    # album_page's btn_albumswitch click (its window as ctx): flips album_modetype, saves PLAYSET ALBUMTYPE, forgets the
    # table's kept focus and scroll, rebuilds it at the other row height and clamps the scroll
    "album_covermode": 0x4a49d4,
    "class_icon": 0x4b23d8,  # a category row's picture: the head for Artists, a genre icon, else .downpic
    "screensaver_rows": HOOKS['screensaver_rows'][0],  # the Lock screen page's rows and picture grid
    "folder_click": HOOKS['folder_click'][0],  # folder_page's row click (folder_enter, then a file's queue)
    "saver_cover": HOOKS['saver_cover'][0],  # the lock window's img_playcover from the playing track
    "saver_unlock": 0x542788,  # the lock window's app_gesture slide (event 0x2004): ends its timer, window_close
    "song_art_stock": 0x4ab044,  # a Songs row's cover, by its button and entry (SONG_ART_CALL)
    "rotate_32": HOOKS['rotate_32'][0],  # a frame's 32-bit pixels turned to the panel's way (dither.c)
    "np_info": 0x53f798,  # Now Playing's info page labels, from the track (NP_INFO_CALL)
    "ab_x": 0x53f4f8,  # an A-B marker's x, on the boot set's np_bar_x and np_bar_w (AB_X_CALLS)
    "fwupdate_tf": 0x4c7fb4,  # systemset_fwupdate_page's row 0 click (0x4c85cc): stock's TF card update
    # Smart Wi-Fi's held stock actions (smart_wifi.c smart_hold)
    "specfolder_click": HOOKS['specfolder_click'][0],  # Scan Folders' row click
    "specfolder_scan": HOOKS['specfolder_scan'][0],  # ... and its Scan button's (btn_startscan)
}
GLOBALS = ['tidal_albuminfo_thread_run', 'tidal_collection_thread_run',  # 2: a Tidal list loaded
           'savestartbt', 'transposition', 'tidalfurlstart',  # a stream to start paused; 1 arms Now Playing's online tick (tidal.c app_start)
           'isFav_playing',  # Now Playing's heart on a 0xf1 track: 1 a favourite (tidal.c app_fav)
           'g_time_zone','g_playspeed_mode', 'g_time24h_flag', 'g_backlight_status', 'g_lockscreen_pageflag', 'g_testmode_flag',
           'g_keylock_flag', 'g_keylock_mode', 'albumcover_finishflag', 'g_screensaver_mode', 'g_output_way', 'g_standbyflag', 'g_savepower_mode',
           'g_bluetoothflag', 'bt_linkstatus', 'bt_backlinkstatus', 'g_btcoding', 'g_guideflag', 'g_poweroff_state', 'g_charge_state', 'g_lightness', 'g_usblink_status', 'bt__recv_pageflag',
           'g_power_longkey', 'g_ingore_bootkey_flag', 'g_equalizer_flag', 'g_navbar_status', 'g_playcover_type',
           'g_keytone_flag', 'g_folder_layer', 'g_otg_status', 'g_delete_flag', 'g_volume', 'g_maxvolume',
           'g_po_status', 'g_bal_status',  # 3.5 mm and 4.4 mm jacks: 1 plugged (check_headset_status)
           'g_usbvol_mode',  # USB DAC volume: 0 fixed, else the volume (config_usbvolmode, device_set_volume)
           'g_usbdac_chargeflag',  # USB mode's charge choice, which switch_charge_enable gets there
           'g_memory_play', 'g_carmode', 'g_carmode_state',  # In-Vehicle Mode (pod_click)
           'g_block_withoutphone_flag',  # Headphones Required (check_forbid_play_no_headset's switch)
           'g_backlighttime_mode',  # Screen Off Time's choice
           'g_bigcovermode', 'g_foldercover_flag',  # Enlarged Album Art (1 on) and Folder Album Cover (pod_click)
           'g_headset_output',  # the output config_outputchannel sets: 0, 1 the jacks, 2 Bluetooth
           'g_usbmode',  # USB mode: 1 Audio and DAC, else USB Storage (usbmode_page_init)
           'g_usbdet_value',  # 1 while a USB cable is in (USB mode's scan prompt outlives it)
           'g_last_otgid',  # 1 while check_otg_status powers a USB device (PE22 off, PC20's 5 V out on)
           # Smart Wi-Fi (smart_wifi.c smart_poll): the Wi-Fi switch's state and stock's own gates on
           # toggling it (wifi_initstatus 0, wifi_connectstatus not 1, connecting), Network service's
           # AirPlay and DLNA, SyncLink (2: over Wi-Fi) and its session, Wi-Fi transfer and a pending time sync
           'g_wififlag', 'wifi_initstatus', 'wifi_connectstatus', 'wifi_searchtime', 'g_airplayflag', 'g_dlnaflag',
           'g_synclinkflag', 'g_syncLink_status', 'g_wifitransport_flag', 'g_syncnettime_flag',
           # Now Playing's one-shots for its timer (ringnav_np_tick): a song change, a refresh, the cover thread's finish
           'g_autochange_flag', 'g_forcerefresh_flag', 'g_playcover_finishflag',
           'g_allselect_flag']  # a multi-select page's select-all picture: 1 with every row ticked (scan_folders.c)
# Audited stock browsing state, deque pointers, art locks, the status bar widget
# (system_bar_init stores it), the playing cover's track path and the playing track's tags as
# player_get_id3info parsed them; sizes are checked against the ELF.
CONTEXT_DATA = {'bt_showcoding': 4, 'g_memory_info': 3476, 'g_folder_path': 1024, 'g_class_type': 4,
                'g_local_classinfo_save': 912, 'g_artist_type': 4, 'album_modetype': 4, 'g_sort_flag': 4,
                'g_playlistsort_flag': 4,  # a playlist's Sort (PLAYLISTSORT): 0 by name, else Time added
                'p_deque_playlist': 4, 'p_deque_showlist': 4, 'tools_pdeq_directory': 4, 'mcl_pdeqplaylist': 4,
                'parse_cover_mutex': 24, 'g_playcover_mutex': 24, 'system_bar': 4, 'g_lastcover_url': 1024,
                'g_dacoff_time': 4, 'p_vector_select_record': 4,
                'g_repeatinfo': 16,  # A-B Repeat: its first byte 1 while on (sound_effects.c player_dark)
                'g_play_id3_info': 2716,
                # Artists' source (PLAYSET ARTISTTYPE, the artist page's switch: 1 album artist);
                # the battery level (0-100) and the charger's state (1, 2 charging), get_battery_capacity's
                'artist_type': 4, 'g_power_capacity': 4, 'g_power_chargestate': 4,
                'pdeq_albumcoverlist': 4, 'aclist_mutex': 24,
                'tidalStreamingLevelNow': 4,  # the quality the Tidal URL thread asked for
                # Download All (tidal.c tidal_poll) asks the thread for a song as get_tidal_trackurl does: the
                # Streaming quality it will ask at, the id it copies and the mutex it copies it under
                'tidalStreamingLevelNext': 4, 'tidalsongid': 1024, 'tidalmutex': 24,
                'stTidalTracks': 16,  # a Tidal track list: total, limit, offset, its deque
                'g_pressdown_y': 4,  # the touch's start, the window manager's pointer-down writes it
                'g_dropdown_menu_state': 4,  # Quick Settings: 1, 2 while it slides or follows a swipe, 3 open
                # the lock screen's picture (SYSSET SCREENSAVERPATH) and the picker's list
                'g_screensaver_picture': 256, 'p_deque_screensaverlist': 4,
                'wifi_showlist': 4, 'wifi_name': 256,  # the Wi-Fi page's networks; the one linked
                'bt_connectstatus': 4,  # a link thread runs (1), ended (2), checked (3)
                # the Bluetooth report's (headset.c bt_report): 1 the Q2 plays to the device, 2 the receiver
                # page's; the last A2DP event's state
                'bt_a2dp_direction': 4, 'a2dp_eventstate': 4,
                'bt_initstatus': 4}  # Bluetooth's start-up status: -102 is stock's "Bluetooth abnormal" (system.c reboot_record)
# Windows the payload creates at runtime (window_create), so no rootfs asset names them.
PAYLOAD_WINDOWS = {'foryou_page', 'foryou_list_page', 'foryou_artists_page', 'foryou_artist_page', 'playlistedit_page', 'chapters_page', 'coverflow_page', 'photos_page', 'books_page', 'games_page', 'mostplayed_page', 'shuffle_page', 'upnext_page', 'searchres_page','ratings_page', 'era_page', 'era_albums_page', 'rated_page', 'longsongs_page', 'spotify_page',
                   'spotbrowse_page', 'radio_page', 'radionp_page', 'streamconf_page', 'tidal_downloads', 'apps_page',
                   'addon_page', 'app_songs', 'qrcode_page', 'battery_page', 'core_page', 'core_pick', 'core_menu', 'startup_page',
                   'scanfolders_page'}
ICONS = [f'menu_{c}{s}.png' for c in ('coverflow', 'rockbox') for s in ('', 'down')]
# The stock EQ preset page and the images only it and the stock equalizer page show: the PEQ
# editor clears that page's widgets on init and never binds the preset button, so none can load.
STOCK_EQ = ['release/assets/default/raw/ui/playset/preseteq_page.bin'] + [
    f'release/assets/default/raw/images/xx/{n}.png' for n in
    ['eq_bg', 'eq_off', 'eq_sidebg', 'eqbox'] + [f'eq_{p}{s}' for p in
    ('blues', 'classical', 'custon', 'dance', 'jazz', 'metal', 'pop', 'rock', 'scene') for s in ('', '_select')]]
# Stock V1.39's Album Wall, spectrum and VU pages, and the images only they and the buttons that open them show.
# Q2 Pod offers none: tools/ipod.py takes their Home card and their two Now Playing buttons out of the assets, and
# only those widgets' click handlers name the pages (on_home_coverflow_onclick, and Now Playing's two in
# tools/stock_map.tsv, playing_page_vu_on_click and playing_page_spectrum_on_click), so nothing can load them.
STOCK_PAGES = [f'release/assets/default/raw/ui/{n}_page.bin' for n in ('coverflow', 'spectrum', 'vu')] + [
    f'release/assets/default/raw/images/xx/{n}.png' for n in
    ['default_album_coverflow', 'play_spectrum', 'play_spectrumdown', 'play_vu', 'play_vudown', 'spectrum_back', 'spectrum_bar',
     *(f'spectrum_point{i}' for i in range(12)), 'vu_back', 'vu_dot', 'vu_left', 'vu_right']]
# Superseded library versions (the unversioned and soname links already resolve to the newer ones)
# and on-device debugging tools; nothing in the rootfs names them.
OBSOLETE = ['usr/lib/libdbus-1.so.3.19.8', *(f'usr/lib/lib{n}-2.0.so.0.5400.3' for n in
            ('gio', 'glib', 'gmodule', 'gobject', 'gthread')),
            *(f'usr/bin/{n}' for n in ('strace', 'strace-log-merge', 'sqlite3', 'hcidump'))]

# Our own pictures of features that are gone (Q2 Core 1.9.2): no page, style or program names them
UNUSED_ART = {n + '.png' for n in (
    'default_album_home', 'list_delete', *(f'local_{n}' for n in ('games', 'shuffle', 'scrobble', 'longsongs')),
    *(f'{c}stream_{n}' for c in ('', 'classic_light_') for n in ('spotify', 'radio', 'app', 'config', 'airplay')),
    *(f'classic_light_{n}' for n in (
        'station', 'orb_wifi', 'shuffle_btn_84', 'shuffle_btn_30', 'rate_shadow', 'field', 'field_glass', 'drop_knob', 'cell_lit_60',
        'cell_lit_45', 'track_inset', 'vol_hi', 'vol_lo', 'sun_big', 'kb_back',
        *(f'fy_{n}' for n in ('compass', 'repeat', 'cal90', 'cal30', 'cal7', 'cal', 'gift', 'mix', 'heart', 'saved')),
        *(f'{n}_{c}' for n in ('heart_off', 'heart_on', 'drop_hint', 'drop_power', 'drop_search', 'drop_shuffle') for c in 'dl'),
        *(f'spk_{n}_{c}' for n in ('loud', 'quiet') for c in 'dlw'))))}

FLAGS = ['--target=mipsel-linux-gnu','-march=mips32r2','-mabi=32','-mfp64',
         '-mno-abicalls','-fno-pic','-G0','-ffreestanding','-fno-builtin',
         '-fno-stack-protector','-fno-unwind-tables','-fno-asynchronous-unwind-tables',
         '-Oz','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
         # Every payload unit and helper builds clean with these. Left out: -Wcast-align (P() on stock's structs),
         # -Wsign-conversion, -Wcomma, -Wmissing-prototypes (the hooks are entry points stock's code calls).
         '-Wshadow','-Wimplicit-int-conversion','-Wconditional-uninitialized','-Wmissing-variable-declarations',
         '-Wvla','-Wundef']
# q2ear's sources, built for the Q2's vector unit, against tools/ear_libc's declarations. The sums in ear_net.c are as
# they were taught: order and rounding are free there, and nowhere else.
EAR_VECTOR = ['-O3', '-march=mips32r5', '-mmsa', '-mstackrealign', '-I', ROOT/'tools/ear_libc']
EAR_FLAGS = {'ear': EAR_VECTOR, 'ear_net': [*EAR_VECTOR, '-ffast-math', '-Wno-everything'],
             'mp3_msa': [*EAR_VECTOR, '-fno-vectorize', '-fno-slp-vectorize']}
# navigation.c and the files split out of it (patch/navigation.h), each its own object, linked in this order.
NAVIGATION = ['wifi_chip.c', 'wifi_transfer.c', 'library_scan.c', 'scan_subfolder.c', 'navigation.c', 'dlna.c', 'theme_engine.c', 'playlists.c', 'classic_pages.c', 'home.c', 'np_bar.c', 'volume.c', 'system.c', 'bootanim.c', 'usb_charge.c', 'usb_page.c', 'dither.c', 'neo_glass.c', 'tags.c', 'library_lists.c', 'durations.c', 'script.c', 'coverflow_position.c', 'ratings.c', 'scan_folders.c', 'folder_delete.c', 'battery.c', 'np_lyrics.c', 'quick_settings.c', 'clock.c', 'btmeta.c', 'queue_menu.c', 'np_more.c', 'core_more.c', 'search.c', 'mix.c', 'analyze.c', 'autoplay.c', 'foryou.c', 'neo.c', 'neo_pages.c', 'folder_count.c', 'np_fade.c', 'pane_fade.c', 'glide.c', 'goodbye.c', 'rowpics.c', 'wifi_rows.c', 'sound_effects.c', 'playlist_repair.c', 'song_moves.c']

def compile_payload(out):  # pragma: no mutate block
    """Compile and link the payload."""
    from peq import compile_common
    extra = compile_common(out, out/'stock-demo')  # also writes the libc/libcstl imports navigation.c uses
    nav = [out/f'{name[:-2]}.o' for name in NAVIGATION]
    # Q2_BT_FAKE=1: an emulator-only build that lists two made-up Bluetooth devices (navigation.c BT_FAKE). Never ship it.
    fake = ['-DBT_FAKE'] if __import__('os').environ.get('Q2_BT_FAKE') else []
    # Q2_NP_FAKE=1: likewise, the emulator's Now Playing at the design's own times (neo.c NP_FAKE). Never ship it.
    fake += ['-DNP_FAKE'] if __import__('os').environ.get('Q2_NP_FAKE') else []
    # Q2_CABLE_FAKE=1: likewise, a cable always in, for Quick Settings' Analyze Songs card. Never ship it.
    fake += ['-DCABLE_FAKE'] if __import__('os').environ.get('Q2_CABLE_FAKE') else []
    for name, o in zip(NAVIGATION, nav):
        run('clang',*FLAGS,*fake,'-I',out,'-c',ROOT/'patch'/name,'-o',o)
    asm = ['.set noreorder', '.text']
    resume = {x: address for address, _, x in HOOKS.values() if x}
    for x, address in resume.items():
        asm += [f'.globl stock_{x}_trampoline', f'stock_{x}_trampoline:', f'lui $gp, {GP >> 16}',
                f'ori $gp, $gp, {GP & 65535}', f'j 0x{address + 12:x}', 'nop']
    (out/'trampoline.S').write_text('\n'.join(asm)+'\n')
    run('clang',*FLAGS,'-c',out/'trampoline.S','-o',out/'trampoline.o')
    run('ld.lld','-m','elf32ltsmip','--gc-sections','-T',ROOT/'patch/link.ld','-e','ringnav',
        *[f'--undefined={name}' for _, name, _ in HOOKS.values()], f'--undefined={GRADIENT_LEAF[2]}', '--undefined=ringnav_lrc_open',
        f'--undefined={WM_PAINT_LEAF[2]}', f'--undefined={QUEUE_LEAF[2]}', '--undefined=ringnav_audio_extension', '--undefined=start_mute', '--undefined=lockscreen_dark', '--undefined=start_sleep', '--undefined=turn_mute', '--undefined=turn_sleep', '--undefined=ringnav_genre_copy', '--undefined=ringnav_scan_refresh', '--undefined=ringnav_scan_subfolder', '--undefined=ringnav_lyric_save', '--undefined=ringnav_lyric_drop', '--undefined=ringnav_cover_copy','--undefined=ringnav_folder_rm','--undefined=ringnav_bootmode', '--undefined=lockscreen_access','--undefined=ringnav_ts_read',
        '--undefined=ringnav_baidu_poll', '--undefined=ringnav_tidal_poll',
        '--undefined=coverflow_player_cover', '--undefined=coverflow_grid_cover', '--undefined=coverflow_album_cover', '--undefined=coverflow_folder_cover', '--undefined=headset_bt_init',
        '--undefined=headset_status_register', '--undefined=headset_bt_autolink', '--undefined=headset_bt_ask', '--undefined=btmeta_refresh', *[f'--undefined={guard[2]}' for guard in PNG_GUARDS],
        *nav,out/'trampoline.o',*extra,'-o',out/'patch.elf')
    run('llvm-objcopy','-O','binary',out/'patch.elf',out/'patch.bin')
    return symbols(out/'patch.elf')

def check_layout(payload, ps):
    """The payload at BASE ends by SCRATCH, and its scratch state starts there and fills at most SCRATCH_MAX."""
    check(len(payload) <= SCRATCH-BASE, 'Payload overlaps its scratch page')
    check(ps['__scratch_start'] == SCRATCH, 'Scratch state moved')
    check(ps['__scratch_end'] <= SCRATCH + SCRATCH_MAX, 'Scratch state exceeds its 192 KB')

def patch_avrcp(out, daemon):
    """V1.39 Now Playing attributes and playback position subscriptions."""
    start, end = 0x3bf74, 0x3c260
    check(sha(daemon) == '75282531b4c8f7ad5bfaa41a50b5ed0ab0b4c0974136df13b456300f2a2da6ee',
          'Unexpected bluetoothd for GetItemAttributes')
    obj = out/'btitem.o'
    subprocess.check_call(['clang', *[f for f in FLAGS if f not in ('-mno-abicalls', '-G0', '-fno-pic')],
                           '-fPIC', '-mabicalls', '-mnan=2008', '-mabs=2008', '-c',
                           ROOT/'patch/btitem.c', ROOT/'patch/btposition.c'], cwd=out)
    check('.rel.text' not in run('readelf', '-rW', obj), 'btitem needs relocation')
    run('llvm-objcopy', '-O', 'binary', '--only-section=.text', obj, out/'btitem.bin')
    code = (out/'btitem.bin').read_bytes()
    check(0 < len(code) <= end - start, 'GetItemAttributes outgrew its handler')
    data = bytearray(daemon)
    data[start:start + len(code)] = code
    def jump(pc, dest, op=0x10000000):
        return op | (((dest - pc - 4) // 4) & 0xffff)
    # Debug logging uses a3, the incoming length. Save it in the free word
    # above the dispatcher's gp spill and restore it after the log call.
    struct.pack_into('<I', data, 0x3ec44, jump(0x3ec44, 0x3c298, 0x14400000))
    struct.pack_into('<I', data, 0x3ed30, jump(0x3ed30, 0x3c2a0))
    struct.pack_into('<4I', data, 0x3c298, jump(0x3c298, 0x3ece8), 0xafa7001c,
                     jump(0x3c2a0, 0x3ec4c), 0x8fa7001c)
    obj = out/'btposition.o'
    payload = bytearray()
    for name, start in [('disconnect', 0), ('subscribe', 0x100), ('tick', 0x500), ('change', 0x900)]:
        path = out/(name + '.bin')
        check('.rel.' + name not in run('readelf', '-rW', obj), name + ' needs relocation')
        run('llvm-objcopy', '-O', 'binary', '--only-section=.' + name, obj, path)
        code = path.read_bytes()
        check(0 < len(code) <= 1024 and len(payload) <= start, 'position hook size')
        payload.extend(bytes(start-len(payload)) + code)
    # In the unused tail of the replaced browsing handler call change(session, event)
    # before stock checks the event mask. Preserve the loop's gp and return address.
    dispatch = [
        0x27bdffe0, 0xafbf001c, 0xafbc0018,  # frame, ra, gp
        0x279924e0,                          # t9 = gp + 0x24e0 (change)
        0x02202025, 0x0320f809, 0x02c02825,  # jalr with s1, s6
        0x8fbc0018, 0x8fbf001c, 0x27bd0020,
        0x03e00008, 0x9622002e,              # displaced lhu v0,0x2e(s1)
    ]
    struct.pack_into('<12I', data, 0x3c260, *dispatch)
    # V1.39 relocates the handler table entry. Both frees use the same
    # destructor at gp (0x13e420) + 0x1be0, the start of the new LOAD.
    for offset, old, new in [
            (0x11f6dc, 0x38c14, 0x140100),
            (0x3d0bc, 0x24040044, 0x24040058),  # g_malloc0, 20 extra bytes
            (0x3d260, 0x8f9995b0, 0x27991be0),  # disconnect: addiu t9,gp,0x1be0
            (0x39c38, 0x8f8595b0, 0x27851be0),  # adapter: addiu a1,gp,0x1be0 for g_slist_free_full
            (0x3e930, 0x8e110000, jump(0x3e930, 0x3c260, 0x04110000)),
            (0x3e934, 0x9622002e, 0x8e110000),  # move lw s1 into delay slot
            (0x3d474, 0x34440106, 0x34440126),  # capability masks
            (0x3d488, 0x34422106, 0x34422126)]:
        check(struct.unpack_from('<I', data, offset)[0] == old, 'position hook mismatch')
        struct.pack_into('<I', data, offset, new)
    append_payload(data, payload, 0x140000, len(payload), 'AVRCP position')
    struct.pack_into('<I', data, segments(data)[-1][0] + 24, 5)
    return bytes(data)

def compile_helper(out, cat, src, name, rels, logs=False, more={}):
    """Link patch/{src}.c and start.c as name against the stock rootfs's libraries rels; more: further sources, each
    source's own flags ({name: flags}, src's own too)."""
    libs = []
    for rel in rels:
        libs.append(out/rel.rsplit('/', 1)[-1])
        libs[-1].write_bytes(cat(rel))
    objs = [out/f'{name}-{s}.o' for s in dict.fromkeys((src, *more, 'start'))]
    for o in objs:
        run('clang', *[f for f in FLAGS if f not in ('-mno-abicalls', '-G0')], '-mnan=2008', '-mabs=2008',
            '-mabicalls', f'-DQ2CORE_LOGS={int(logs)}', *more.get(o.stem[len(name) + 1:], []), '-c',
            ROOT/'patch'/f'{o.stem[len(name) + 1:]}.c', '-o', o)
    run('ld.lld', '-m', 'elf32ltsmip', '-e', '__start', '--dynamic-linker', '/lib/ld-linux-mipsn8.so.1',
        '--image-base=0x400000', '-z', 'noexecstack', '--gc-sections', '-s', '--hash-style=sysv', '--build-id=none',
        *objs, *libs, '-o', out/name)
    return (out/name).read_bytes()

def append_payload(image, payload, base, memsz, label):
    """Map payload at base through the image's final PT_NULL header, R/W/X: payloads keep static state."""
    segs = segments(image)
    nulls = [(o,p) for o,p in segs if p[0] == 0]
    check(len(nulls) == 1 and nulls[0][0] == segs[-1][0], f'{label}: no final PT_NULL slot')
    check(all(p[2]+p[5] < base for _,p in segs if p[0] == 1), f'{label}: payload mapping overlaps')
    off = (len(image)+65535)&~65535
    image.extend(bytes(off-len(image)))
    image.extend(payload)
    struct.pack_into('<8I',image,nulls[0][0],1,off,base,base,len(payload),memsz,7,65536)

TAG_C = 'usr/lib/libtag_c.so.2.0.1'
TAG_C_SHA = 'b00f06c20b33b1238d095fcbcd9e9e04594e715b44e8a9e1a0aa9e3962e8b2b1'

def patch_m4b_cover(raw):
    """Extend the pinned TagLib cover dispatcher with its existing MP4 extractor: tools/m4b_cover.S."""
    from ipod import branch
    check(sha(raw) == TAG_C_SHA, 'Unexpected TagLib cover library')
    image = bytearray(raw)
    base, site = 0x30000, 0x125ac
    payload = assemble('m4b_cover', base, f'-DBASE={base:#x}')[0]
    append_payload(image, payload, base, len(payload), 'TagLib cover')
    struct.pack_into('<I', image, segments(image)[-1][0] + 24, 5)  # immutable code/data
    check(struct.unpack_from('<I', raw, fileoff(raw, site))[0] == 0x1040004a,
          'Unexpected TagLib M4A cover branch')
    struct.pack_into('<I', image, fileoff(raw, site), branch(0x10000000, site, base))
    return bytes(image)

TAGLIB = 'usr/lib/libtag.so.2.0.1'
TAGLIB_SHA = 'bed4f26432393acfe8d11bb089e5c03f9532c872b26863a0e7547395a7fecb84'

def patch_id3_frames(raw):
    """TagLib's ID3v2 reader, three words. A zero-size frame is kept and the tag goes on past it (stock returned at
    the frame's size check, and again at its size-zero check). A v2.2 PIC converted to APIC keeps its payload size
    less 4, so its 10-byte v2.4 header plus that size is the 6-byte header plus payload on disk."""
    from ipod import patch_word
    check(sha(raw) == TAGLIB_SHA, 'Unexpected TagLib library')
    image = bytearray(raw)
    patch_word(image, 0x5d2a0, 0x0040b825, 0x24570001, 'ID3v2 frame: a zero-size frame is accepted')
    patch_word(image, 0x62d0c, 0x1040005c, 0, 'ID3v2 tag: a zero-size frame no longer ends the tag')
    # ponytail: a data-length frame of 4 bytes is read as empty (stock refuses it); a converted PIC under 4 bytes
    # wraps its size, and the cursor still lands on the next frame.
    # In AttachedPictureFrameV22's constructor (0x704cc): move $a1, $v0, frameSize() into the APIC's setFrameSize
    patch_word(image, 0x705d4, 0x00402825, 0x2445fffc, 'ID3v2 converted PIC: size less 4, its v2.2 header is 6 bytes')
    return bytes(image)

PTHRES = 'usr/lib/ts/pthres.so'

def patch_pthres(raw):
    """V1.39 tslib: keep the last point and press in each reader, so a screen tap can't release the wheel."""
    check(sha(raw) == 'ff1d42f0f25ce1b0ea17d4bad93c21f00a765e85e6877207b02837c9b6692055',
          'Unexpected tslib pressure filter')
    image = bytearray(raw)
    # mod_init: append y, x, down to the 24-byte instance. Reuse a1 (vars) to get
    # the operations table 24 bytes above it, freeing a slot to clear down.
    struct.pack_into('<I', image, 0x968, 0x24040024)  # malloc(36)
    struct.pack_into('<I', image, 0x9b4, 0xac400020)  # sw zero,32(v0)
    struct.pack_into('<I', image, 0x9c0, 0x24a30018)  # addiu v1,a1,24
    # read: base the three .bss accesses (0xbe0..0xbe8) on s4, the instance.
    for at, reg in ((0x86c, 21), (0x874, 23), (0x87c, 22)):
        struct.pack_into('<I', image, at, 0x26800000 | reg << 16 | ((24 - 0xbe0) & 0xffff))
    return bytes(image)

def assemble(src, base, *defines):
    """tools/{src}.S linked at base, with clang's defines (-DNAME=value): its bytes and symbols."""
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        run('clang', '--target=mipsel-linux-gnu', '-march=mips32r2', '-mno-abicalls', '-fno-pic',
            *defines, '-c', ROOT/f'tools/{src}.S', '-o', d/'s.o')
        run('ld.lld', '-m', 'elf32ltsmip', f'-Ttext={base:#x}', '-e', f'{base:#x}', d/'s.o', '-o', d/'s.elf')
        run('llvm-objcopy', '-O', 'binary', '-j', '.text', d/'s.elf', d/'s.bin')
        return (d/'s.bin').read_bytes(), symbols(d/'s.elf')

# Power for the radio chip's Wi-Fi side alone (docs/internals.md#wi-fi-chip-power). off: its SDIO function, then its slot,
# are unbound (MSC1, never the card's MSC2; patch_msc_remove makes that safe) and WL_DIS_N (PD01) goes low. on: the
# reverse, until wlan0 is there, with one more try. Bluetooth's line (PD20) stays as it is.
Q2WLAN = 'usr/bin/q2wlan'
Q2WLAN_SH = '''#!/bin/sh
# The Wi-Fi side of the radio chip: q2wlan off, q2wlan on (tools/build.py)
h=/sys/bus/platform/drivers/md_ingenic,sdhci
d=md_ingenic,sdhci.1
[ -d $h ] || exit 0 # Standby has the slots' driver out
i=0
until mkdir /tmp/q2-wlan.lock 2>/dev/null; do
	[ $i -lt 120 ] || break
	usleep 100000
	i=$((i+1))
done
trap 'rmdir /tmp/q2-wlan.lock 2>/dev/null' EXIT
cut() {
	for f in /sys/bus/sdio/drivers/*/mmc*:*:*; do
		[ -e $f ] && echo ${f##*/} > ${f%/*}/unbind
	done
	[ -e $h/$d ] && echo $d > $h/unbind
	/usr/bin/cmd_gpio set_func PD01 output0
}
case $1 in
off)
	[ -e $h/$d ] || exit 0
	pidof wifi_connect.sh wpa_supplicant udhcpc > /dev/null && exit 1
	read f 2>/dev/null < /sys/class/net/wlan0/flags || exit 1
	[ $(($f & 1)) = 0 ] || exit 1 # IFF_UP
	cut ;;
on)
	[ -e $h/$d ] && exit 0
	for t in 1 2; do
		/usr/bin/cmd_gpio set_func PD01 output1
		usleep 20000
		echo $d > $h/bind
		i=0
		while [ $i -lt 40 ]; do
			[ -e /sys/class/net/wlan0 ] && exit 0
			usleep 100000
			i=$((i+1))
		done
		cut
		usleep 100000
	done
	exit 1 ;;
esac
'''.encode()
WIFI_CONNECT = 'usr/bin/wifi_connect.sh'
# The chip's Wi-Fi side comes back first when q2wlan has it off, or is just switching it off (its lock: wlan0 is still
# there then, and q2wlan on waits for the lock). WLAN_WANT goes if Wi-Fi is switched off again meanwhile
# (patch/wifi_chip.c): stock's off has then already killed the supplicant, so none may start after it.
WLAN_WANT = '/tmp/q2-wlan.want'
WPA_HOOK = (b'\tifconfig $INTERFACE up\n\twpa_supplicant -Dnl80211 -i$INTERFACE -c$WPA_CONF -B\n', f'''\t[ -e /sys/class/net/$INTERFACE ] && [ ! -e /tmp/q2-wlan.lock ] || {{
\t\t: > {WLAN_WANT}
\t\t/usr/bin/q2wlan on
\t\t[ -e {WLAN_WANT} ] || exit 0
\t}}
\tifconfig $INTERFACE up
\twpa_supplicant -Dnl80211 -i$INTERFACE -c$WPA_CONF -B
'''.encode())
def wake_chip(raw):
    check(raw.count(WPA_HOOK[0]) == 1, 'Unexpected wifi_connect.sh')
    return raw.replace(*WPA_HOOK)
MSC = 'module_driver/soc_msc.ko'
AIC = 'module_driver/soc_aic.ko'

def patch_msc_remove(raw):
    """V1.39's SD and SDIO slots: one unbound leaves the driver's list before it is freed, so it can be bound again."""
    check(sha(raw) == 'f251ccd853ca737cfb36c23ddf787fe6209e9545ce2e7bfdd33f8fa8ece30faf',
          'Unexpected SD slot module')
    start, end = 0x280, 0x2e8  # up to the free_irq path, which stays
    code, syms = assemble('msc_remove', 0x10000)
    check(len(code) <= end-start, 'SD slot patch exceeds its slot')
    image = bytearray(raw)
    image[0x70+start:0x70+end] = code.ljust(end-start, b'\0')
    # .rel.text: remove's four gpio_free (368) pairs become the loop's one; the rest R_MIPS_NONE.
    at = start + syms['free_hi'] - 0x10000
    struct.pack_into('<4I', image, 0x88d8, at, 368<<8 | 5, at+4, 368<<8 | 6)
    image[0x88e8:0x8918] = bytes(0x30)
    return bytes(image)

def patch_aic_clocks(raw):
    """Balance the V1.39 AIC's gate and direction clocks, including failed opens."""
    check(sha(raw) == '97b141982aa39a0551aa0505cbf041ab4001d4a136bc3b5637ca11a1292d591c',
          'Unexpected AIC module')
    code, syms = assemble('aic_clocks', 0x10000)
    check(len(code) == 0x1504, 'Unexpected AIC clock patch size')
    image = bytearray(raw)
    # Keep shutdown's final clk_disable_unprepare, startup's epilogue and
    # clk_set_rate. The two callers of acquire share the same relocations.
    for start, end in ((0x540, 0x5a4), (0x1410, 0x1448), (0x1464, 0x14a8), (0x14c4, len(code))):
        image[0x70+start:0x70+end] = code[start:end]
    # .rel.text: keep aic_datas at 0x55c and the calls at 0x5a4 and 0x5b4.
    # Replace startup's pairs with R_MIPS_HI16/LO16, unused slots with R_MIPS_NONE.
    image[0x4f08:0x4f38] = bytes(0x30)
    image[0x55c0:0x55f8] = bytes(0x38)
    image[0x5608:0x5638] = bytes(0x30)
    for i, (label, symbol) in enumerate((('prepare', 146), ('enable', 192), ('undo', 196))):
        at = syms[label] - 0x10000
        struct.pack_into('<4I', image, 0x55c0+i*16, at, symbol<<8 | 5, at+4, symbol<<8 | 6)
    return bytes(image)

DAC_CODEC = 'module_driver/codec_cs43131.ko'

def patch_dac_filter(raw):
    """V1.39 only. Retain the module's layout, stock I2C helper and both callers of dac_set_filter. From Q2 Pod: the
    fifth filter (non-oversampling) is taken, a filter changes soft muted, and a shutdown forgets the master clock:
    patch_aic_clocks turns that clock off at the last close, and the chip's driver, still thinking it ran, wrote to a
    chip with no clock; no sound until a restart, after the jack or a Bluetooth device came or went."""
    check(sha(raw) == '43c95bb3f92e07f9461007b5de3b304fe3670025bbe6c2226d18864b3d3101f5',
          'Unexpected CS43131 module')
    image = bytearray(raw)
    # codec_cs43131_ioctl compares the unsigned filter number with 4. The fifth
    # entry (0x22) already exists in the driver's table at .rodata + 0x80.
    text, start = 0x70, 0x12ec
    struct.pack_into('<I', image, text+0x1b5c, 0x2c820005)  # sltiu v0,a0,5
    code, syms = assemble('dac_filter', 0x10000)
    check(len(code) <= 0x1400-start, 'DAC filter exceeds its slot')
    image[text+start:text+0x1400] = code.ljust(0x1400-start, b'\0')
    # Replace only this function's first 21 .rel.text entries. Four HI16/LO16
    # pairs, then R_MIPS_NONE. The unused last instruction at 0x1400 supplies
    # the LO16 paired with another function's HI16 at 0x18b0. Keep both.
    pairs = (('state', 0x12), ('delay', 0xc2), ('filters', 0x0a), ('writer', 3))
    for i, (label, symbol) in enumerate(pairs):
        at = start + syms[label] - 0x10000
        struct.pack_into('<4I', image, 0x6294+i*16, at, symbol<<8 | 5, at+4, symbol<<8 | 6)
    image[0x6294+len(pairs)*16:0x633c] = bytes((21-2*len(pairs))*8)
    # cs43131_shutdown (.text.unlikely+0x38) only logged. aic_shutdown
    # releases the clocks, so clear mclk_enable until the next hw_params.
    # lui v0,%hi(.bss); jr ra; sb zero,%lo(.bss+0x61)(v0)
    image[0x1f28:0x1f48] = struct.pack('<3I', 0x3c020000, 0x03e00008, 0xa0400061).ljust(32, b'\0')
    # .rel.text.unlikely: one HI16/LO16 pair against .bss and four R_MIPS_NONE.
    image[0x6a3c:0x6a6c] = struct.pack('<4I', 0x38, 0x1205, 0x40, 0x1206).ljust(48, b'\0')
    return bytes(image)

def bt_silence():
    """tools/bt_silence.S linked at BT_SILENCE: its bytes and symbols."""
    return assemble('bt_silence', BT_SILENCE, f'-DBUDGET={BT_SILENCE_SAMPLES}')

def patch_bluealsa(raw):
    """The source role alone, DROP's flush in the control thread, and silence through a skip. (AAC at 48 kHz only is
    stock's own since V1.39.)"""
    image = bytearray(raw)
    check(struct.unpack_from('<I', raw, fileoff(raw, BT_ROLES[0]))[0] == BT_ROLES[1], 'Bluetooth roles mismatch')
    struct.pack_into('<I', image, fileoff(raw, BT_ROLES[0]), BT_ROLES[2])
    # tools/bt_drop.S: DROP's flush in the control thread, and the rewind for each audited caller.
    for caller, _ in BT_PCM_CALLERS:
        check(struct.unpack_from('<I', raw, fileoff(raw, caller-8))[0] == 0x0c10516c,
              'Bluetooth PCM caller mismatch')
    callers = ';'.join(f'caller {caller:#x}' + (f', {offset:#x}' if offset is not None else '')
                       for caller, offset in BT_PCM_CALLERS)
    drop, dsym = assemble('bt_drop', BT_DROP_PAYLOAD, f'-DCALLERS={callers}')
    check(len(drop) <= BT_SILENCE - BT_DROP_PAYLOAD, 'Bluetooth DROP payload too long')
    code, sym = bt_silence()
    payload = drop.ljust(BT_SILENCE - BT_DROP_PAYLOAD, b'\0') + code
    append_payload(image, payload, BT_DROP_PAYLOAD, len(payload), 'bluealsa')
    struct.pack_into('<2I', image, fileoff(raw, BT_DROP), j(dsym['drop']), 0)
    # Never flush the new track's FIFO from this asynchronously handled signal.
    struct.pack_into('<2I', image, fileoff(raw, BT_DROP_HANDLER), j(dsym['reset']), 0)
    for address, old, op, target in BT_SILENCE_SITES:
        check(struct.unpack_from('<I', raw, fileoff(raw, address))[0] == old, 'Bluetooth silence site mismatch')
        new = {'j': j, 'jal': jal}[op](sym[target]) if op else target
        struct.pack_into('<I', image, fileoff(raw, address), new)
    return bytes(image)

STOCK_VERSION = 'V1.39'

def stock_header(context, ranges, themes, dev=0, repo=REPO, logs=False):
    """stock.h, which the payload's C includes: context maps each CONTEXT_DATA name to the C address of
    its data (demo's symbol on the Q2; test/fw/host.py's own array), ranges are the fonts' range macros
    (subset_font) and themes theme.builtins()'s."""
    from ipod import SETTINGS_ICONS
    from theme import theme_keys
    header = [f'#define RING_STEP {RING_STEP}', *ranges]
    header.append('#define TIMEZONE_NAMES {' + ','.join(json.dumps(zone) for _, zone in TIMEZONES) + '}')
    header.append('#define TIMEZONE_ORDER {' + ','.join(map(str, TIMEZONE_ORDER)) + '}')
    header.append('#define TIMEZONE_CITIES {' + ','.join(json.dumps(label.split(' ', 1)[1]) for label, _ in TIMEZONES) + '}')
    header += [f'#define {name} ((const unsigned char *){context[name]})' for name in CONTEXT_DATA]
    # iPod's image hook leaves the settings icons' category colours alone (navigation.c settings_icon).
    names = ''.join(n.removesuffix('.png') + '\\0' for n in SETTINGS_ICONS)
    header.append(f'#define SETTINGS_ICON_NAMES "{names}"')
    # About: the stock firmware's version on its own row, and this build's on the CFW. Version row.
    header += [f'#define STOCK_VERSION "{STOCK_VERSION}"', f'#define Q2POD_VERSION "{VERSION}{f" dev {dev}" if dev else f" beta {BETA}" if BETA else ""}"',
               f'#define Q2POD_TAG "{"" if dev else VERSION}"',  # netupdate.c: the release tag, none when --dev
               f'#define Q2POD_DEV {1 if dev else 0}',  # navigation.c stale_note
               f'#define Q2CORE_LOGS {int(logs)}',  # the card's Reports: headset.c, mix.c, system.c, coverflow.c
               f'#define Q2POD_REPO "{repo}"',  # netupdate.c: the repo whose latest release it fetches
               f'#define Q2POD_UA "Q2Pod/{VERSION} (https://github.com/DiamondBond/q2-pod)"']  # onlinematch.c, as MusicBrainz asks
    header.append(f'#define THEME_N {len(themes)}')  # theme_engine.c setting_counts[]
    header.append(f'#define THEME_KEYS {len(theme_keys(themes))}')  # navigation.c st.own[], themes.inc theme_keys[]
    from art import corner_table, qs_lit
    header.append(f'#define ROUND_COVER {corner_table()}')  # navigation.c paint_round_rows
    # neo.c: an sRGB byte's linear light, 0..65535, for the blur's contrast (WCAG)
    lin = lambda v: v / 12.92 if v <= .03928 else ((v + .055) / 1.055) ** 2.4
    header.append('#define NEO_LINEAR { ' + ','.join(str(round(lin(v / 255) * 65535)) for v in range(256)) + ' }')
    header.append(f'#define QS_LIT "{qs_lit()}"')  # quick_settings.c quick_page: Classic's buttons that are on
    return '\n'.join(header)+'\n'

def build(zip_path, out, logo, dev=False, repo=REPO, stock_flac=False, logs=False):  # pragma: no mutate block
    from flac import EXPERIMENTS
    flac_experiments = () if stock_flac else EXPERIMENTS
    check(dev or version_ok(VERSION, BETA), f'VERSION must be three single digits (x.y.z) and BETA 0-9: {VERSION}, {BETA}')
    version = TAG
    check(re.fullmatch(r'[A-Za-z0-9-]+/[A-Za-z0-9._-]+', repo), f'{repo}: not a GitHub owner/name')  # a C string
    out.mkdir(parents=True, exist_ok=True)
    check(not (out/'update.tar').exists(), 'Output already exists; use a fresh --out directory')
    if dev:
        dev = dev_build()
        version = dev_tag(dev)
    source = source_sha256()
    raw = zip_path.read_bytes()
    check(sha(raw) == ZIP_SHA, 'Unsupported ZIP: SHA-256 differs from audited original')
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        tarbytes = z.read('Q2 Firmware V1.39/update.tar')
    with tarfile.open(fileobj=io.BytesIO(tarbytes)) as t:
        meta = t.getmembers()
        check([m.name for m in meta] == ['firmware_v20.info','recovery-update',
              'recovery-update/xImage','recovery-update/rootfs.squashfs'], 'Unexpected package members')
        blobs = {m.name:need(t.extractfile(m), f'Unreadable {m.name}').read() for m in meta if m.isfile()}
    info = blobs['firmware_v20.info'].decode().splitlines()
    check(info[:2] == ['Shanling Q2', STOCK_VERSION], 'Wrong model/version')
    sq = out/'stock.squashfs'; sq.write_bytes(blobs['recovery-update/rootfs.squashfs'])
    def cat(path): return subprocess.check_output(['unsquashfs', '-cat', str(sq), path])
    raw_demo = cat('release/bin/demo')
    (out/'libc-2.28.so').write_bytes(cat('lib/libc-2.28.so'))
    # peq.h tls_untimed writes OpenSSL 1.1.1f's SSL_CTX->param (0x100) and its ->flags (0xc) itself,
    # as demo imports neither accessor: their first instructions must still read those fields.
    for lib, fn, at, word in (('libssl.so.1.1', 'SSL_CTX_get0_param', 4, 0x8c820100),         # lw v0, 0x100(a0)
                              ('libcrypto.so.1.1', 'X509_VERIFY_PARAM_set_flags', 0, 0x8c86000c)):  # lw a2, 0xc(a0)
        data = cat('usr/lib/'+lib); (out/lib).write_bytes(data)
        address = symbols(out/lib)[fn+'@@OPENSSL_1_1_0']  # its text LOAD maps file offset 0 at 0
        check(struct.unpack_from('<I', data, address + at)[0] == word, f'{lib}: {fn} layout changed')
    # Every allowlisted context must be a window name. The runtime name is the root "name"
    # property of the UI asset, not the asset path, so check the stock rootfs assets directly:
    # a prefix-trimmed typo cannot silently disable a screen this way.
    from ipod import (AUDIT, ARTIST_ALBUMS, SETTINGS_ICONS, inc, UI_ASSETS, patch_asset,
                      QUIET_ICONS, quiet_icon, imagemagick, patch_code, CLOSE_LOAD, DUMMY_LOAD, patch_style, patch_word, branch, settings_icon,
                      STATUS_ICONS, status_icon, row_icon, pane_icon, ART_PLACEHOLDERS, sized_art, PLAYING_STOCK, PLAYING_PAGE, playing_stock,
                      set_assets)
    contexts = re.findall(r'"([^"]+)"', (ROOT/'patch/contexts.inc').read_text())
    check(contexts, 'No navigation contexts audited')
    windows, chinese = set(), set()  # chinese: the UI assets english_ui rewrites
    ui_rels = []  # every stock screen, for tools/screens.py
    for line in run('unsquashfs', '-l', sq).splitlines():
        found = re.search(r'/raw/ui/(.+)\.bin$', line)
        if not found: continue
        rel = found.group(1)
        ui_rels.append(rel)
        data = cat('release/assets/default/raw/ui/'+rel+'.bin')
        if CJK.search(data.decode('utf-8', 'replace')) and 'release/assets/default/raw/ui/'+rel+'.bin' not in STOCK_EQ + STOCK_PAGES:
            chinese.add(rel + '.bin')  # the stock EQ pages go, and the pages not offered
        i = data.find(b'name\x00')
        name = data[i+5:data.find(b'\x00', i+5)].decode('utf-8', 'replace') if i >= 0 else ''
        windows.add(name or rel.split('/')[-1])
        # iPod pre-sizes the settings icons, so no UI asset may name one (only native settings code does).
        for icon in SETTINGS_ICONS:
            check(icon.removesuffix('.png').encode() + b'\0' not in data, f'{rel}: names settings icon {icon}')
    check(windows, 'No UI assets in the stock rootfs')
    # Q2 Core 1.4.4: no stock screen ships in Shanling's look unnoticed (tools/screens.py)
    from screens import audit as screens_audit
    problems, todo = screens_audit(ui_rels)
    check(not problems, 'Stock screens:\n  ' + '\n  '.join(problems))
    for t in todo:
        print(f'screens: still in Shanling\'s look: {t}')
    for name in contexts:
        check(name in windows | PAYLOAD_WINDOWS, f'Context {name} is not a window name in the stock rootfs')
    demo = out/'stock-demo'; demo.write_bytes(raw_demo)
    symbol_table = run('readelf', '-Ws', demo)
    syms = symbols(demo, symbol_table)
    syms.update(PRIVATE_FUNCTIONS)
    neo_faces, neo_ranges = neo_fonts()
    for name in GLOBALS:
        check(re.search(rf'\b1\s+OBJECT\s+GLOBAL\s+DEFAULT\s+\d+\s+{name}$',
                        symbol_table, re.M), f'{name}: byte global size mismatch')
    for name, size in CONTEXT_DATA.items():
        check(re.search(rf'\b{size}\s+OBJECT\s+GLOBAL\s+DEFAULT\s+\d+\s+{name}$',
                        symbol_table, re.M), f'{name}: context data size mismatch')
    from theme import builtins, emit, geometry_sets
    themes = builtins()
    (out/'stock.h').write_text(stock_header({name: f'0x{syms[name]:x}u' for name in CONTEXT_DATA},
                                            [neo_ranges], themes, dev, repo, logs))
    set_pages, redirects = {}, {}
    ui = 'release/assets/default/raw/ui/'
    for i, g in enumerate(geometry_sets(themes)[1:], 1):
        for path, data in set_assets(cat, g).items():
            folder, _, base = path.rpartition('/')
            like = f'{folder}/{base.removeprefix(g.name + "_")}'
            rel = like.removeprefix('release/assets/default/raw/ui/')
            set_pages[path] = (like, english_ui(rel, data) if rel in chinese else data)
            redirects[rel.removesuffix('.bin')] = redirects.get(rel.removesuffix('.bin'), 0) | 1 << i
    emit(themes, out, redirects)
    ps = compile_payload(out)
    payload = (out/'patch.bin').read_bytes()
    check_layout(payload, ps)
    patched = bytearray(raw_demo)
    patch_timezones(patched)
    def jump(off, name): patched[off:off+8] = struct.pack('<II', j(ps[name]), 0)
    for name, (address, replacement, _) in HOOKS.items():
        check(syms[name] == address, f'{name}: callback address mismatch')
        off = fileoff(patched, address)
        prolog = struct.unpack_from('<III', patched, off)
        check(prolog[0] >> 16 == 0x3c1c and prolog[1] >> 16 == 0x279c and
              prolog[2] == 0x0399e021, f'{name}: unexpected PIC prologue')
        low = prolog[1] & 65535
        gp = ((prolog[0] & 65535) << 16) + (low if low < 32768 else low - 65536) + address
        check(gp == GP, f'{name}: unexpected GOT base')
        jump(off, replacement)
    for name, address, replacement, words in (WM_PAINT_LEAF, GRADIENT_LEAF, QUEUE_LEAF):
        off = fileoff(patched, address)
        check(syms[name] == address and struct.unpack_from('<III', patched, off) == words, f'{name}: unexpected code')
        jump(off, replacement)
    # style_get_color's own bal style_get_gradient, returning to STYLE_COLOR_GRADIENT_RET, stays unmapped.
    ret = inc('STYLE_COLOR_GRADIENT_RET')
    check(struct.unpack_from('<I', patched, fileoff(patched, ret - 8))[0] == branch(0x04110000, ret - 8, GRADIENT_LEAF[1]),
          'style_get_color: unexpected gradient call')
    # ringnav_mode leaves advanced play on for player_initconfig's call, which returns to INITCONFIG_MODE_RET.
    ret = inc('INITCONFIG_MODE_RET')
    check(struct.unpack_from('<II', patched, fileoff(patched, ret - 12)) == (0x8f99b82c, 0x0320f809),  # 0x521b84: lw $t9, mclSetPlayMode's slot
          'player_initconfig: unexpected mclSetPlayMode call')
    patch_word(patched, 0x507c2c, 0x0411e93a, jal(ps['ringnav_bootmode']),
               'config_init preserves the saved queue when applying the boot play mode')
    patch_word(patched, 0x5087d0, 0x0320f809, jal(ps['lockscreen_access']),
               'startup accepts built-in wallpapers')
    patch_word(patched, 0x5091d0, 0x0320f809, jal(ps['lockscreen_access']),
               'wallpaper list accepts built-in wallpapers')
    from peq import patch_player
    raw_player = cat('usr/bin/hciplayer')
    audio = patch_player(raw_player, out/'peq', flac_experiments)
    bluealsa = patch_bluealsa(cat(BLUEALSA))
    (out/'bluealsa').write_bytes(bluealsa)
    (out/'watchdog').write_bytes(cat(WATCHDOG).replace(*WATCHDOG_SLEEP))
    for address, old, new in ARTIST_ALBUMS:
        patch_word(patched, address, old, new, 'artist detail opens on Albums')
    patch_word(patched, *SHUFFLE_CALL, jal(ps['ringnav_shuffle']),
               'shuffle honours Play next')
    patch_word(patched, *HOLD_RETURN, jal(ps['compact_now_playing']),
               'long Return destination after stock input gates')
    patch_word(patched, *KEY_ABORTED, 'A press the window changed under stays ended until its release')
    patch_word(patched, *KEY_EMITTED, 'A hold released inside its own dispatch leaves no mark')
    patch_word(patched, *STANDBY_WAKE, 'Standby resume stays dark')
    patch_word(patched, *NAV_SHOWN, "stock's navigation bar stays shown")
    patch_word(patched, *WHEEL_MODE, "stock's wheel stays in Volume Mode")
    patch_word(patched, *LANGUAGE_EN, 'every unit boots in English')
    patch_word(patched, *HOME_KEYUP, 'Home binds no key-up of its own')
    patch_word(patched, *NP_CENTRE, "Now Playing leaves Centre to stock's power-key handling")
    patch_word(patched, *SCAN_CENTRE, "Update Library's dialog leaves Centre to stock's power-key handling")
    patch_word(patched, *KEYLOCK_LIT, 'Buttons lock acts only with the screen off')
    for site in MORE_ARTIST_CLOSE:
        patch_word(patched, *site, "Artist info closes the artist and album pages it found")
    patch_word(patched, *MAINSCHEDULING_CALL, jal(ps['ringnav_mainscheduling']), 'player scheduling paced')
    patch_word(patched, *START_MUTE_CALL, jal(ps['start_mute']), 'natural start: no mute before the end')
    patch_word(patched, *LOCK_DARK_CALL, jal(ps['lockscreen_dark']), 'screen off: black under the next lock screen')
    patch_word(patched, *START_SLEEP_CALL, jal(ps['start_sleep']), 'natural start: no sleep before the end')
    patch_word(patched, *TURN_MUTE_CALL, jal(ps['turn_mute']), 'a song over another: one mute')
    patch_word(patched, *TURN_SLEEP_CALL, jal(ps['turn_sleep']), 'a song over another: no second wait')
    for address, old, new, fn in HOLD_KEYS:
        patch_word(patched, address, old, new or jal(ps[fn]), 'Play/Pause and Return hold time')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, 0x52177c))[0] == 0x8f99b77c,
          'player cover: expected toolsGetExternCover import')
    patch_word(patched, *PLAYER_COVER, jal(ps['coverflow_player_cover']), 'Now Playing art through ffmpeg')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, 0x5ccb30))[0] == 0x8f99fae0,
          "stock's database open: unexpected GOT load")
    patch_word(patched, *STOCK_DB_OPEN, jal(ps['stock_db_open']), "stock's database waits out a reader")
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, 0x523088))[0] == 0x8f99f6a4,
          'id3 path: expected strcpy import')
    patch_word(patched, *ID3_PATH, jal(ps['ringnav_id3_path']), "a CUE track's file tags")
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, 0x5411f4))[0] == 0x8f99c178,
          'lyric follow: expected scroll_view_scroll_to import')
    patch_word(patched, *LYRIC_FOLLOW, jal(ps['ringnav_lyric_follow']), 'lyric rows whole at the top')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, 0x5ff904))[0] == 0x8f99a860,
          'hscroll lull: expected widget_add_timer import')
    patch_word(patched, *HSCROLL_LULL, jal(ps['ringnav_hscroll_lull']), 'a scrolling label holds at its start')
    patch_word(patched, *HSCROLL_ONCE, 'a single pass holds its end')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, HSCROLL_GAP[0] - 4))[0] == 0x8f99aebc,
          'hscroll gap: expected widget_set_prop_int')
    patch_word(patched, *HSCROLL_GAP, 'a scrolling label ends its pass at its end')
    for address in ALBUM_LABELS:
        check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, address - 4))[0] == 0x8f99ac00,
              'album labels: expected set_hscroll_label_attribute')
        patch_word(patched, address, 0x0320f809, jal(ps['ringnav_album_label']), "Albums' artist line and grid titles stay still")
    for word in FOCUS_RESTORE:
        patch_word(patched, *word, "stock's focus stays off a reloaded page's rows")
    for word in HIDDEN_TOUCH:
        patch_word(patched, *word, 'nothing hidden takes a touch')
    patch_word(patched, *LYRIC_ROWS, jal(ps['ringnav_lyric_rows']), 'lyrics keep their place on a refresh')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, 0x5bfe04))[0] == 0x8f99f5cc,
          'lyric file: expected fopen import')
    patch_word(patched, *LYRIC_OPEN, jal(ps['ringnav_lrc_open']), 'lyric files read as tags are')
    for call, load, fn in GRID_COVER:
        check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, load))[0] == 0x8f99b778,
              'grid cover: expected toolsGetAlbumCover import')
        patch_word(patched, call, 0x0320f809, jal(ps[fn]), 'Ogg art in Albums and Folder view')
    for call, before, guard, ending, words in PNG_GUARDS:
        check(struct.unpack_from('<%dI' % len(before), raw_demo, fileoff(raw_demo, call + 4 - 4 * len(before))) == before
              and struct.unpack_from('<%dI' % len(words), raw_demo, fileoff(raw_demo, inc(ending))) == words,
              'PNG routine at %#x: unexpected _setjmp or ending' % call)
        patch_word(patched, call, 0x0320f809, jal(ps[guard]), 'Album art: a PNG libpng refuses ends its read')
    check(all(struct.unpack_from('<%dI' % len(words), raw_demo, fileoff(raw_demo, at)) == words for at, words in PNG_GRAY_WORDS),
          'toolsGrayPngConvRgbPng: unexpected frame or ending')
    patch_word(patched, *BT_CONNECT_START, jal(ps['ringnav_bt_connect_start']),
               'Bluetooth: Resume on connect')
    patch_word(patched, *BT_RECV_OFF, 'Bluetooth: no receiver mode')
    for site in BT_SERVICE:
        patch_word(patched, *site, 'Bluetooth: every audio device is one the Q2 plays to')
    for site in BT_RECV_FLAG:
        patch_word(patched, *site, "Bluetooth: the receiver page's flag is never set")
    patch_word(patched, *SCAN_DONE_SLEEP, "the scan's dialog closes without a 2 s sleep")
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, BT_INIT[0] - 4))[0] == 0x8f99f640,
          'Bluetooth init: expected btctl_create_daemon_thread import')
    patch_word(patched, *BT_INIT, jal(ps['headset_bt_init']), 'Bluetooth callbacks before control thread')
    patch_word(patched, *BT_PARAMS, 0, 'Bluetooth state initialized before control thread')
    check(struct.unpack_from('<III', raw_demo, fileoff(raw_demo, BT_STATUS[0] - 4)) ==
          (0x8f99fc40, 0x0320f809, 0x2484fb80), 'Bluetooth status: expected btctl_device_status_callback(0x4ffb80)')
    patch_word(patched, *BT_STATUS, jal(ps['headset_status_register']), 'Bluetooth: incoming link during a connect')
    patch_word(patched, *BT_AUTOLINK, jal(ps['headset_bt_autolink']), 'Bluetooth: auto-link keeps an incoming link')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, BT_TRACK[0] - 4))[0] == 0x8f99f9b0,
          'Bluetooth track: expected btctl_notify_track_changed')
    patch_word(patched, *BT_TRACK, jal(ps['btmeta_refresh']), 'Bluetooth: song info on the next UI pass')
    patch_word(patched, BT_ASK, branch(0x04110000, BT_ASK, syms['navigator_to_with_context']),
               jal(ps['headset_bt_ask']), 'Bluetooth: the pairing question closes with its device')
    patch_word(patched, *SCAN_REFRESH, jal(ps['ringnav_scan_refresh']), 'folder scan refreshes existing tags')
    # t9 is this function's own address, from 0x418($sp), formed 0x1fc before; the deque is in GOT page 0xa50000
    at = lambda va: struct.unpack_from('<I', raw_demo, fileoff(raw_demo, va))[0]
    check(struct.unpack_from('<III', raw_demo, fileoff(raw_demo, SCAN_SUBFOLDER[0] - 8)) == (0x8fb90418, 0x02602825, 0x0320f809) and
          at(SCAN_SUBFOLDER[0] + 4) == 0x8fa4041c and
          at(SCAN_SUBFOLDER[0] - 0x1fc) == 0x24420000 | 0x5e02e0 & 0xffff and  # toolsLoadAllFile
          at(SCAN_SUBFOLDER[0] + 8) == 0x8fbc0010 and at(SCAN_RELIST[0] + 4) == 0x02402025 and
          at(SCAN_RELIST[0] + 8) == 0x8fbc0010 and at(GP - 0x7f44) == 0xa50000,
          'toolsLoadAllFile: unexpected subfolder call or listing deque')
    patch_word(patched, *SCAN_SUBFOLDER, jal(ps['ringnav_scan_subfolder']), 'a subfolder is listed into its own deque')
    patch_word(patched, *SCAN_RELIST, 0, 'a folder is listed once by the scan')
    for site, delay in SCAN_SLEEPS:
        check(at(site + 4) == 0x24040000 | delay, f'toolsLoadAllFile: expected usleep({delay})')
        patch_word(patched, site, 0x0320f809, 0, 'skip the scan delay between entries')
    patch_word(patched, *TAG_TEXT, jal(ps['ringnav_gbk_tag']), 'tag text GBK only when it reads as GBK')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, GENRE_COPY[0] - 4))[0] == 0x8f99f6a4,
          'genre copy: expected strcpy import')
    patch_word(patched, *GENRE_COPY, jal(ps['ringnav_genre_copy']),
               'long genre tags stay inside the style field')
    for address in CUE_TEXT:
        patch_word(patched, address, branch(0x04110000, address, syms['toolsIconvConvert']),
                   jal(ps['ringnav_cue_text']), 'CUE text read as UTF-8, GBK or Windows-1252')
    patch_word(patched, DIALOG_CLOSE, branch(0x04110000, DIALOG_CLOSE, syms['idle_add']),
               jal(ps['ringnav_dialog_close']), "a modal dialog's close skips one already gone")
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, WINDOW_CLOSE[0] - 12))[0] == 0x8f99c7ac,
          'window close: expected the load of widget_is_window')
    patch_word(patched, *WINDOW_CLOSE, jal(ps['ringnav_window_held']), 'a window already gone is not closed again')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, SCAN_DIRS[0] + 4))[0] == 0x24a5e620,
          'library scan: expected the "." exclusion')
    patch_word(patched, *SCAN_DIRS, jal(ps['ringnav_scan_dir']), 'the library scan skips hidden folders')
    for address, old, new in DROP_CACHES:
        patch_word(patched, address, old, new, 'keep the page cache')
    for address, old, new in BT_INPUT:
        patch_word(patched, address, old, new, "a headset's keys are read once, by the headset worker")
    patch_word(patched, *HOST_UART, 'AT commands on a USB serial adapter are not read')
    for address, name in STREAM_POLL_CALLS:
        patch_word(patched, address, 0x0320f809, jal(ps[name]), 'stream threads park while idle')
    # DLNA: the monitor can still say connected after wlan0 has lost its address. On networkGetIPAddr's failure (v0 0)
    # skip the start and its running flag; the room is the 1 that dmrStartService itself returns. The disconnect's stop
    # goes to dlna.c, which has a worker do it.
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, 0x514d34))[0] == 0x8f99b020, 'DLNA: expected networkGetIPAddr')
    for address, old, new in ((0x514d48, 0x8f99ba9c, 0x1040002c), (0x514d4c, 0x0411f174, 0x8f99ba9c),
                              (0x514d50, 0x02002025, 0x0320f809), (0x514d54, 0x24020001, 0x02002025)):
        patch_word(patched, address, old, new, 'DLNA starts only with an address')
    patch_word(patched, 0x514dec, 0x0411f159, jal(ps['dlna_disconnect']), 'a DLNA disconnect waits for its receiver on a worker')
    for address in CARD_UMOUNTS:
        patch_word(patched, address, 0x0320f809, jal(ps['ringnav_card_umount']), "the card's unmount waits for it")
    patch_word(patched, 0x507e80, 0x2c440004, 0x2c440005, 'the fifth filter is restored at boot')
    for address, name in DARK_POLLS:
        patch_word(patched, address, 0x0320f809, jal(ps[name]), 'stock polls idle while dark')
    check(struct.unpack_from('<I', patched, fileoff(patched, LYRIC_SAVE_FMT[0]))[0] == LYRIC_SAVE_FMT[1],
          'Unexpected Download Cover & Lyrics save')
    patch_word(patched, LYRIC_SAVE_CALL, 0x0320f809, jal(ps['ringnav_lyric_save']), 'lyrics saved beside the song')
    check(struct.unpack_from('<I', patched, fileoff(patched, LYRIC_DROP_FMT[0]))[0] == LYRIC_DROP_FMT[1],
          'Unexpected Download Cover & Lyrics removal')
    patch_word(patched, LYRIC_DROP_CALL, 0x0320f809, jal(ps['ringnav_lyric_drop']), "no lyrics removes .downpic's copy")
    check(struct.unpack_from('<I', patched, fileoff(patched, COVER_PICK_FMT[0]))[0] == COVER_PICK_FMT[1],
          "Unexpected Now Playing's picked cover copy")
    patch_word(patched, COVER_PICK_CALL, 0x0320f809, jal(ps['ringnav_cover_copy']), "Now Playing copies a picked cover")
    check(struct.unpack_from('<I', patched, fileoff(patched, FOLDER_RM_FMT[0]))[0] == FOLDER_RM_FMT[1],
          'Unexpected folder delete')
    patch_word(patched, FOLDER_RM_CALL, 0x0320f809, jal(ps['ringnav_folder_rm']), "a folder's delete quotes its path")
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, SONG_UNKNOWN_CALL-8))[0] == 0x8f99a92c,
          "song bind: expected getFormatString import")  # lw t9, -0x56f8(gp)
    patch_word(patched, SONG_UNKNOWN_CALL, 0x0320f809, jal(ps['ringnav_song_unknown']), "a song row's empty artist")
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, TABLE_LOAD_CALL-0x14))[0] == 0x8e9900e4,
          "table load: expected on_load_data's callback")  # lw t9, 0xe4(s4)
    patch_word(patched, TABLE_LOAD_CALL, 0x0320f809, jal(ps['ringnav_table_load']), "a bound table row's faces")
    for word in FOLDER_NAME:
        patch_word(patched, *word, 'folder names are literal text')
    # The GOT loads Q2 Pod writes (FOLDER_NAME's, and tools/ipod.py's two): no stock word beside one names its slot, and
    # V1.39 moved two of the three to other functions' slots. Each slot holds its function, or the build stops.
    for load, name in ((FOLDER_NAME[1][2], 'tk_strncpy'), (CLOSE_LOAD, 'navigator_close'), (DUMMY_LOAD, 'dummy_destroy')):
        check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, GP + ((load & 0xffff) ^ 0x8000) - 0x8000))[0] == syms[name],
              f"{name}: the GOT load written for it names another slot")
    patch_word(patched, SONG_ART_CALL, branch(0x04110000, SONG_ART_CALL, PRIVATE_FUNCTIONS['song_art_stock']),
               jal(ps['ringnav_song_art']), "a Songs row's cover, decoded once")
    patch_word(patched, NP_INFO_CALL, branch(0x04110000, NP_INFO_CALL, PRIVATE_FUNCTIONS['np_info']),
               jal(ps['ringnav_np_info']), "Now Playing's info lines")
    patch_word(patched, NP_TICK, branch(0x04110000, NP_TICK, 0x540a28), jal(ps['ringnav_np_tick']),
               "Now Playing's timer, resting in the dark")
    for site in AB_X_CALLS:
        patch_word(patched, site, branch(0x04110000, site, PRIVATE_FUNCTIONS['ab_x']),
                   jal(ps['ringnav_ab_x']), "A-B markers on Classic's fitted bar")
    for address, old, new in LDAC_HQ:
        patch_word(patched, address, old, new, 'LDAC HQ sends 990 kbps')
    patch_word(patched, WHEEL_TS_READ[0], WHEEL_TS_READ[1], jal(ps['ringnav_ts_read']), 'wheel ticks')
    check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, GP - 0x7f44))[0] == 0xa50000 and
          all(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, a))[0] == w for a, w in NET_TYPE_READS),
          'networkStart/networkStop: unexpected network type gate')
    for address in AUDIO_EXTENSION_CALLS:
        check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, address-8))[0] == 0x8f99fa38,
              'audio extension: expected strstr import')
        patch_word(patched, address, 0x0320f809, jal(ps['ringnav_audio_extension']),
                   'recognize M4B alongside existing audio extensions')
    for address in SORT_TRIMS:
        patch_word(patched, address, branch(0x04110000, address, syms['toolsTrimLeft']),
                   jal(ps['ringnav_sort_key']), 'sort without a leading article')
    for address, name in ALBUM_ART:
        patch_word(patched, address, 0x0320f809, jal(ps[name]), 'same-named albums apart in art')
    for row in ALBUM_ART_ROW:
        patch_word(patched, *row, 'same-named albums apart in art')
    for address, load in COVER_PUSH:
        check(struct.unpack_from('<I', raw_demo, fileoff(raw_demo, load))[0] == 0x8f99f81c,
              'cover push: expected _deque_push_back import')  # lw t9, -0x8cc(gp)
        patch_word(patched, address, 0x0320f809, jal(ps['ringnav_cover_push']), "a cover task's name and path freed once copied")
    patch_word(patched, CLASS_ICON, branch(0x04110000, CLASS_ICON, syms['class_icon']),
               jal(ps['ringnav_class_icon']), 'Artists rows without the head picture')
    for word in COVER_PAUSE:
        patch_word(patched, *word, 'album grids never pause the cover worker')
    for word in ALBUM_ROW_BOUND:
        patch_word(patched, *word, "Albums' list binds no row past the showlist's end")
    for word in ARTIST_COVER_ROW:
        patch_word(patched, *word, "an artist's albums request the covers in view")
    # Local art completion: pass the worker's copied key, then validate the row under aclist_mutex.
    patch_word(patched, 0x4f8d5c, 0x8f99b76c, 0x27a61688, 'cover completion key')
    patch_word(patched, 0x4f8d60, 0x0411ff44, jal(ps['ringnav_cover_done']),
               'discard stale cover completion')
    # The folder-cover path branched past the key (b 0x4f8d60); it enters at the key as the others do.
    patch_word(patched, 0x4f9d9c, 0x1000fbf0, 0x1000fbef, 'folder cover completion key')
    # Q2 Core 1.1: Recently Played keeps 150 songs. addPlayRecord drops the oldest once
    # recentplay holds 100 (slti v0, v0, 100); Recently Added's query (RECENT_ADDED) shows 150 too.
    for at, old, new in QR_WHITE: patch_word(patched, at, old, new, "the serial's QR in white")
    patch_word(patched, 0x50f4ec, 0x28420064, 0x28420096, 'Recently Played keeps 150')
    # Pin added private entry points as well as every replaced instruction, and the stock bitmap,
    # canvas and slide_menu entries Coverflow's depth renderer calls (docs/internals.md#coverflow-depth).
    for name, original in AUDIT['private_prologues'].items():
        off = fileoff(raw_demo, syms[name])
        check(raw_demo[off:off+12].hex() == original, f'{name}: unexpected stock entry')
    for address, original in AUDIT['event_abi_words'].items():
        off = fileoff(raw_demo, int(address, 16))
        check(raw_demo[off:off+4].hex() == original, f'{address}: unexpected event ABI instruction')
    code_changes = patch_code(patched, ps)
    # Single shared version literal: the updater refuses an equal firmware_v20.info version (update_firmware
    # 0x5065f4, check_otginfo 0x506b1c), so it carries the build tag and stock V1.39 can be flashed back.
    # About's FW. Version row reads it too (0x4c1220); ringnav_about shows STOCK_VERSION there instead.
    check(patched.count(b'V1.39\0') == 1, 'Version literal is not unique')
    patched = patched.replace(b'V1.39\0', version.encode()+b'\0')
    patched = patched.replace(*RTC_WRITE)
    check(patched.count(RTC_READ[0]) == 1, 'Unexpected RTC read command')
    patched = patched.replace(*RTC_READ)
    check(patched.count(WIFI_LPS[0]) == 1, 'Unexpected Wi-Fi power save command')
    patched = patched.replace(*WIFI_LPS)
    RECENT_ADDED = (b'ORDER BY time_create desc limit 100;\0', b'ORDER BY time_create desc limit 150;\0')
    check(patched.count(RECENT_ADDED[0]) == 1, 'Unexpected Recently Added query')
    patched = patched.replace(*RECENT_ADDED)
    check(re.search(r'\.pdr +PROGBITS +0+ +0*%x +0*%x ' % PDR, run('readelf', '-SW', demo)) and
          all(p[1]+p[4] <= PDR[0] for _,p in segments(patched) if p[0] == 1), '.pdr: not the audited section')
    patched[PDR[0]:PDR[0]+PDR[1]] = bytes(PDR[1])
    append_payload(patched, payload, BASE, ps['__scratch_end']-BASE, 'demo')
    (out/'demo').write_bytes(patched)
    # Pseudo-file round trip preserves every original inode's metadata and hardlinks.
    pseudo = out/'root.pseudo'
    run('unsquashfs','-pf',pseudo,sq)
    p = pseudo.read_bytes()
    # mksquashfs takes "/" from the source dir, not the pseudo file; carry stock values over.
    root = need(re.search(rb'^/ D (\d+) (\d+) (\d+) (\d+)$',p,re.M), 'Missing root pseudo inode')
    t,mode,uid,gid = (x.decode() for x in root.groups())
    rootargs = ['-root-time',t,'-root-mode',mode,'-root-uid',uid,'-root-gid',gid]
    # Paths are passed through a shell by mksquashfs F entries; quote them explicitly.
    def inode(p, path): return re.search(rb'^'+re.escape(path)+rb' R (\d+) (\d+) (\d+) (\d+) .+$',p,re.M)
    def swap_inode(p, path, src):
        line = need(inode(p, path), f'Missing {path.decode()} pseudo inode')
        return p[:line.start()]+path+b' F '+b' '.join(line.groups())+b' cat '+shlex.quote(str(src)).encode()+p[line.end():]
    s90play = cat(S90PLAY)
    check(s90play.count(BOOT_HOOK[0]) == 1 and s90play.count(REMOTE_HOOK[0]) == 1, 'Unexpected S90play')
    s90play = s90play.replace(*BOOT_HOOK)
    check(s90play.count(CARD_LOGS[0]) == 1, 'Unexpected crash log path')
    if logs: s90play = s90play.replace(*CARD_LOGS)
    check(s90play.count(LOG_HOOK[0]) == 1, 'Unexpected demo loop')
    check(s90play.count(WHEEL_LOG_HOOK[0]) == 1, 'Unexpected card path')
    (out/'S90play').write_bytes(s90play.replace(*REMOTE_HOOK).replace(*LOG_HOOK).replace(*WHEEL_LOG_HOOK) if dev else s90play)
    (out/'config.ini').write_bytes(default_config(cat(DEFAULT_CONFIG)))
    s11logo = cat(S11LOGO)
    check(s11logo.count(LOGO_HOOK[0]) == 1 and s11logo.count(ANIM_HOOK[0]) == 1, 'Unexpected S11logo_display_shell')
    (out/'S11logo').write_bytes(s11logo.replace(*LOGO_HOOK).replace(*ANIM_HOOK))
    bluealsa2 = cat(BLUEALSA2)
    check(bluealsa2.count(BT_KEEPALIVE[0]) == 1, 'Unexpected bluealsa2')
    (out/'bluealsa2').write_bytes(bluealsa2.replace(*BT_KEEPALIVE))
    bluetoothd = cat(BLUETOOTHD)
    check(bluetoothd.count(BT_GRACE[0]) == 1, 'Unexpected bluetoothd')
    (out/'bluetoothd').write_bytes(patch_avrcp(out, bluetoothd).replace(*BT_GRACE))  # the car's song and length (btitem.c), its clock (btposition.c)
    logo_data = logo.read_bytes()
    check(jpeg_size(logo_data) == (320, 375), 'Logo must be 320x375 like the stock splash')
    # Package exactly the validated bytes, even if the input is edited during compression.
    logo = out/'logo.jpg'
    logo.write_bytes(logo_data)
    # Light Mode's splash: the default logo inverted. A custom --logo has no twin, so it shows either way.
    light = logo_data == (ROOT/'assets/boot-logo.jpg').read_bytes() and (ROOT/'assets/boot-logo-light.jpg').read_bytes()
    check(not light or jpeg_size(light) == (320, 375), 'Light logo must be 320x375 like the stock splash')
    for path, src in ((b'release/bin/demo', out/'demo'), (b'usr/bin/hciplayer', out/'peq/hciplayer'),
                      (BLUEALSA.encode(), out/'bluealsa'), (WATCHDOG.encode(), out/'watchdog'),
                      (S90PLAY.encode(), out/'S90play'), (S11LOGO.encode(), out/'S11logo'),
                      (BLUEALSA2.encode(), out/'bluealsa2'), (BLUETOOTHD.encode(), out/'bluetoothd'), (DEFAULT_CONFIG.encode(), out/'config.ini'),
                      (LOGO.encode(), logo)):
        p = swap_inode(p, path, src)
    # New inodes, each with its stock image's metadata: Home's Coverflow and Shortcut card icons (menu_music's,
    # in their own colours like stock's cards), the Local Music and Spotify rows' icons, drawn in assets/icons/ (stock's
    # 52px style) or else a copy of the stock image named (not the copies iPod pre-sizes for Settings), and q2video.
    xx = 'release/assets/default/raw/images/xx/'
    icons = {n: ('menu_musicdown.png' if n.endswith('down.png') else 'menu_music.png',
                 (ROOT/'assets/icons'/n).read_bytes()) for n in ICONS}
    drawn = ('podcasts', 'audiobooks', 'books', 'videos')
    icons.update({f'local_{n}.png': (like, (ROOT/'assets/icons'/f'local_{n}.png').read_bytes() if n in drawn
                                     else cat(xx+like)) for n, like in dict(
        shuffle='playset_playmode.png', scrobble='wifiset_wifi.png', podcasts='netservice_dlna.png',
        audiobooks='playset_foldercover.png', photos='playset_covermode.png', books='system_language.png',
        videos='system_display.png', longsongs='system_time.png', era='local_genre.png').items()})
    icons['local_games.png'] = ('system_language.png', (ROOT/'assets/icons/local_games.png').read_bytes())
    # Minimal's selected Wi-Fi and Bluetooth rows draw this grey copy over stock's white delete mark
    icons['list_delete.png'] = ('navbar_delete.png', cat(xx+'navbar_delete.png'))
    # Q2 Core 1.7.0: Files' folder rows show the blue folder (list_folder.svg) over stock's grey tile. The picture is
    # drawn at its final size, 38 px wide in the row's 52, so the Q2 shrinks nothing. Home's Files icon is its own.
    icons['list_folder.png'] = ('list_tidal.png', (ROOT/'assets/icons/list_folder.png').read_bytes())
    # Q2 Core 1.4.4: Sound's High Gain is a plain switch like every other, not stock's with H or L
    # on it (found by the traced walk: the picture files the firmware opens)
    icons['gain_high.png'] = ('switch_on.png', cat(xx+'switch_on.png'))
    icons['gain_low.png'] = ('switch_off.png', cat(xx+'switch_off.png'))
    # Q2 Core 1.6.2: For You's and Recap's row tiles, glossy and each in a colour
    # of its own (assets/icons/make_foryou.py). Named classic_light_ so the loader leaves their colours alone; the
    # lit row shows the same tile. (1.6.0's flat accent tiles, foryou_*.png, are no longer packed.)
    for n in ('mix', 'repeat', 'heart', 'compass', 'gift', 'cal', 'cal7', 'cal30', 'cal90', 'saved'):
        icons[f'classic_light_fy_{n}.png'] = ('list_tidal.png', (ROOT/'assets/icons'/f'classic_light_fy_{n}.png').read_bytes())
    for n in ('spotify', 'radio', 'app', 'config'):  # Streaming's Spotify, Internet Radio, card app and Configuration rows
        icons[f'stream_{n}.png'] = ('list_tidal.png', (ROOT/'assets/icons'/f'stream_{n}.png').read_bytes())
    icons['stream_airplay.png'] = ('list_tidal.png', cat(xx+'netservice_airplay.png'))  # iPod resizes stock's
    art = (ROOT/'assets/neo/tile_292.png').read_bytes()  # no cover: the note tile, as the player's own pages draw
    # Streaming's rows draw them at SET_ICON; Home's placeholder at the art panel's 290px
    from theme import builtins as builtin_themes
    pane = max(t['pane_svc_px'] for t in builtin_themes())  # Home's pane on Streaming's list, 1:1 (coverflow.c pane_service)
    for n in ('spotify', 'radio', 'app', 'airplay', 'config'):
        like, data = icons[f'stream_{n}.png']
        icons[f'classic_light_stream_{n}.png'] = (like, pane_icon(data, pane))
        icons[f'stream_{n}.png'] = (like, row_icon(data, sharp=True))
    icons['classic_light_list_tidal.png'] = ('list_tidal.png', pane_icon(cat(xx+'list_tidal.png'), pane))
    icons['default_album_home.png'] = ('default_album_big.png', sized_art(art, 290))
    icons['default_album_flow.png'] = ('default_album_big.png', sized_art(art, 160))
    for n in UNUSED_ART: icons.pop(n, 0)
    pages = {ui+PLAYING_STOCK: (ui+'playing_page.bin', english_ui(PLAYING_PAGE, playing_stock(cat(ui+'playing_page.bin')))), **set_pages}
    added = []
    changed_assets = {}
    walls = sorted((ROOT/'assets/wallpapers').glob('*.jpg'))
    check('0-q2.jpg' in [f.name for f in walls], 'the Lock Screen has no first picture (lockscreen.c WALL_FIRST)')
    if walls:  # their folder first, with /usr/share's own metadata
        meta_dir = need(re.search(rb'^usr/share D (\S+) (\S+) (\S+) (\S+)\n', p, re.M), 'Missing stock /usr/share')
        p = p[:meta_dir.end()] + b'usr/share/q2walls D ' + b' '.join(meta_dir.groups()) + b'\n' + p[meta_dir.end():]
        added.append([b'usr/share/q2walls', b'D', *meta_dir.groups()])
    from art import images as theme_images
    drawn = {xx+n+'.png': (xx+'list_tidal.png', d) for t in builtin_themes() for n, d in theme_images(t).items() if n+'.png' not in UNUSED_ART}
    for path, (like, data) in {**{xx+n: (xx+l, d) for n, (l, d) in icons.items()}, **pages, **drawn,
                               Q2WLAN: ('etc/init.d/S20urandom', Q2WLAN_SH),
                               'etc/init.d/S12usbcharge': ('etc/init.d/S20urandom', (ROOT/'patch/usb_charge.sh').read_bytes()),
                               HELPER: (HELPER_LIKE, compile_helper(out, cat, 'video', 'q2video', HELPER_LIBS, logs)),
                               MPRIS: (HELPER_LIKE, compile_helper(out, cat, 'mpris', 'q2mpris', MPRIS_LIBS)),
                               EAR: (HELPER_LIKE, compile_helper(out, cat, 'ear', 'q2ear', EAR_LIBS, more=EAR_FLAGS)),
                               'usr/share/q2-ear.bin': ('etc/hosts', (ROOT/'assets/ear.bin').read_bytes()),
                               SCROBBLE_CA: ('etc/hosts', (ROOT/'assets/scrobble-ca.pem').read_bytes()),
                               # Real Surround Sound's room (patch/surround.c), its license and credit
                               **{'etc/' + n: ('etc/hosts', (ROOT/'assets/surround'/n).read_bytes())
                                  for n in ('surround-44100.wav', 'surround-48000.wav', 'surround-license.txt', 'surround-notice.txt')},
                               # the Lock Screen's own pictures (lockscreen.c WALL_DIR), 1.9.2
                               **{'usr/share/q2walls/' + f.name: ('etc/hosts', wallpaper(f)) for f in walls},
                               # Start Mix's genre families (tools/genres.py; mix.c GENRE_FILE), 1.4.6
                               'usr/share/q2-genres.bin': ('etc/hosts', (ROOT/'assets/genres.bin').read_bytes()),
                               **({LOGO_LIGHT: (xx+'list_tidal.png', light)} if light else {}),  # the swapped logo.jpg has no stock inode left
                               **{NEO_TTF.format(face): (FONT, data) for face, data in neo_faces.items()},
                               **{'release/assets/default/raw/fonts/' + n: ('etc/hosts', (ROOT/'assets/fonts'/n).read_bytes()) for n in FONT_NOTICES},
                               **({REMOTE: (HELPER_LIKE, compile_helper(out, cat, 'remote', 'q2remote', HELPER_LIBS[:1]))} if dev else {})}.items():
        stock = need(inode(p, like.encode()), f'Missing stock inode for {path}')
        name = path.rsplit('/', 1)[-1]
        if path not in (HELPER, REMOTE, MPRIS, EAR): (out/name).write_bytes(data)  # package the hashed bytes, as the logo
        if inode(p, path.encode()):  # stock has a file of that name (V1.39's own menu_coverflow*.png): ours takes its inode
            changed_assets[path] = dict(original_sha256=sha(cat(path)), sha256=sha(data))
            p = swap_inode(p, path.encode(), out/name)
            continue
        path = path.encode()
        entry = path+b' F '+b' '.join(stock.groups())+b' cat '+shlex.quote(str(out/name)).encode()+b'\n'
        at = p.index(b'# START OF DATA')  # definitions precede the embedded data
        p = p[:at]+entry+p[at:]
        added.append([path, b'R', *stock.groups()])
    removed = []
    for path in STOCK_EQ + STOCK_PAGES + OBSOLETE:
        line = need(re.search(rb'^'+re.escape(path.encode())+rb' R .+\n', p, re.M), f'Missing stock inode {path}')
        removed.append(line.group().split()[:6])
        p = p[:line.start()]+p[line.end():]
    from left_out import leave_out, blank_pdr
    p, gone = leave_out(p)
    removed += [l.split()[:6] for l in gone]
    p, blank = blank_pdr(p)
    print(f'left out {len(gone)} files and links; {blank} bytes of debugger tables blanked')
    for path, fix, name in ((TAG_C, patch_m4b_cover, 'libtag_c.so.2.0.1'), (AIC, patch_aic_clocks, 'soc_aic.ko'), (MSC, patch_msc_remove, 'soc_msc.ko'), (WIFI_CONNECT, wake_chip, 'wifi_connect.sh'), (DAC_CODEC, patch_dac_filter, 'codec_cs43131.ko'), (PTHRES, patch_pthres, 'pthres.so'), (TAGLIB, patch_id3_frames, 'libtag.so.2.0.1'), (FONT, lambda d: font_unnamed(font_letters(font_quotes(d))), 'default.ttf'),
                            *((p, lambda d, p=p: patch_web(p, d), p.rsplit('/', 1)[-1]) for p in WEB)):
        original = cat(path)
        data = fix(original)
        (out/name).write_bytes(data)
        p = swap_inode(p, path.encode(), out/name)
        changed_assets[path] = dict(original_sha256=sha(original), sha256=sha(data))
    # Wi-Fi transfer file manager (docs/internals.md#wi-fi-transfer): the stock CGIs are CGIC programs
    # that build shell commands from the request (mkdir "%s", rm -rf "%s", mv "%s" "%s") and pass the
    # path/filename straight to system(), so a name with $(...) or a backtick runs as root, and they
    # read paths outside the card. q2cgi replaces all five, doing each operation with argv (never a
    # shell command built from input) and validating every path stays under /mnt/mmc. One script over
    # every cgi-bin/*.cgi inode, so both /name and /cgi-bin/name.cgi resolve to it with no bypass.
    q2cgi = (ROOT/'assets/web/q2cgi').read_bytes()
    (out/'q2cgi').write_bytes(q2cgi)
    for n in ('create', 'delete', 'list', 'download', 'upload'):
        path = 'usr/share/web/cgi-bin/%s.cgi' % n
        changed_assets[path] = dict(original_sha256=sha(cat(path)), sha256=sha(q2cgi))
        p = swap_inode(p, path.encode(), out/'q2cgi')
    patched_ui = list(UI_ASSETS)
    check(chinese, 'No Chinese UI text found')
    assets = ['ui/'+rel for rel in patched_ui + sorted(chinese - set(patched_ui))] + ['strings/en_US.bin']
    assets += ['styles/'+rel for rel in AUDIT['styles']]
    # images changed in place, so each keeps its inode metadata: settings icons pre-sized to the rows'
    # SET_ICON and the art placeholders
    assets += ['images/'+name for name in SETTINGS_ICONS | QUIET_ICONS | STATUS_ICONS | ART_PLACEHOLDERS]
    for rel in assets:
        kind, name = rel.split('/', 1)
        path = 'release/assets/default/raw/' + ('images/xx/'+name if kind == 'images' else rel)
        original = cat(path)
        data = (relabel(original) if kind == 'strings' else
                patch_style(original, AUDIT['styles'][name]) if kind == 'styles' else
                ((ROOT/'assets/neo/tile_44.png').read_bytes() if name == 'default_album_small.png' else  # a row's, 1:1
                 sized_art(art, ART_PLACEHOLDERS[name]) if name in ART_PLACEHOLDERS else
                 status_icon(name, original) if name in STATUS_ICONS else quiet_icon(name, original) if name in QUIET_ICONS else settings_icon(name, original)) if kind == 'images' else
                patch_asset(name, original) if name in patched_ui else original)
        if kind == 'ui' and name in chinese:
            data = english_ui(name, data)
        if path == KB_T9:
            # Search's keyboard right under the bar and the field's strip (classic_pages.c
            # KB_TOP), its keys straight under its top: no candidates row (Chinese input's) between. Q2 Core is
            # Classic alone, so the shared asset may change. Same lengths.
            for old, new in KB_T9_LAYOUT:
                check(len(old) == len(new) and data.count(old) == 1, 'Unexpected kb_default_t9 layout')
                data = data.replace(old, new)
        target = out/rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        p = swap_inode(p, path.encode(), target)
        changed_assets[path] = dict(original_sha256=sha(original), sha256=sha(data))
    pseudo.write_bytes(p)
    (out/'empty').mkdir(exist_ok=True)
    newsq = out/'rootfs.squashfs'
    epoch = struct.unpack_from('<I',sq.read_bytes(),8)[0]
    run('mksquashfs',out/'empty',newsq,'-pf',pseudo,'-noappend','-comp','lzo',
        '-b','131072','-Xcompression-level','9','-tailends','-mkfs-time',epoch,*rootargs,'-processors','1','-no-progress')
    # All inodes, including demo and the logo, keep name/type/mtime/mode/uid/gid (sizes/offsets shift).
    def inodes(image):
        text = subprocess.check_output(['unsquashfs','-pf','-',str(image)]).split(b'\n# START OF DATA')[0]
        return sorted(l.split()[:6] for l in text.splitlines() if l and not l.startswith(b'#'))
    check(inodes(newsq) == sorted([i for i in inodes(sq) if i not in removed]+added),
          'Repacked rootfs metadata differs from stock')
    blobs['recovery-update/rootfs.squashfs'] = newsq.read_bytes()
    # Stock image proves this size fits; do not enlarge beyond its padded size.
    check(len(blobs['recovery-update/rootfs.squashfs']) <= sq.stat().st_size, 'Repacked rootfs exceeds stock size')
    blobs['firmware_v20.info'] = (f'Shanling Q2\n{version}\n'+''.join(
        hashlib.md5(blobs[n]).hexdigest()+'  '+n+'\n' for n in [
            'recovery-update/xImage','recovery-update/rootfs.squashfs'])).encode()
    with tarfile.open(out/'update.tar','w',format=tarfile.GNU_FORMAT) as t:
        for m in meta:
            data = blobs.get(m.name)
            if data is not None: m.size=len(data)
            t.addfile(m,io.BytesIO(data) if data is not None else None)
    manifest = dict(input_zip_sha256=ZIP_SHA, stock_demo_sha256=DEMO_SHA, source_sha256=source,
        demo_sha256=sha(patched), patch_sha256=sha(payload), update_sha256=sha((out/'update.tar').read_bytes()),
        rootfs_sha256=sha(newsq.read_bytes()), kernel_sha256=sha(blobs['recovery-update/xImage']),
        patch_bytes=len(payload), ring_step_pixels=RING_STEP,
        audio_extension_calls=[dict(address=hex(a), original='0x0320f809', replacement=hex(jal(ps['ringnav_audio_extension']))) for a in AUDIO_EXTENSION_CALLS],
        version=version, dev=dev, logs=logs, update_repo=repo, peq=audio, bluealsa_sha256=sha(bluealsa), q2video_sha256=sha((out/'q2video').read_bytes()), q2mpris_sha256=sha((out/'q2mpris').read_bytes()), **({'q2remote_sha256': sha((out/'q2remote').read_bytes())} if dev else {}), compact_code=code_changes, changed_assets=changed_assets, logo_sha256=sha(logo_data),
        patch_symbols={n:hex(v) for n,v in ps.items() if n.startswith('stock_')},
        tools={t:run(t,'--version').splitlines()[0] for t in ['clang','ld.lld','llvm-objcopy']} |
              {'imagemagick': imagemagick('-version', data=b'').decode().splitlines()[0]})
    (out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(json.dumps({k:manifest[k] for k in ['update_sha256','patch_bytes','version']},indent=2))

if __name__ == '__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('zip',type=pathlib.Path)
    ap.add_argument('--out',type=pathlib.Path,default=ROOT/'build')
    ap.add_argument('--logo',type=pathlib.Path,default=ROOT/'assets/boot-logo.jpg',
                    help='320x375 JPEG boot splash (default: assets/boot-logo.jpg)')
    ap.add_argument('--dev', action='store_true',
                    help='development build: tag from the next build number (V001i, V002i...); never a release input')
    ap.add_argument('--logs', action='store_true',
                    help="test build: write the diagnostic logs to the card's Reports folder; never a release")
    ap.add_argument('--stock-flac', action='store_true', help="stock FLAC decoder paths, not the fast paths")
    ap.add_argument('--update-repo', default=REPO, metavar='OWNER/NAME',
                    help="GitHub repo whose latest release Network Update fetches (default: %(default)s), for a fork's test builds")
    a=ap.parse_args()
    try:
        build(a.zip,a.out.resolve(),a.logo,a.dev,a.update_repo,a.stock_flac,a.logs)
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.CalledProcessError) as exc:
        ap.error(str(exc))
