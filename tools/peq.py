"""Checked Q2 V1.39 PEQ hooks and target ABI imports; no vendor code is distributed."""
import re
import struct
from build import ROOT, FLAGS, GP, FUNCTIONS, GLOBALS, PRIVATE_FUNCTIONS, append_payload, check, fileoff, run, sha, symbols, jal, j
from ipod import patch_word

PLAYER_SHA = 'a5b6cfb9dfc0609ee8a8acc0dae5bf2af7f2435b999fb2df313b19cf0a01ecea'
PLAYER_BASE = 0xe20000  # stock final LOAD ends at 0xe14af8
# demux_audio_open's branch to the whole-file frame walk for Xing/VBRI MP3s; see docs/internals.md.
VBR_SCAN = 0x4906ec
# MPlayer's pause loop sleeps usec_sleep(20000) between command checks: 50 wakes a second for as long as the
# track stays paused. Its sleep becomes a futex wait that the command thread's handler call wakes
# (hci_pause_wait, hci_command in peq_player.c, docs/internals.md#battery).
PAUSE_WAIT = (0x430268, 0x0c129608)  # jal usec_sleep
CMD_DONE = (0x42d824, 0x0c10afa0)  # jal 0x42be80, the command handler
# Stopped, the idle loop's usleep(10000) becomes a futex wait on the play flag, which the command handler's
# wrapper wakes (CMD_DONE; peq_player.c, docs/internals.md#battery).
IDLE_WAIT = (0x42da28, 0x0c2b71bc)  # jal usleep
# The fill loop's sleep until the ring has room for a period (hci_fill_wait in peq_player.c, docs/internals.md#battery).
FILL_WAIT = (0x42f570, 0x0c129608)  # jal usec_sleep
# The format filter's sample loops, each a libm call or a load, convert, scale and store a sample: ours, the same bits
# (patch/convert.c). Packed S24 to float isn't one: stock's loop is as short. ($a0 source, $a1 destination, $a2 samples);
# each block ends where stock's loop did.
CONVERT = (('s16_float', 0x451bb8, (0x3c020089, 0x00003825, 0xc4417ee0, 0x00a02025, 0x84620000),   # af_format's S16 to float play
            (0x00602025, None, 0x02003025, 0x1000000a, 0x8ea50000)),       # move $a0, $v1; jal; move $a2, $s0; b 0x451bf0; lw $a1, 0($s5)
           ('float_s16', 0x452188, (0x3c020089, 0x0000a025, 0xc4547ee4, 0x02c09825, 0x26940001, 0xc64c0000),  # float to S16
            (0x02402025, 0x02c02825, None, 0x02203025, 0x1000000e, 0)),    # move $a0, $s2; move $a1, $s6; jal; move $a2, $s1; b 0x4521d4; nop
           ('s32_float', 0x45274c, (0x3c030089, 0x00113080, 0xc4617ef8, 0x00a02025, 0x00463021),      # the generic play's S32 to float
            (0x00402025, None, 0x02203025, 0x10000009, 0x8e450000)),       # move $a0, $v0; jal; move $a2, $s1; b 0x452780; lw $a1, 0($s2)
           ('float_s32', 0x452974, (0x3c030088, 0x00409825, 0xc47674c4, 0x0011a880, 0x3c030088),      # float to S32
            (0x00402025, None, 0x02203025, 0x1000009e, 0)),                # ... b 0x452bfc; nop
           ('float_s24', 0x452da4, (0x3c030089, 0x00119880, 0xc4747ef0, 0x3c14007f, 0x00539821),      # float to packed S24
            (0x00402025, None, 0x02203025, 0x1000ff92, 0)))                # ... b 0x452bfc; nop
# The audio demuxer's seek slot (demuxer_desc_audio at 0x8a1230) holds demux_audio_seek; see docs/internals.md.
SEEK_SLOT, STOCK_SEEK = 0x8a125c, 0x48dd5c
# demux_audio_open's calls to the ID3v2 frame walker (0x48f260) that feeds ReplayGain; see docs/internals.md.
ID3_CALLS, STOCK_ID3 = (0x4902b4, 0x492f88), 0x48f260
# lavf_check_file's calloc of lavf_priv_t (0xc38): room for patch/lavf_gapless.c's window, freed with it.
LAVF_PRIV = (0x4afd9c, 0x24040c38, 0x24040c58)
# mov_read_trak's av_freep(&sc->elst_data): its window reads the edit's duration. mov_read_close frees it instead.
MOV_EDITS = (0x517c48, jal(0x6f5468), 0)
# Audio private allocation, pre-filter PCM call, and audio demuxer close slot.
MP3_ALLOC, MP3_FILTER, MP3_CLOSE = 0x490740, 0x480490, 0x8a1258
# ad_libmad read_frame's demux_read_data call (0x4857bc), which gets the last frame its guard bytes.
MP3_READ, DEMUX_READ = 0x4b37dc, 0x4857bc
# The audio demuxer's fill slot.
MP3_FILL, DEMUX_FILL = 0x8a1250, 0x48cd34
# ad_libmad's libmad: its context's calloc, its call of the synthesis filter, and its loops to 16 bits after it, which
# become one call each of patch/mp3_synth.c (docs/internals.md#mp3-decoding).
MP3_SYNTH = ((0x4b3b28, 0x0c2b7148, 'mp3_context'), (0x4b387c, 0x0c2b7380, 'mp3_synth_frame'))  # jal calloc; jal mad_synth_frame
MP3_OUTPUT = ((0x4b38a8, 0x24020002, 0x02c02025),  # move $a0, $s6, the context
              (0x4b38ac, 0x1062002b, None),        # jal mp3_output
              (0x4b38b0, 0, 0x02802825),           # move $a1, $s4, where the 16 bits go
              (0x4b38b4, 0x24840004, 0x1000000e),  # b 0x4b38f0, the loops' end
              (0x4b38b8, 0x3c06f000, 0x00403825))  # move $a3, $v0: the next frame goes there
