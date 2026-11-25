"""Development tool: finds the Unreal Engine 4.27 structures in the running game. It only READS the game's memory.

Everything is found from the data itself (no fixed addresses): the name pool, the object array and, through the engine's
reflection, the offsets of the properties on the way to the local player's position.

    python ue_probe.py            one report
    python ue_probe.py --watch 20 the player's position once a second
"""
import ctypes
import struct
import sys
import time
from ctypes import wintypes

EXE = "Medieval_Dynasty-Win64-Shipping.exe"

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenProcess.restype = wintypes.HANDLE
k32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
k32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD), ("th32ProcessID", wintypes.DWORD),
                ("th32DefaultHeapID", ctypes.c_size_t), ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", wintypes.LONG), ("dwFlags", wintypes.DWORD),
                ("szExeFile", wintypes.WCHAR * 260)]


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD), ("th32ProcessID", wintypes.DWORD),
                ("GlblcntUsage", wintypes.DWORD), ("ProccntUsage", wintypes.DWORD), ("modBaseAddr", ctypes.c_void_p),
                ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE), ("szModule", wintypes.WCHAR * 256),
                ("szExePath", wintypes.WCHAR * 260)]


def snapshot_entries(flags, pid, entry_type, first, next_):
    snap = k32.CreateToolhelp32Snapshot(flags, pid)
    entry = entry_type()
    entry.dwSize = ctypes.sizeof(entry)
    ok = getattr(k32, first)(snap, ctypes.byref(entry))
    while ok:
        yield entry
        ok = getattr(k32, next_)(snap, ctypes.byref(entry))
    k32.CloseHandle(wintypes.HANDLE(snap))


class Game:
    def __init__(self):
        self.pid = next((e.th32ProcessID for e in snapshot_entries(2, 0, PROCESSENTRY32W, "Process32FirstW", "Process32NextW")
                         if e.szExeFile.lower() == EXE.lower()), None)
        if not self.pid:
            sys.exit("the game is not running")
        self.base = next((e.modBaseAddr for e in snapshot_entries(0x18, self.pid, MODULEENTRY32W, "Module32FirstW", "Module32NextW")
                          if e.szModule.lower() == EXE.lower()), None)
        self.handle = k32.OpenProcess(0x0010 | 0x0400, False, self.pid)  # VM_READ | QUERY_INFORMATION
        if not self.handle or not self.base:
            sys.exit("cannot open the game for reading")

    def read(self, address, size):
        if not 0x10000 <= address < 0x7FFFFFFFFFFF:
            return None
        buffer = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t()
        if not k32.ReadProcessMemory(self.handle, address, buffer, size, ctypes.byref(got)) or got.value != size:
            return None
        return buffer.raw

    def unpack(self, address, fmt):
        data = self.read(address, struct.calcsize(fmt))
        return struct.unpack(fmt, data) if data else None

    def ptr(self, address):
        v = self.unpack(address, "<Q")
        return v[0] if v else 0

    def i32(self, address):
        v = self.unpack(address, "<i")
        return v[0] if v else 0

    def section(self, name):
        header = self.read(self.base, 0x1000)
        pe = struct.unpack_from("<I", header, 0x3C)[0]
        count = struct.unpack_from("<H", header, pe + 6)[0]
        table = pe + 24 + struct.unpack_from("<H", header, pe + 20)[0]
        for i in range(count):
            raw, vsize, vaddr = struct.unpack_from("<8sII", header, table + 40 * i)
            if raw.rstrip(b"\0") == name:
                return self.base + vaddr, vsize
        sys.exit("section not found")


