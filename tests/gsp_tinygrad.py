# tests/gsp_tinygrad.py TINYGRAD LIBFAKECARD FIRMWARE-DIR LOG: tinygrad's own start of a GB20x (tinygrad/runtime/support/nv)
# on the card of tests/fakecard.c, with the firmware in a directory; what the card was told goes to LOG, for
# `t_gsp compare`. tests/gsp_compare.sh runs it.
import ctypes, mmap, pathlib, sys
grad, lib, fw, log = sys.argv[1:]
sys.path.insert(0, grad)
from tinygrad.runtime.support.memory import MMIOInterface
from tinygrad.runtime.support.nv import ip
from tinygrad.runtime.support.nv.nvdev import NVDev
from tinygrad.runtime.autogen import nv_570 as nv_gpu, pci

c = ctypes.CDLL(lib)
P, U = ctypes.c_void_p, ctypes.c_uint32
c.fake_new.restype = c.fake_dma.restype = P
c.fake_rd.restype = c.fake_cfg.restype = U
c.fake_rd.argtypes, c.fake_wr.argtypes, c.fake_cfg.argtypes = [P, U], [P, U, U], [P, U, U]
c.fake_master.argtypes, c.fake_reset.argtypes = [P, ctypes.c_int], [P]
c.fake_dma.argtypes = [P, ctypes.c_size_t, ctypes.c_int, ctypes.POINTER(ctypes.c_uint64)]
c.fake_get.argtypes, c.fake_log.argtypes = [P, ctypes.c_char_p], [P, ctypes.c_char_p]
card = c.fake_new()
c.fake_log(card, log.encode())

class Regs:
    nbytes = 16 << 20
    def __getitem__(self, i): return c.fake_rd(card, i * 4)
    def __setitem__(self, i, v): c.fake_wr(card, i * 4, v)

class Card:
    pcibus = "0000:01:00.0"
    def __init__(self): # BAR1: a small window, so that everything is in system memory
        self.window = mmap.mmap(-1, 256 << 20)
        self.vram = MMIOInterface(ctypes.addressof(ctypes.c_char.from_buffer(self.window)), 256 << 20)
        self.command = 0
    def map_bar(self, bar, off=0, addr=0, size=None, fmt='B'): return Regs() if bar == 0 else self.vram
    def bar_info(self, bar): return {0: 0xf4000000, 1: 0x6000000000, 3: 0x6400000000}[bar], 1 << 24
    def read_config(self, off, n): return self.command if off == pci.PCI_COMMAND else c.fake_cfg(card, off, n)
    def write_config_flush(self, off, v, n):
        assert off == pci.PCI_COMMAND
        self.command = v
        c.fake_master(card, bool(v & pci.PCI_COMMAND_MASTER))
    def reset(self): c.fake_reset(card)
    def alloc_sysmem(self, size, vaddr=0, contiguous=False):
        n = (size + 4095) // 4096
        page = (ctypes.c_uint64 * n)()
        return MMIOInterface(c.fake_dma(card, n * 4096, 1, page), n * 4096), list(page)

ip.fetch_nv_fw = lambda arch, name, sha256: next(pathlib.Path(fw).glob(name.split("-")[0] + "-*.bin")).read_bytes()

def objects(self): # the first of what init_golden_image does; the rest is about channels
    self.rpc_rm_alloc(hParent=0, hClass=0, params=nv_gpu.NV0000_ALLOC_PARAMETERS())
    dev = self.rpc_rm_alloc(hParent=self.priv_root, hClass=nv_gpu.NV01_DEVICE_0, params=nv_gpu.NV0080_ALLOC_PARAMETERS(hClientShare=self.priv_root))
    sub = self.rpc_rm_alloc(hParent=dev, hClass=nv_gpu.NV20_SUBDEVICE_0, params=nv_gpu.NV2080_ALLOC_PARAMETERS())
    info = self.rpc_rm_control(sub, nv_gpu.NV2080_CTRL_CMD_FIFO_GET_DEVICE_INFO_TABLE, nv_gpu.NV2080_CTRL_FIFO_GET_DEVICE_INFO_TABLE_PARAMS())
    assert info.numEntries == 2
ip.NV_GSP.init_golden_image = objects

NVDev(Card()).fini()
c.fake_log(card, None)
sys.exit(c.fake_get(card, b"bad") != 0)