# The equalizer filter's descriptor (pinned: its strings, its flags and its open, af_equalizer's), and its open slot,
# which becomes peq_open.
EQ_DESC, EQ_OPEN_SLOT, EQ_OPEN = 0x895278, 0x89528c, 0x450614
# lavcresample's descriptor open slot (af_info at 0x8a5b30; stock open 0x4ad610), which becomes rs_open: the
# resampler Bluetooth's 48 kHz output appends keeps its state across a gapless change (docs/internals.md).
RS_OPEN_SLOT, RS_OPEN = 0x8a5b44, 0x4ad610
# mixer_setvolume's software path: mixer_volume gets the filter stream, the two saved levels
# and the eight linear gains. Resume at stock's dB conversion and volume control, or its done
# path when neither channel needs attenuation (docs/internals.md#headset-controls-and-volume).
MIXER_VOLUME = (0x428828, 0x45010003, 'mixer_volume')
MIXER_WORDS = ((0x428820, 0xc460777c, 0x00402025),  # move $a0, $v0
               (0x428824, 0x4600a032, 0x27a50038),  # addiu $a1, $sp, 0x38
               (0x42882c, 0x4600b132, 0x27a60018),  # addiu $a2, $sp, 0x18 (delay slot)
               (0x428830, 0x4504004d, 0x10400026),  # beqz $v0, 0x4288cc (delay slot already nop)
               (0x428838, 0x8c500004, 0x10000064),  # b 0x4289cc
               (0x42883c, 0x12000023, 0))
# The volume filter scales 16-bit samples by a gain cut to 1/256 steps, rounding down, unless it is offered floats, as after
# an EQ. It asks for floats every time: beqz $v1 -> b (docs/internals.md#headset-controls-and-volume).
VOLUME_FLOAT = (0x45ca24, 0x10600009, 0x10000009)
# ao_alsa's descriptor init slot (0x890b14; stock init 0x4389b8), which becomes ao_init: on Bluetooth or a USB DAC
# the same request asks for the rate and format it negotiated last time, so a gapless change keeps the PCM open.
AO_INIT_SLOT, AO_INIT = 0x890b1c, 0x4389b8
# Its uninit slot (stock 0x4386bc), which becomes ao_uninit: it notes a file played to its end, so ao_init drains
# that track's last audio before a reopen, and a skip stays mute-first (peq_player.c).
AO_UNINIT_SLOT, AO_UNINIT = 0x890b20, 0x4386bc
# reinit_audio_chain probes each FLAC and PCM stream for MQA again (V1.39) and runs every probed one through the MQA
# decoder, after the filters, whether it is MQA or not. Its decode mode 2 skips probe and decoder, and demo never sends a
# mode: the branch on mode 2 is taken always, as V1.36 behaved (docs/internals.md#mqa-detection).
MQA_OFF = (0x42eb08, 0x10e500b8, 0x10000000 | 0x10e500b8 & 0xffff)  # beq $a3, $a1 (mode 2) -> b
# Stock skips the equalizer above 48 kHz (address, stock word, patched word); see docs/internals.md.
EQ_RATE_GATES = ((0x42cf20, 0x8c42b270, 0),            # mpctx: the three loads below fed only that gate, and faulted with
                 (0x42cf24, 0x8c42002c, 0),            # no sh_audio (docs/internals.md#music-info-between-songs)
                 (0x42cf28, 0x8c42003c, 0),            # sh_audio's rate
                 (0x42cf30, 0x10400098, 0),            # beqz $v0 to "setequalizer off" -> nop
                 (0x42fdbc, 0x1440003b, 0x10000000 | 0x1440003b & 0xffff))   # bnez $v0 to the insert (jal 0x42920c) -> b