class Unreal:
    def __init__(self, game):
        self.g = game
        start, size = game.section(b".data")
        self.data_start = start
        self.data = b""
        for offset in range(0, size, 0x10000):
            n = min(0x10000, size - offset)
            self.data += game.read(start + offset, n) or bytes(n)
        self.name_blocks = self.find_names()
        self.names = {}
        self.chunks, self.count, self.array_address = self.find_objects()
        self.property_cache = {}

    # FNamePool: lock, current block, cursor, then the block pointers. Block 0 starts with "None", "ByteProperty".
    def find_names(self):
        for offset in range(0, len(self.data) - 8, 8):
            p = struct.unpack_from("<Q", self.data, offset)[0]
            if not 0x10000 <= p < 0x7FFFFFFFFFFF or p & 1:
                continue
            head = self.g.read(p, 24)
            if head and head[2:6] == b"None" and head[8:20] == b"ByteProperty":
                return self.data_start + offset
        sys.exit("name pool not found")

    def name(self, index):
        if index not in self.names:
            block = self.g.ptr(self.name_blocks + 8 * (index >> 16))
            entry = block + 2 * (index & 0xFFFF)
            head = self.g.unpack(entry, "<H")
            text = ""
            if block and head:
                wide, length = head[0] & 1, head[0] >> 6
                raw = self.g.read(entry + 2, length * (2 if wide else 1)) if length else b""
                text = (raw or b"").decode("utf-16le" if wide else "latin-1", "replace")
            self.names[index] = text
        return self.names[index]

    # FChunkedFixedUObjectArray: chunks, preallocated, max, num, max chunks, num chunks. Items are 24 bytes, 65536 a chunk,
    # and every object knows its own index: that proves a candidate.
    def find_objects(self):
        for offset in range(0, len(self.data) - 32, 8):
            chunks, _, maximum, num, max_chunks, num_chunks = struct.unpack_from("<QQiiii", self.data, offset)
            if not (0x10000 <= chunks < 0x7FFFFFFFFFFF and 1000 < num <= maximum <= 0x1000000 and 0 < num_chunks <= max_chunks <= 1024):
                continue
            if (num + 0xFFFF) // 0x10000 != num_chunks:
                continue
            first = self.g.ptr(chunks)
            good = 0
            for index in range(1, 40):
                obj = self.g.ptr(first + 24 * index)
                if obj and self.g.i32(obj + 0xC) == index:
                    good += 1
            if good >= 30:
                return chunks, num, self.data_start + offset
        sys.exit("object array not found")

    def objects(self):
        self.count = self.g.i32(self.array_address + 0x14)
        for chunk in range((self.count + 0xFFFF) // 0x10000):
            items = min(0x10000, self.count - chunk * 0x10000)
            data = self.g.read(self.g.ptr(self.chunks + 8 * chunk), 24 * items)
            if data:
                for i in range(items):
                    obj = struct.unpack_from("<Q", data, 24 * i)[0]
                    if obj:
                        yield obj

    # UObject: flags 0x8, index 0xC, class 0x10, name 0x18, outer 0x20
    def object_name(self, obj):
        return self.name(self.g.i32(obj + 0x18)) if obj else ""

    def class_of(self, obj):
        return self.g.ptr(obj + 0x10)

    def class_chain(self, obj):
        cls, chain = self.class_of(obj), []
        while cls and len(chain) < 32:
            chain.append(self.object_name(cls))
            cls = self.g.ptr(cls + 0x40)  # UStruct::SuperStruct
        return chain

    # UStruct::ChildProperties 0x50; FField::Next 0x20, name 0x28; FProperty::Offset_Internal 0x4C
    def offset_of(self, obj, wanted):
        cls = self.class_of(obj)
        key = (cls, wanted)
        if key not in self.property_cache:
            found, walk = None, cls
            while walk and found is None:
                field = self.g.ptr(walk + 0x50)
                for _ in range(4096):
                    if not field:
                        break
                    if self.name(self.g.i32(field + 0x28)) == wanted:
                        found = self.g.i32(field + 0x4C)
                        break
                    field = self.g.ptr(field + 0x20)
                walk = self.g.ptr(walk + 0x40)
            self.property_cache[key] = found
        return self.property_cache[key]

    def member(self, obj, wanted):
        offset = self.offset_of(obj, wanted) if obj else None
        return self.g.ptr(obj + offset) if offset is not None else 0

    def describe(self, obj):
        return f"{self.object_name(obj)} ({self.object_name(self.class_of(obj))})" if obj else "-"

    def find_engine(self):
        for obj in self.objects():
            if not self.object_name(obj).startswith("Default__"):
                chain = self.class_chain(obj)
                if "GameEngine" in chain:
                    return obj
        return 0

    # GameEngine.GameViewport.World.OwningGameInstance.LocalPlayers[0].PlayerController.pawn.RootComponent
    def player_chain(self, engine):
        viewport = self.member(engine, "GameViewport")
        world = self.member(viewport, "World")
        instance = self.member(world, "OwningGameInstance")
        players = self.member(instance, "LocalPlayers")  # TArray: data pointer first
        local = self.g.ptr(players) if players else 0
        controller = self.member(local, "PlayerController")
        pawn = self.member(controller, "AcknowledgedPawn") or self.member(controller, "Pawn")
        root = self.member(pawn, "RootComponent")
        return [("engine", engine), ("viewport", viewport), ("world", world), ("game instance", instance),
                ("local player", local), ("controller", controller), ("pawn", pawn), ("root component", root)]

    def transform(self, root):
        location = self.offset_of(root, "RelativeLocation")
        rotation = self.offset_of(root, "RelativeRotation")
        velocity = self.offset_of(root, "ComponentVelocity")
        return (self.g.unpack(root + location, "<fff"), self.g.unpack(root + rotation, "<fff"),
                self.g.unpack(root + velocity, "<fff") if velocity is not None else None,
                {"RelativeLocation": location, "RelativeRotation": rotation, "ComponentVelocity": velocity})


def main():
    started = time.time()
    unreal = Unreal(Game())
    base = unreal.g.base
    print(f"pid {unreal.g.pid}  module base {base:#x}")
    print(f"name pool blocks at exe+{unreal.name_blocks - base:#x}")
    print(f"object array at exe+{unreal.array_address - base:#x}, {unreal.count} objects")
    print("first names:", [unreal.object_name(o) for _, o in zip(range(5), unreal.objects())])
    engine = unreal.find_engine()
    chain = unreal.player_chain(engine)
    for label, obj in chain:
        print(f"  {label:15} {unreal.describe(obj)}")
    root = chain[-1][1]
    if root:
        location, rotation, velocity, offsets = unreal.transform(root)
        print("offsets", offsets)
        print("location", location, "rotation (pitch, yaw, roll)", rotation, "velocity", velocity)
    print(f"{time.time() - started:.1f} s")
    if len(sys.argv) > 2 and sys.argv[1] == "--watch":
        for _ in range(int(sys.argv[2])):
            time.sleep(1)
            chain = unreal.player_chain(engine)
            root = chain[-1][1]
            if root:
                location, rotation, velocity, _ = unreal.transform(root)
                print(unreal.object_name(chain[2][1]), unreal.object_name(unreal.class_of(chain[6][1])),
                      [round(v) for v in location], "yaw", round(rotation[1]), "vel", velocity and [round(v) for v in velocity])
            else:
                print(unreal.object_name(chain[2][1]), "no pawn")


if __name__ == "__main__":
    main()
