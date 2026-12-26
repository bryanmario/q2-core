"""Every stock UI screen and what Q2 Core does with it, so that none of
Shanling's look shows through. build.py lists the stock rootfs's UI assets and stops the build when one
is not here, and when one is still 'todo' while STRICT is on: a stock screen in Shanling's own look
never ships by accident, and a new one (a stock rebase) has to be looked at first.

Statuses:
  classic      reachable, drawn in Classic (how: a classic-light_ copy, patch/ipod.json, an opener)
  own          replaced by a Q2 Core page; the stock one is never opened
  unreachable  nothing in Q2 Core opens it
  removed      build.py takes it out of the rootfs
  factory      Shanling's factory test mode: a service tool, left as it is
  todo         reachable and still shows Shanling's look somewhere

A Shanling picture inside a Classic screen is the pictures check's (tools/pictures.py, on traces
from the emulator), not this list's.

The on/off switch pills count as Classic: they are part of its design (as on
the Lock Screen page). Keys are the asset's path under raw/ui without .bin; a key
ending in / covers a folder.
"""

STRICT = True  # since 1.4.4 no 'todo' is left: a stock screen in Shanling's look stops the build

SCREENS = {
    # Home, Library, Now Playing
    'home_page': ('classic', 'ipod_home + classic-light copy'),
    'localmusic_page': ('classic', 'classic-light copy'),
    'localmusic/album_page': ('classic', 'classic-light copy'),
    'localmusic/albuminfo_page': ('classic', 'classic-light copy'),
    'localmusic/allmusic_page': ('classic', 'classic-light copy; Sort bars and the empty page (empty_paint, 1.4.4) drawn by navigation.c'),
    'localmusic/artistinfo_page': ('classic', 'classic-light copy; an artist opens in Cover Flow only since 1.4.4 (Grid and List removed)'),
    'localmusic/localclass_page': ('classic', 'classic-light copy'),
    'localmusic/playlist_page': ('classic', 'classic-light copy; playlists.c'),
    'localmusic/playlistsmore_page': ('classic', 'classic-light copy'),
    'folder_page': ('classic', 'classic-light copy'),
    'playing_page': ('classic', 'classic-light copy, tools/ipod.py playing_page'),
    'playing_page_stock': ('unreachable', 'Centred Now Playing only, which Classic does not offer'),
    'playermore_page': ('unreachable', "Now Playing's dots are hidden; np_more.c is the More menu"),
    'playerqueue_page': ('classic', 'classic-light copy; Up Next replaces it'),
    'playerjumpinfo_page': ('classic', 'classic-light copy; header hidden since 1.4.4 (KEEP_TOOLBAR)'),
    'bigcover_page': ('classic', 'tools/ipod.py bigcover_page'),
    'saverscreen_page': ('classic', 'lockscreen.c'),
    'specfolder_page': ('own', 'Scan Folders is scan_folders.c scan_folders_open since 1.4.4'),
    'updatemusic_page': ('classic', 'classic-light copy'),
    'stream_page': ('unreachable', 'Home has no Streaming row'),
    'onlinematching_page': ('unreachable', 'its row is hidden (onlinematch.c)'),
    'bluetoothrecv_page': ('unreachable', 'the receiver event is dropped (headset.c)'),
    'guide_page': ('unreachable', 'config.ini sets LANGUAGE, so the first-boot guide never shows'),
    'airplay_page': ('classic', 'classic_pages.c stat_open: orb, title, artist (1.4.4)'),
    'usbmode_page': ('classic', 'classic_pages.c msg_open; stock chevron and DAC buttons hidden (1.4.4)'),
    'poweroff_page': ('classic', 'classic_pages.c stat_open: Shutting Down / Charging (1.4.4)'),
    'system_bar': ('classic', 'classic-light copy'),
    'kb_default_t9': ('classic', 'classic_pages.c kb_open'),
    'audiosetting_page': ('classic', 'navbar_only + classic-light copy'),
    # dialogs
    'dialog/addplaylist_dialog': ('classic', 'classic_pages.c pl_box_open'),
    'dialog/renameplaylist_dialog': ('classic', 'classic_pages.c pl_box_open'),
    'dialog/autoshutdown_dialog': ('classic', 'classic_pages.c stat_open: orb, its two lines, Cancel (1.4.4)'),
    'dialog/checkfw_dialog': ('classic', 'drawn as a toast'),
    'dialog/confirminfo_dialog': ('classic', 'tools/ipod.py confirm_dialog + confirm_dress'),
    'dialog/msginfo_dialog': ('classic', 'drawn as a toast'),
    'dialog/showsn_dialog': ('classic', 'drawn as a toast'),
    'dialog/search_dialog': ('classic', 'classic_pages.c search_open'),
    'dialog/searchbox_dialog': ('unreachable', 'only stock navbar search buttons open it; Classic hides them, Search is search_dialog'),
    'dialog/sortselect_dialog': ('classic', 'hold menu panel; from the Songs sort bars queue_menu.c sort_dress (1.4.4)'),
    'dialog/statusbar_dialog': ('classic', 'Quick Settings, tools/ipod.py quick_settings'),
    'dialog/updatemusic_dialog': ('classic', 'classic_pages.c msg_open'),
    'dialog/volume_dialog': ('classic', 'tools/ipod.py + volume.c'),
    'dialog/editwifi_dialog': ('classic', 'classic_pages.c pl_box_open: Network Name box (1.4.4)'),
    'dialog/kbwifiadd_dialog': ('classic', 'classic_pages.c wifi_add_open: two fields, Join (1.4.4)'),
    'dialog/kbwifipass_dialog': ('classic', 'classic_pages.c pl_box_open: Wi-Fi Password box (1.4.4)'),
    'dialog/dialog_wifibt_test': ('factory', 'test mode only'),
    # Playback settings
    'playset/playset_page': ('classic', 'classic-light copy; navigation.c ringnav_audioset'),
    'playset/balance_page': ('classic', 'slider page'),
    'playset/bootvol_page': ('classic', 'slider page'),
    'playset/maxvol_page': ('classic', 'slider page'),
    'playset/dsdoutput_page': ('classic', 'navbar_only + classic-light copy'),
    'playset/filter_page': ('classic', 'navbar_only + classic-light copy'),
    'playset/memplay_page': ('classic', 'navbar_only + classic-light copy'),
    'playset/playmode_page': ('classic', 'navbar_only + classic-light copy'),
    'playset/replaygain_page': ('classic', 'navbar_only + classic-light copy'),
    'playset/usbvol_page': ('classic', 'navbar_only + classic-light copy'),
    'playset/equalizer_page': ('classic', 'peq_ui.c draws it'),
    'playset/volcover_page': ('unreachable', 'its row is dropped (ringnav_audioset)'),
    'playset/preseteq_page': ('removed', 'build.py STOCK_EQ'),
    # System settings
    'systemset/sysset_page': ('classic', 'classic-light copy; ringnav_systemset'),
    'systemset/about_page': ('classic', 'navbar_only + classic-light copy'),
    'systemset/autotime_page': ('classic', 'classic-light copy; clock.c'),
    'systemset/backlight_page': ('classic', 'slider page'),
    'systemset/bluetooth_page': ('classic', 'classic-light copy'),
    'systemset/btadjustvol_page': ('unreachable', "its Bluetooth row is hidden (ringnav_btrows); Control Device Volume does its job"),
    'systemset/btquality_page': ('classic', 'navbar_only + classic-light copy'),
    'systemset/datetime_page': ('classic', 'classic-light copy; clock.c'),
    'systemset/display_page': ('classic', 'classic-light copy; ringnav_display'),
    'systemset/fwupdate_page': ('classic', 'classic-light copy; netupdate.c'),
    'systemset/fwdownload_page': ('unreachable', 'netupdate.c takes over the online update row'),
    'systemset/keylock_page': ('classic', 'classic-light copy'),
    'systemset/lighttime_page': ('classic', 'navbar_only + classic-light copy'),
    'systemset/manualtime_page': ('classic', 'clock.c time_open'),
    'systemset/netservice_page': ('classic', 'classic-light copy'),
    'systemset/powermanager_page': ('classic', 'classic-light copy'),
    'systemset/reset_page': ('classic', 'navbar_only + classic-light copy'),
    'systemset/screensaver_page': ('classic', 'classic-light copy; lockscreen.c'),
    'systemset/screensaver_about': ('unreachable', 'its row is removed (lockscreen.c)'),
    'systemset/sleepshutdown_page': ('classic', 'replaced by the Sleep Timer list (ringnav_sleeptimer)'),
    'systemset/standby_page': ('unreachable', 'Auto Power Off replaces it'),
    'systemset/synclink_page': ('classic', 'classic-light copy'),
    'systemset/wifi_page': ('classic', 'classic-light copy'),
    'systemset/wifitransport_page': ('classic', 'classic_pages.c stat_open: orb, address (1.4.4)'),
    'systemset/general_page': ('unreachable', 'its Settings row is hidden'),
    'systemset/prove_page': ('unreachable', 'V1.39\'s FCC ID page; its Settings row is hidden'),
    'systemset/language_page': ('unreachable', 'its Settings row is hidden'),
    'systemset/system_page': ('unreachable', 'its Settings row is hidden'),
    'systemset/wheelmode_page': ('unreachable', 'its Settings row is hidden'),
    'systemset/wifiset_page': ('unreachable', 'Wi-Fi and Bluetooth open directly'),
    # whole families
    'tidal/': ('unreachable', 'no Streaming on Home'),
    'dialog/tidal/': ('unreachable', 'no Streaming on Home'),
    'baidu/': ('unreachable', 'no Baidu entry'),
    'dialog/baidueditpath_dialog': ('unreachable', 'Baidu'),
    'testmode/': ('factory', "Shanling's factory test mode"),
    # build.py STOCK_PAGES: pages not offered, taken out
    'coverflow_page': ('removed', 'build.py STOCK_PAGES'),
    'spectrum_page': ('removed', 'build.py STOCK_PAGES'),
    'vu_page': ('removed', 'build.py STOCK_PAGES'),
}

DONE = ('classic', 'own', 'unreachable', 'removed', 'factory')


def verdict(rel):
    """The (status, note) for a stock UI asset's path under raw/ui without .bin, or None."""
    if rel in SCREENS:
        return SCREENS[rel]
    for key, value in SCREENS.items():
        if key.endswith('/') and rel.startswith(key):
            return value
    return None


def audit(rels):
    """Problems with the stock UI assets rels: unlisted ones, and 'todo' ones under STRICT."""
    problems, todo = [], []
    for rel in sorted(set(rels)):
        v = verdict(rel)
        if v is None:
            problems.append(f'{rel}: a stock screen nobody has looked at (tools/screens.py)')
        elif v[0] not in DONE + ('todo',):
            problems.append(f'{rel}: unknown status {v[0]}')
        elif v[0] == 'todo':
            todo.append(f'{rel}: {v[1]}')
    if STRICT:
        problems += [f'still in Shanling\'s look: {t}' for t in todo]
    return problems, todo