# ao_alsa's init (0x4389b8) asks for a 500 ms buffer (0x438a6c) but cuts it to 100 ms on output way 2, a USB
# DAC: two branch delay slots store 100000 us and become nops, so USB keeps 500 ms.
# ponytail: where hciplayer scales a USB DAC's volume itself, a change now lags up to 500 ms, not 100 ms.
USB_BUFFER = ((0x4397ac, 0xafc2017c, 0),           # sw $v0, 0x17c($fp)  -> nop  (hw:2,0)
              (0x439a90, 0xafc3017c, 0))           # sw $v1, 0x17c($fp)  -> nop  (hw:1,0)
# The wired outputs' unmute calls release the DAC, wait and only then let audio flow (peq_player.c,
# docs/internals.md#wired-start): (address, stock word, hook).
DAC_RELEASE = ((0x4391e0, 0x0c2b74c0, 'dac_ioctl'),   # end of init: jal ioctl
               (0x42b1c4, 0x0c10eddd, 'dac_unmute'),  # seek: jal 0x43b774, the unmute helper
               (0x43884c, 0x0c2b7104, 'dac_resume'),  # resume: jal snd_pcm_pause
               (0x43b47c, 0x0c2b7258, 'ao_write'))    # play: jal snd_pcm_writei; every write off Bluetooth looks for a dry PCM; an unpause writes these frames again
# The DSF, DFF and ISO checks' failure exits store the global stop: on the preload thread they don't (peq_player.c,
# docs/internals.md#a-bad-file-next): (address, stock word, hook). The delay slot's lui stays, unused.
PROBE_STOP = ((0x479100, 0xac6422b4, 'probe_stop_iso'),)  # sw $a0, 0x22b4($v1)
# V1.39's DSF and DFF checks store mid-function, two stores each: `sw $v1, 0x22b4($v0)`, the second lui in its delay slot.
STOP_STORES = ((0x47cb6c, 0xac4322b4, 'stop_dsf'), (0x47d32c, 0xac4322b4, 'stop_dsf'),
               (0x47b47c, 0xac4322b4, 'stop_dff'), (0x47b7c8, 0xac4322b4, 'stop_dff'))
# The rest that can run on the thread: a base from a hook in place of the first lui, the second lui gone. The fill's own.
STOP_SITES = ((0x479030, 0x3c0200b1, 'stop_iso'), (0x480d34, 0x3c0200b1, 'stop_aac'), (0x483254, 0x3c0200b1, 'stop_asf'))
STOP_NOPS = ((0x479040, 0x3c0200b1, 0), (0x480d40, 0x3c0200b1, 0), (0x483260, 0x3c0200b1, 0))
STOP_FILL = (0x46c674, 0xac4322b4, 'stop_fill')  # sw $v1, 0x22b4($v0)
# The header's length ends a track only when it's an MP3's Xing or Info frame count: stock's EOF once the position passed
# it by 1 s, on a file (docs/internals.md#forced-eof). Every other length was an estimate, and cut real audio.
FORCED_EOF = (0x42331c, 0xac850014, 'forced_eof')  # sw $a1, 0x14($a0)
# A second exit within a UI pass of the last is lost to demo; it waits (peq_player.c, docs/internals.md#a-bad-file-next).
EXIT_HOLD = (0x422734, 0x3c040089, 'exit_hold')  # lui $a0, 0x89
# A preload the song outran doesn't publish its stale context (peq_player.c, docs/internals.md#a-preload-too-late):
# the thread's store of 2, the three failure stores of -1, moved to the failure exit, and the cold path's clear.
PRELOAD_PUBLISH = (0x42bb78, 0xac442228, 'preload_publish')  # sw $a0, 0x2228($v0)
PRELOAD_FAILED = (0x42bc04, 0x00001025, 'preload_failed')    # move $v0, $zero
PRELOAD_FAIL_STORES = ((0x42bbe0, 0xac432228, 0), (0x42bc4c, 0xac432228, 0), (0x42bc74, 0xac432228, 0))  # sw $v1, 0x2228($v0)
COLD_CLEAR = (0x421a9c, 0xac602228, 'cold_clear')            # sw $zero, 0x2228($v1)
# mcl-closegapless and the direct stop while the thread runs: 1 becomes 3, so what it was opening isn't played.
PRELOAD_CLOSE = ((0x42c2c4, 0x24030002, 'preload_close'), (0x42c9f4, 0x24030002, 'preload_stop'))  # li $v1, 2
# A FLAC seek keeps the file's end (peq_player.c, docs/internals.md#a-flac-seek-near-the-end): the decoder's seek
# gate's failure exit, and the seek's sync scan finding none in what's left of the file.
FLAC_GATE = (0x5b9114, 0x1000fd74, 'flac_gate')       # b 0x5b86e8
SEEK_NOSYNC = (0x48e19c, 0x8fa20030, 'seek_nosync')   # lw $v0, 0x30($sp)
SEEK_WORDS = ((0x48e1a0, 0x00822023, 0),           # subu $a0, $a0, $v0, now in seek_nosync
              (0x48dfc8, 0x03c0a825, 0),           # move $s5, $fp: the probe loop's exit keeps the probed position
              (0x48dfcc, 0x02e08825, 0),           # move $s1, $s7
              (0x48e890, 0x1440fdcd, 0x14400003),  # bnez $v0, 0x48dfc8 -> 0x48e8a0: no probe, so the estimate's
              (0x48e3bc, 0x188002d5, 0))           # blez $a0, 0x48ef14: a probe past the target steps back, near the end too
