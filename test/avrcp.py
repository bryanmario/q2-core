#!/usr/bin/env python3
"""avrcp.py BUILD: the packaged bluetoothd answers a car's browsing request from the active player, and its position
requests with one timer at most, gone with the session (polygonfuture's checks)."""
import pathlib, sys
sys.path[:0] = [str(pathlib.Path(__file__).parent), str(pathlib.Path(__file__).parents[1]/'tools')]

def check_avrcp(daemon):
    """The packaged handlers with one live player and a receiver."""
    import struct
    from unicorn import UC_HOOK_CODE
    from unicorn.mips_const import UC_MIPS_REG_PC, UC_MIPS_REG_RA, UC_MIPS_REG_SP, UC_MIPS_REG_V0
    from mips_avrcp import player, helpers
    u = player(daemon)
    w, r, arg, _, _, call = helpers(u)
    session, target, pdu, link, channel = (0x3000000 + i * 1024 for i in range(5))
    w(session + 4, link, 0, target)
    w(target, target + 64)
    w(link + 0x24, channel)
    w(channel + 16, 672 << 16)
    w(session + 0x2c, 32)
    timers, sent, freed = {}, [], []
    w(0x1379d0, 0x2800000)  # g_free
    w(0x13764c, 0x2800004)  # strcasecmp in the stock status event
    w(r(target) + 4, target + 128)
    w(target + 128, session, 0)  # player's list of sessions

    def stub(u, pc, size, _):
        sp = u.reg_read(UC_MIPS_REG_SP)
        result = 0
        if pc == r(0x137570):  # g_list_prepend
            result = arg(1)
        elif pc == 0x36f38:  # control formatter
            assert arg(0) == r(target) and arg(1) in (1, 2)
            field = bytes.fromhex('00000001006a000158' if arg(1) == 1 else '00000002006a0000')
            u.mem_write(arg(2), field)
            u.mem_write(arg(3), struct.pack('<H', len(field)))
        elif pc == 0x37324:  # GetPlayStatus
            u.mem_write(arg(1) + 7, struct.pack('>IIB', 200000, now, status))
            result = 12
        elif pc == r(0x13749c):
            assert not timers and arg(2) == session
            timers[arg(0)] = arg(1)
            result = 9
        elif pc == r(0x137604):
            assert timers and arg(0) == 9
            timers.clear()
        elif pc == 0x2800000:
            assert not timers
            freed.append(arg(0))
        elif pc == 0x2800004:
            result = 0
        elif pc == 0x351f0:
            sent.append((arg(1), bytes(u.mem_read(r(sp + 16), 12))))
            if failing:
                result = 0xffffffff
        else:
            return
        u.reg_write(UC_MIPS_REG_V0, result)
        u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA))

    u.hook_add(UC_HOOK_CODE, stub)
    u.mem_write(pdu, bytes.fromhex('73001003' + '00'*10 + '0100000001'))
    call(0x3bf74, session, pdu, 1, 19)
    assert bytes(u.mem_read(pdu, 14)) == bytes.fromhex('73000b040100000001006a000158')
    u.mem_write(pdu, bytes.fromhex('73001003' + '00'*10 + '0100000002'))
    call(0x3bf74, session, pdu, 1, 19)
    assert bytes(u.mem_read(pdu, 13)) == bytes.fromhex('73000a040100000002006a0000')
    def subscribe(seconds):
        u.mem_write(pdu, bytes.fromhex('0019583100000505') + struct.pack('>I', seconds))
        assert call(r(0x12f6dc), session, pdu, 7) == 15

    def event(number):
        call(0x3e7d8, r(target), number, pdu)  # stock dispatch through the patched event loop

    event(2)  # no subscription, no position read or timer
    assert not timers and not sent
    now, status, failing = 4000, 1, False
    subscribe(4294967)
    assert 4294967000 in timers
    subscribe(1)  # replace the old deadline
    assert 1000 in timers
    now = 84000
    event(1)
    event(2)
    assert call(timers.pop(50), session) == 0 and not timers
    assert sent == [(7, bytes.fromhex('0019583100000505') + struct.pack('>I', now))]
    event(3)
    assert not timers  # a successful reply consumed the request

    status = 2  # paused
    subscribe(1)
    assert not timers
    now = 20000
    event(1)
    assert call(timers.pop(50), session) == 0 and not timers
    assert sent[-1][1][8:] == struct.pack('>I', now)

    # On send failure wait for a player event.
    status, failing = 1, True
    subscribe(1)
    now += 1000
    assert call(timers.pop(1000), session) == 0 and not timers
    failing = False
    event(1)
    assert call(timers.pop(50), session) == 0 and not timers
    assert sent[-1] == (7, bytes.fromhex('0019583100000505') + struct.pack('>I', now))

    subscribe(1)
    w(r(target) + 0x24, 1)  # player reset rejects the existing label
    event(5)
    assert not timers
    w(r(target) + 0x24, 0)
    subscribe(1)
    event(2)
    assert 50 in timers
    call(0x140000, session)
    assert freed == [session] and not timers

if __name__ == '__main__':
    check_avrcp((pathlib.Path(sys.argv[1])/'bluetoothd').read_bytes())
    print('AVRCP: song, length and position checks passed')
