"""The packaged card driver's sdhci_ingenic_remove, run on an emulated CPU with the freed memory overwritten.
msc_remove.py <build folder>: stock's fails this, ours must not."""
import subprocess, sys


def msc_remove(module):
    """Run the packaged sdhci_ingenic_remove on a slot off and on the driver's list, with the kernel's calls recorded and
    the host's memory gone at sdhci_free_host."""
    import struct
    from unicorn import Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_HOOK_CODE
    from unicorn.mips_const import UC_MIPS_REG_A0, UC_MIPS_REG_RA, UC_MIPS_REG_SP, UC_MIPS_REG_V0

    text, pdev, host, pdata, pins, head, other = 0x10000, 0x20000, 0x30000, 0x40000, 0x41000, 0x42000, 0x43000
    calls_at, end = 0x50000, 0x5f000
    names = {404: 'clk_put', 420: 'sdhci_remove_host', 411: 'autosuspend', 414: 'pm_disable', 409: 'clk_disable',
             422: 'clk_unprepare', 393: 'sdhci_free_host', 354: 'free_irq', 368: 'gpio_free'}
    u = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32)
    u.mem_map(text, 0x60000)
    u.mem_write(text, module[0x70:0x70+0x1a00])
    seen = {}
    for i, (off, info) in enumerate(struct.iter_unpack('<II', module[0x8790:0x9490])):
        if 0x1a8 <= off < 0x360 and info & 255:
            at = calls_at + 16*(info >> 8)
            seen.setdefault(info >> 8, []).append(info & 255)
            u.mem_write(text+off, struct.pack('<H', {5: at >> 16, 6: at & 0xffff}[info & 255]))
    assert set(seen) == set(names) and all(v[-1] == 6 for v in seen.values())  # each symbol's HI16s are closed by a LO16
    calls = []
    def call(cpu, address, size, ctx):
        name = names[(address-calls_at)//16]
        calls.append((name, cpu.reg_read(UC_MIPS_REG_A0)))
        if name == 'sdhci_free_host': cpu.mem_write(host, b'\xa5'*0x300)
        for reg in range(UC_MIPS_REG_V0, UC_MIPS_REG_V0+14): cpu.reg_write(reg, 0xdeadbeef)  # caller-saved: v0 to t7
    for n in names:
        u.mem_write(calls_at+16*n, struct.pack('<II', 0x03e00008, 0))
        u.hook_add(UC_HOOK_CODE, call, begin=calls_at+16*n, end=calls_at+16*n)
    def word(at): return struct.unpack('<I', u.mem_read(at, 4))[0]
    def run(listed, gpios):
        """remove, the slot between other and head on the list or on none."""
        calls.clear()
        u.mem_write(host, bytes(0x300))
        node = host+0x214
        u.mem_write(host+0x210, struct.pack('<I', pdata))
        u.mem_write(host+0x21c, struct.pack('<I', 0x77))  # clk_cgu
        for a, b in ([(head, node), (node, other), (other, head)] if listed else [(head, other), (other, head)]):
            u.mem_write(a, struct.pack('<I', b))
            u.mem_write(b+4, struct.pack('<I', a))
        u.mem_write(pdata+0x28, struct.pack('<I', pins))
        u.mem_write(pins, b''.join(struct.pack('<hh', n, 1) for n in gpios))
        u.mem_write(pdev+0x50, struct.pack('<I', host))
        u.reg_write(UC_MIPS_REG_A0, pdev)
        u.reg_write(UC_MIPS_REG_RA, end)
        u.reg_write(UC_MIPS_REG_SP, 0x5eff0)
        u.emu_start(text+0x1a8, end, count=400)
        assert u.reg_read(UC_MIPS_REG_SP) == 0x5eff0 and u.reg_read(UC_MIPS_REG_V0) == 0 == word(pdev+0x50)
        assert (word(head), word(head+4), word(other), word(other+4)) == (other, other, head, head)
        assert u.mem_read(host, 0x300) == b'\xa5'*0x300  # nothing written to the freed host
        assert calls[:6] == [('sdhci_remove_host', host), ('autosuspend', pdev+16), ('pm_disable', pdev+16),
                             ('clk_disable', 0x77), ('clk_unprepare', 0x77), ('sdhci_free_host', host)]
        return calls[6:]
    assert run(True, (-1, -1, -1, -1)) == []  # MSC1, the radio's
    assert run(False, (-1, -1, 12, -1)) == [('gpio_free', 12)]  # MSC2, the card's: its power pin
    assert run(False, (1, 2, 3, 4)) == [('gpio_free', n) for n in (1, 2, 3, 4)]


def packed(image):
    return subprocess.run(['unsquashfs', '-cat', image, 'module_driver/soc_msc.ko'], capture_output=True, check=True).stdout


if __name__ == '__main__':
    stock, ours = packed(sys.argv[1] + '/stock.squashfs'), packed(sys.argv[1] + '/rootfs.squashfs')
    assert len(stock) == len(ours) and stock != ours
    from unicorn import UcError
    try:
        msc_remove(stock)
    except (AssertionError, UcError):
        print('stock: writes to or reads from the freed slot, as expected')
    else:
        sys.exit('stock passes: this test proves nothing')
    msc_remove(ours)
    same = [i for i in range(len(stock)) if stock[i] != ours[i]]
    print(f'ours: passes; {len(same)} bytes differ, from {same[0]:#x} to {same[-1]:#x}')