# demux_audio_open's FLAC metadata walk: a length read past the file's end is negative, the walk seeks back by it and, on a
# short file, reads the same blocks forever. It now ends the walk (docs/internals.md#a-flac-cut-inside-its-metadata).
FLAC_META_EOF = ((0x491750, 0x06000163, 0x06000028),  # bltz $s0, 0x491ce0 -> 0x4917f4, past the last block's branch
                 (0x493554, 0x1000f9e2, 0x1000f8a7))  # b 0x491ce0 -> b 0x4917f4: the last length byte's read at the end
# get-music-info runs on the command thread and reads mpctx->sh_audio, NULL while a song is starting: stock's NULL branch went
# on to read through it and killed the player (docs/internals.md#music-info-between-songs). Now it answers as with no stream.
# ponytail: NULL only, a stream freed after the checks is still read.
MEDIA_INFO_NULL = ((0x42c0c8, 0x10600008, 0x106000fc),  # beqz $v1, 0x42c0ec -> 0x42c4bc, the no-playing-status reply
                   (0x42c5e8, 0x8fa21b20, 0x1060ffb4))  # lw $v0 (dead: 0x42c0d0 overwrites it) -> beqz $v1, 0x42c4bc: the same check on the length call's path; not shown it can fire there
LIBC = {
    'dlsym': ('void *', 'void *, const char *'),
    'memset': ('void *', 'void *, int, unsigned'),
    'memcpy': ('void *', 'void *, const void *, unsigned'),
    'memcmp': ('int', 'const void *, const void *, unsigned'),
    'strcmp': ('int', 'const char *, const char *'),
    'strlen': ('unsigned', 'const char *'),
    'fputs': ('int', 'const char *, void *'),
    'calloc': ('void *', 'unsigned, unsigned'),
    'realloc': ('void *', 'void *, unsigned'),  # addon.c got: a kept reply to its size
    'free': ('void', 'void *'),
    'memmove': ('void *', 'void *, const void *, unsigned'),
    'memalign': ('void *', 'unsigned, unsigned'), 'mad_synth_frame': ('void', 'void *, const void *'),  # mp3_synth.c
    'pow': ('double', 'double, double'), 'cos': ('double', 'double'),
    'sin': ('double', 'double'), 'log': ('double', 'double'),
    'fopen': ('void *', 'const char *, const char *'),
    'fread': ('unsigned', 'void *, unsigned, unsigned, void *'),
    'fwrite': ('unsigned', 'const void *, unsigned, unsigned, void *'),
    'fclose': ('int', 'void *'), 'ferror': ('int', 'void *'),
    'fflush': ('int', 'void *'), 'fileno': ('int', 'void *'), 'fsync': ('int', 'int'),
    'rename': ('int', 'const char *, const char *'), 'unlink': ('int', 'const char *'),
    '__xstat': ('int', 'int, const char *, void *'),
    'access': ('int', 'const char *, int'), 'mkdir': ('int', 'const char *, unsigned'),
    'rmdir': ('int', 'const char *'),  # Apps' Remove (netupdate.c)
    'lseek64': ('long long', 'int, long long, int'), 'read': ('int', 'int, void *, unsigned'),
    'snprintf': ('int', 'char *, unsigned, const char *, ...'),
    'llrint': ('long long', 'double'),
    '__isoc99_sscanf': ('int', 'const char *, const char *, ...'),  # peq.c peq_number: no strtod in demo's GOT
    'opendir': ('void *', 'const char *'), 'closedir': ('int', 'void *'),
    'readdir': ('struct dirent *', 'void *'),
    'qsort': ('void', 'void *, unsigned, unsigned, int (*)(const void *, const void *)'),
    # libcstl and socket imports for the Play/Pause queue menu (queue_menu.c)
    '_create_deque': ('void *', 'const char *'), 'deque_init': ('void', 'void *'),
    'deque_init_copy': ('void', 'void *, const void *'), 'deque_size': ('unsigned', 'const void *'),
    'deque_at': ('void *', 'const void *, unsigned'), '_deque_push_back': ('void', 'void *, ...'),
    'deque_assign': ('void', 'void *, const void *'), 'deque_clear': ('void', 'void *'),
    'deque_pop_back': ('void', 'void *'),
    'deque_destroy': ('void', 'void *'), 'send': ('int', 'int, const void *, unsigned, int'),
    # Coverflow's art thread (coverflow.c)
    'pthread_create': ('int', 'unsigned long *, const void *, void *(*)(void *), void *'),
    'pthread_join': ('int', 'unsigned long, void **'), 'pthread_self': ('unsigned long', 'void'), 'pthread_detach': ('int', 'unsigned long'), 'pthread_mutex_lock': ('int', 'void *'),
    'sem_wait': ('int', 'void *'), 'sem_post': ('int', 'void *'),  # tidal.c: the idle stream threads park on these
    'pthread_mutex_unlock': ('int', 'void *'), 'statfs': ('int', 'const char *, void *'),
    'strdup': ('char *', 'const char *'),
    'strrchr': ('char *', 'const char *, int'), 'strcasecmp': ('int', 'const char *, const char *'),
    'munmap': ('int', 'void *, unsigned'),
    'strcasestr': ('char *', 'const char *, const char *'),
    'strncmp': ('int', 'const char *, const char *, unsigned'),
    'strncasecmp': ('int', 'const char *, const char *, unsigned'),
    # iPod status bar clock (clock.c)
    'time': ('long', 'long *'),
    'localtime_r': ('const int *', 'const long *, int *'), 'tzset': ('void', 'void'),
    # Scrobble upload (scrobble.c): demo's libcurl and libcrypto
    'fseek': ('int', 'void *, long, int'), 'ftell': ('long', 'void *'), 'atoi': ('int', 'const char *'),
    'strtol': ('long', 'const char *, char **, int'),  # addon.c progress_row
    'strstr': ('char *', 'const char *, const char *'),
    'curl_easy_init': ('void *', 'void'), 'curl_easy_setopt': ('int', 'void *, int, ...'),
    'curl_easy_perform': ('int', 'void *'), 'curl_easy_getinfo': ('int', 'void *, int, ...'),
    'curl_easy_cleanup': ('void', 'void *'), 'curl_slist_append': ('void *', 'void *, const char *'),
    'curl_slist_free_all': ('void', 'void *'), 'MD5_Init': ('int', 'void *'),
    'MD5_Update': ('int', 'void *, const void *, unsigned'), 'MD5_Final': ('int', 'unsigned char *, void *'),
    'dup2': ('int', 'int, int'),
    '__udivdi3': ('unsigned long long', 'unsigned long long, unsigned long long'),
    # Videos (books.c): q2video started and waited for, and its key socket
    'fork': ('int', 'void'), 'execl': ('int', 'const char *, const char *, ...'), 'exit': ('void', 'int'),
    'setenv': ('int', 'const char *, const char *, int'),  # addon.c: a card game's Q2_POPUP, in the child
    # Home's Rockbox row (navigation.c rockbox_open)
    'system': ('int', 'const char *'),
    'waitpid': ('int', 'int, int *, int'), '__errno_location': ('int *', 'void'), 'socket': ('int', 'int, int, int'), 'close': ('int', 'int'),
    'connect': ('int', 'int, const void *, unsigned'),
    'recv': ('int', 'int, void *, unsigned, int'),
    'select': ('int', 'int, void *, void *, void *, void *'),
    'getsockopt': ('int', 'int, int, int, void *, unsigned *'),
    'fcntl': ('int', 'int, int, ...'), 'ioctl': ('int', 'int, unsigned, ...'),
    'usleep': ('int', 'unsigned'),
    'sendto': ('int', 'int, const void *, unsigned, int, const void *, unsigned'),
    # The visualizer's PCM tap (peq_player.c writes, visualizer.c reads) and its analysis
    'open': ('int', 'const char *, int, ...'), 'ftruncate': ('int', 'int, long'),
    'mmap': ('void *', 'void *, unsigned, int, int, int, long'),
    'mmap64': ('void *', 'void *, unsigned, int, int, int, long long'),
    'clock_gettime': ('int', 'int, void *'),
    'sinf': ('float', 'float'), 'cosf': ('float', 'float'),
    'write': ('int', 'int, const void *, unsigned'),
}

# The payload's C beside navigation.c (build.py compile_payload), in link order; test/fw builds the same set.
UI_SOURCES = ['peq.c', 'peq_ui.c', 'coverflow.c', 'coverflow_thumb.c', 'coverflow_letters.c', 'coverflow_loader.c', 'coverflow_land.c', 'coverflow_ground.c', 'playlist_art.c', 'library_scope.c', 'photos.c', 'videos.c', 'visualizer.c', 'playback.c', 'upnext.c', 'song_thumb.c', 'netupdate.c', 'onlinematch.c', 'crossfade.c', 'nightshift.c', 'headset.c', 'lockscreen.c', 'chapters.c', 'lyrics.c', 'xiph.c', 'kept.c']

def function_macros(address):
    """Each stock function in address (name -> its C address) as a macro calling it there."""
    return [f'#define {name} (({ret} (*)({args})){address[name]})' for name, (ret, args) in FUNCTIONS.items() if name in address]

def compile_common(out, binary, player=False, flac_experiments=()):  # pragma: no mutate block
    got = {}
    for line in run('readelf', '-AW', binary).splitlines():
        words = line.split()
        if len(words) >= 6 and 'UND' in words and re.fullmatch('[0-9a-f]{8}', words[0]):
            got[words[-1].split('@')[0]] = int(words[0], 16)
    gp = 0xb17b90 if player else GP
    header = ['struct dirent { unsigned ino, off; unsigned short reclen; unsigned char d_type; char d_name[256]; };']
    asm = ['.set noreorder', '.text']
    for name, (ret, args) in LIBC.items():
        # Unused I/O is removed by --gc-sections in the player payload.
        alias = {'fopen': 'fopen64', 'readdir': 'readdir64', 'pow': '__pow_finite'}.get(name, name) if player else name
        if name == 'localtime_r' and not player:
            libc = symbols(out/'libc-2.28.so')
            delta = libc['localtime_r@@GLIBC_2.0'] - libc['tzset@@GLIBC_2.0']
            check(delta == -7724, 'Unexpected libc localtime_r offset')
            header.append(f'extern {ret} peq_lib_{name}({args});')
            header.append(f'#define {name} peq_lib_{name}')
            address = got['tzset']
            asm += ['.section .scratch,"aw",@nobits', '.align 2',
                    'localtime_r_target: .space 4', f'.section .text.peq_lib_{name},"ax",@progbits',
                    f'.globl peq_lib_{name}', f'peq_lib_{name}:',
                    'lui $t8, %hi(localtime_r_target)', 'lw $t9, %lo(localtime_r_target)($t8)',
                    'bnez $t9, 1f', 'nop',
                    # Resolve tzset's lazy GOT entry once: unlike localtime, it writes no shared buffer.
                    'addiu $sp, $sp, -32', 'sw $ra, 28($sp)', 'sw $a0, 20($sp)', 'sw $a1, 24($sp)',
                    'jal peq_lib_tzset', 'nop', 'lw $ra, 28($sp)', 'lw $a0, 20($sp)',
                    'lw $a1, 24($sp)', 'addiu $sp, $sp, 32',
                    f'lui $t8, {address >> 16}', f'ori $t8, $t8, {address & 65535}',
                    'lw $t9, 0($t8)', f'addiu $t9, $t9, {delta}',
                    'lui $t8, %hi(localtime_r_target)', 'sw $t9, %lo(localtime_r_target)($t8)',
                    '1:', 'jr $t9', 'nop']
            continue
        if alias not in got:
            header.append(f'extern {ret} {name}({args});')
            continue
        address = got[alias]
        header += [f'extern {ret} peq_lib_{name}({args});', f'#define {name} peq_lib_{name}']
        asm += [f'.section .text.peq_lib_{name},"ax",@progbits', f'.globl peq_lib_{name}',
                f'peq_lib_{name}:', f'lui $gp, {gp >> 16}', f'ori $gp, $gp, {gp & 65535}',
                f'lui $t8, {address >> 16}', f'ori $t8, $t8, {address & 65535}',
                'lw $t9, 0($t8)', 'jr $t9', 'nop']
        if name in ('memcpy', 'memset', '__udivdi3'):
            asm += [f'.globl {name}', f'.set {name}, peq_lib_{name}']
    if not player:
        syms = symbols(binary) | PRIVATE_FUNCTIONS
        header += function_macros({name: f'0x{syms[name]:x}u' for name in FUNCTIONS if syms.get(name)})
        # build.py has already checked each is a one-byte global.
        header += [f'#define {name} (*(volatile unsigned char *)0x{syms[name]:x}u)' for name in GLOBALS]
    else:
        # filter_n_bytes keeps sh_audio in $fp; af_play's two arguments stay intact.
        asm += ['.section .text.mp3_filter_entry,"ax",@progbits', '.globl mp3_filter_entry',
                'mp3_filter_entry:', 'move $a2, $fp', 'j mp3_filter', 'nop']
    (out/'peq_platform.h').write_text('\n'.join(header)+'\n')
    (out/'peq_imports.S').write_text('\n'.join(asm)+'\n')
    flags = [*FLAGS, '-fno-math-errno', '-ffunction-sections', '-fdata-sections']
    if player: flags += ['-mnan=2008']
    elif __import__('os').environ.get('Q2_NP_FAKE'): flags += ['-DNP_FAKE'] # as build.py's: the emulator only, never shipped
    objects = []
    # These need MSA: peq_player.c asks the kernel for it before the first call. The EQ's bits are the plain C's:
    # never a fused multiply-add there. o32's stack is on 8 bytes, a vector's edge is 16, and clang spills vectors there
    # without moving to one: test/mp3_synth.py looks for that in all of them
    audio = {'surround.c': ['-O3', '-march=mips32r5', '-mmsa', '-ffp-contract=fast'],
             'peq_msa.c': ['-O3', '-march=mips32r5', '-mmsa', '-ffp-contract=off'],
             'mp3_msa.c': ['-O3', '-march=mips32r5', '-mmsa', '-fno-vectorize', '-fno-slp-vectorize', '-mstackrealign']}
    for name in (['peq.c', 'peq_player.c', 'peq_msa.c', 'surround.c', 'convert.c', 'mp3_synth.c', 'mp3_msa.c', 'mp3_gapless.c', 'lavf_gapless.c'] + [f'flac_{n}.c' for n in flac_experiments]) if player else UI_SOURCES:
        obj = out/(name+'.o')
        run('clang', *flags, *audio.get(name, []), '-I', out, '-c', ROOT/'patch'/name, '-o', obj)
        objects.append(obj)
    obj = out/'peq_imports.o'
    run('clang', *flags, '-c', out/'peq_imports.S', '-o', obj)
    return [*objects, obj]

def patch_player(raw, out, flac_experiments=()):  # pragma: no mutate block
    from flac import EXPORTS, patch_words
    check(sha(raw) == PLAYER_SHA, 'Unexpected hciplayer')
    out.mkdir(exist_ok=True)
    binary = out/'stock-hciplayer'
    binary.write_bytes(raw)
    def cstr(address):
        return raw[fileoff(raw, address):raw.index(b'\0', fileoff(raw, address))]
    *texts, flags, eq_open = struct.unpack_from('<6I', raw, fileoff(raw, EQ_DESC))
    check(([cstr(t) for t in texts], flags, eq_open) == ([b'Equalizer audio filter', b'equalizer', b'Anders', b''], 1, EQ_OPEN),
          'EQ descriptor mismatch')
    objects = compile_common(out, binary, True, flac_experiments=flac_experiments)
    script = out/'link.ld'
    script.write_text(f'SECTIONS {{ . = {PLAYER_BASE:#x}; .text : {{ *(.text*) }} .rodata : {{ *(.rodata*) }} '
                      '.data : { *(.data*) *(.sdata*) } .bss : { *(.bss*) *(.sbss*) } '
                      '__end = .; /DISCARD/ : { *(.comment) *(.note*) *(.pdr) *(.mdebug*) '
                      '*(.MIPS.abiflags) *(.reginfo) } }')
    run('ld.lld', '-m', 'elf32ltsmip', '--gc-sections', '-T', script, '-e', 'peq_open', '--undefined=mp3_seek', '--undefined=id3_gain',
        '--undefined=mp3_private_alloc', '--undefined=mp3_filter_entry', '--undefined=mp3_close', '--undefined=mp3_read', '--undefined=mp3_fill',
        '--undefined=hci_idle_wait', '--undefined=hci_fill_wait',
        *(f'--undefined={name}' for name, *_ in CONVERT),
        *(f'--undefined={name}' for _, _, name in MP3_SYNTH), '--undefined=mp3_output',
        '--undefined=hci_pause_wait', '--undefined=hci_command', '--undefined=rs_open', '--undefined=ao_init', '--undefined=ao_uninit',
        *(f'--undefined={name}' for _, _, name in (*DAC_RELEASE, MIXER_VOLUME, *PROBE_STOP, *STOP_SITES, *STOP_STORES, STOP_FILL, *PRELOAD_CLOSE, FORCED_EOF, EXIT_HOLD, PRELOAD_PUBLISH, PRELOAD_FAILED, COLD_CLEAR, FLAC_GATE, SEEK_NOSYNC)),
        *(f'--undefined={symbol}' for n in flac_experiments for symbol in EXPORTS[n]),
        *objects, '-o', out/'peq.elf')
    run('llvm-objcopy', '-O', 'binary', out/'peq.elf', out/'peq.bin')
    ps = symbols(out/'peq.elf')
    payload = (out/'peq.bin').read_bytes()
    data = bytearray(raw)
    off = fileoff(raw, EQ_OPEN_SLOT)
    data[off:off+4] = struct.pack('<I', ps['peq_open'])
    patch_word(data, VBR_SCAN, 0x144008a8, 0, 'VBR scan')  # bnez $v0, 0x492990 -> nop
    patch_word(data, *PAUSE_WAIT, jal(ps['hci_pause_wait']), 'pause loop waits for a command')
    patch_word(data, *CMD_DONE, jal(ps['hci_command']), 'a command wakes the idle and pause loops')
    patch_word(data, *IDLE_WAIT, jal(ps['hci_idle_wait']), 'idle loop waits on the play flag')
    patch_word(data, *FILL_WAIT, jal(ps['hci_fill_wait']), 'fill loop sleeps once a period, once in four while dark')
    for name, address, stock, patched in CONVERT:
        for i, (old, new) in enumerate(zip(stock, patched, strict=True)):
            patch_word(data, address + 4*i, old, jal(ps[name]) if new is None else new, f'Format conversion {name}')
    for address, stock, patched in EQ_RATE_GATES:
        patch_word(data, address, stock, patched, 'Equalizer rate gate')
    patch_word(data, *MQA_OFF, 'MQA probe and decoder off')
    for address, stock, patched in USB_BUFFER:
        patch_word(data, address, stock, patched, 'USB DAC buffer')
    for address, stock, name in DAC_RELEASE:
        patch_word(data, address, stock, jal(ps[name]), 'DAC release wait')
    patch_word(data, MIXER_VOLUME[0], MIXER_VOLUME[1], jal(ps[MIXER_VOLUME[2]]), 'Software volume')
    for address, stock, patched in MIXER_WORDS:
        patch_word(data, address, stock, patched, 'Software volume')
    patch_word(data, *VOLUME_FLOAT, 'Software volume')
    for address, stock, name in PROBE_STOP:
        patch_word(data, address, stock, j(ps[name]), 'Probe stop')
    patch_word(data, PRELOAD_PUBLISH[0], PRELOAD_PUBLISH[1], j(ps[PRELOAD_PUBLISH[2]]), 'Preload publish')
    patch_word(data, PRELOAD_FAILED[0], PRELOAD_FAILED[1], jal(ps[PRELOAD_FAILED[2]]), 'Preload failed')
    for address, stock, patched in PRELOAD_FAIL_STORES:
        patch_word(data, address, stock, patched, 'Preload failed')
    patch_word(data, FORCED_EOF[0], FORCED_EOF[1], jal(ps[FORCED_EOF[2]]), 'Forced EOF')
    patch_word(data, EXIT_HOLD[0], EXIT_HOLD[1], jal(ps[EXIT_HOLD[2]]), 'Exit hold')
    for address, stock, name in STOP_SITES:
        patch_word(data, address, stock, jal(ps[name]), 'Stop base')
    for address, stock, name in STOP_STORES:
        patch_word(data, address, stock, jal(ps[name]), 'Stop store')
    for address, stock, patched in STOP_NOPS:
        patch_word(data, address, stock, patched, 'Stop base')
    patch_word(data, STOP_FILL[0], STOP_FILL[1], j(ps[STOP_FILL[2]]), 'Stop in a fill')
    for address, stock, name in PRELOAD_CLOSE:
        patch_word(data, address, stock, j(ps[name]), 'Preload close')
    patch_word(data, COLD_CLEAR[0], COLD_CLEAR[1], jal(ps[COLD_CLEAR[2]]), 'Cold clear')
    patch_word(data, FLAC_GATE[0], FLAC_GATE[1], j(ps[FLAC_GATE[2]]), 'FLAC gate')
    patch_word(data, SEEK_NOSYNC[0], SEEK_NOSYNC[1], j(ps[SEEK_NOSYNC[2]]), 'Seek no sync')
    for address, stock, patched in SEEK_WORDS:
        patch_word(data, address, stock, patched, 'Seek no sync')
    for address, stock, patched in FLAC_META_EOF:
        patch_word(data, address, stock, patched, 'FLAC metadata at EOF')
    for address, stock, patched in MEDIA_INFO_NULL:
        patch_word(data, address, stock, patched, 'Music info with no stream')
    patch_word(data, SEEK_SLOT, STOCK_SEEK, ps['mp3_seek'], 'Audio demuxer seek slot')
    patch_word(data, RS_OPEN_SLOT, RS_OPEN, ps['rs_open'], 'Resampler open slot')
    patch_word(data, AO_INIT_SLOT, AO_INIT, ps['ao_init'], 'Output init slot')
    patch_word(data, AO_UNINIT_SLOT, AO_UNINIT, ps['ao_uninit'], 'Output uninit slot')
    patch_word(data, MP3_ALLOC, jal(0xadc620), jal(ps['mp3_private_alloc']), 'MP3 gapless private state')
    patch_word(data, MP3_FILTER, jal(0x44d840), jal(ps['mp3_filter_entry']), 'MP3 gapless PCM')
    patch_word(data, MP3_CLOSE, 0x48c394, ps['mp3_close'], 'MP3 gapless cleanup')
    patch_word(data, MP3_READ, jal(DEMUX_READ), jal(ps['mp3_read']), 'MP3 last frame')
    patch_word(data, MP3_FILL, DEMUX_FILL, ps['mp3_fill'], 'MP3 tail tags')
    for address, stock, name in MP3_SYNTH:
        patch_word(data, address, stock, jal(ps[name]), 'MP3 synthesis')
    for address, stock, patched in MP3_OUTPUT:
        patch_word(data, address, stock, jal(ps['mp3_output']) if patched is None else patched, 'MP3 synthesis')
    for address in ID3_CALLS:
        patch_word(data, address, jal(STOCK_ID3), jal(ps['id3_gain']), 'MP3 ReplayGain')
    patch_word(data, *LAVF_PRIV, 'lavf gapless window')
    patch_word(data, *MOV_EDITS, 'M4A edit list kept')
    for address, stock, patched in patch_words(flac_experiments, ps):
        patch_word(data, address, stock, patched, 'Experimental FLAC')
    append_payload(data, payload, PLAYER_BASE, max(len(payload), ps['__end']-PLAYER_BASE), 'player')
    (out/'hciplayer').write_bytes(data)
    return dict(stock_sha256=PLAYER_SHA, sha256=sha(data), payload_sha256=sha(payload),
                **({'flac_experiments': list(flac_experiments)} if flac_experiments else {}))
