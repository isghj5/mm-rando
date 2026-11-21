#!/usr/bin/env python3
"""
Extract actor/object list data from a decompressed MM randomizer ROM.

Works on .z64 (big-endian) or .n64 (little-endian) files, auto-detected from the
header magic. The ROM must already be decompressed (yaz0-expanded) as produced by
the randomizer's decompressed output; the DMA file table at 0x1A500 is used to
validate addresses and is left as-is by the randomizer.

Layout reference (MM decomp / cloudmodding wiki):
  - DMA file table: 0x1A500, entries of 16 bytes: addr, end, cmp_addr, cmp_end
  - Scene table:    0xC5A1E0, 16 bytes per scene, first u32 = scene file addr
    (table index == the C# Scene enum value, e.g. TerminaField = 0x2A)
  - Scene file headers: 8 bytes each: [cmd, count, pad, pad, addr(u32)]
      cmd 0x04 = room (map) file list   cmd 0x0E = doors   cmd 0x14 = end
  - Room file headers: 8 bytes each:
      cmd 0x01 = actor list (count + addr)   cmd 0x0B = object list
      cmd 0x14 = end
  - Actor record (16 bytes): id|flags(u16), pos x/y/z (s16), rot x/y/z (s16), variant(u16)
      rotation short: bits 15-7 = angle (1 unit = 1 degree), bits 6-0 = flags
        (spawn time flags, cutscene index, switch/param storage depending on actor)
      id flags: 0x8000/0x4000/0x2000 = raw (no-convert) X/Y/Z rotation, 0x1000 = unused here

Usage:
  python tools/extract_scene_actors.py <rom.z64> <scene> [--map N] [--range START END]
                                       [--objects] [--dma N]

  scene : scene name (e.g. TerminaField) or table index (0x2A / 42)
  --map : room index to dump (default: all rooms)
  --range : actor index range to dump (default: 0 to end)
  --objects : also dump the object list per room
  --dma : skip the scene table, use this DMA index directly as the scene file

Examples:
  python tools/extract_scene_actors.py decompressed_crooked.z64 TerminaField --map 0 --range 95 165
  python tools/extract_scene_actors.py decompressed_crooked.z64 0x2A --objects
"""

import struct
import sys

DMA_TABLE = 0x1A500
SCENE_TABLE = 0xC5A1E0

# C# Scene enum value -> name (MMR.Randomizer/GameObjects/Scene.cs)
SCENES = {
    0x00: "MayorsResidence", 0x01: "MajorasLair", 0x02: "PotionShop", 0x03: "RanchBuildings",
    0x04: "HoneyDarling", 0x05: "BeneathGraveyard", 0x06: "SouthernSwampClear", 0x07: "CuriosityShop",
    0x0A: "Grottos", 0x0E: "SPOT00", 0x10: "IkanaCanyon", 0x11: "PiratesFortress",
    0x12: "MilkBar", 0x13: "StoneTowerTemple", 0x14: "TreasureChestShop", 0x15: "InvertedStoneTowerTemple",
    0x16: "ClockTowerRoof", 0x17: "BeforeThePortalToTermina", 0x18: "WoodfallTemple",
    0x19: "PathToMountainVillage", 0x1A: "IkanaCastle", 0x1B: "DekuPlayground", 0x1C: "OdolwasLair",
    0x1D: "TownShootingGallery", 0x1E: "SnowheadTemple", 0x1F: "MilkRoad", 0x20: "PiratesFortressRooms",
    0x21: "SwampShootingGallery", 0x22: "PinnacleRock", 0x23: "FairyFountain", 0x24: "SwampSpiderHouse",
    0x25: "OceanSpiderHouse", 0x26: "AstralObservatory", 0x27: "DekuTrial", 0x28: "DekuPalace",
    0x29: "MountainSmithy", 0x2A: "TerminaField", 0x2B: "PostOffice", 0x2C: "MarineLab",
    0x2D: "DampesHouse", 0x2F: "GoronShrine", 0x30: "ZoraHall", 0x31: "TradingPost",
    0x32: "RomaniRanch", 0x33: "TwinmoldsLair", 0x34: "GreatBayCoast", 0x35: "ZoraCape",
    0x36: "LotteryShop", 0x38: "PiratesFortressExterior", 0x39: "FishermansHut", 0x3A: "GoronShop",
    0x3B: "DekuKingChamber", 0x3C: "GoronTrial", 0x3D: "RoadToSouthernSwamp", 0x3E: "DoggyRacetrack",
    0x3F: "CuccoShack", 0x40: "IkanaGraveyard", 0x41: "GohtsLair", 0x42: "SouthernSwamp",
    0x43: "Woodfall", 0x44: "ZoraTrial", 0x45: "GoronVillageSpring", 0x46: "GreatBayTemple",
    0x47: "WaterfallRapids", 0x48: "BeneathTheWell", 0x49: "ZoraHallRooms", 0x4A: "GoronVillage",
    0x4B: "GoronGrave", 0x4C: "SakonsHideout", 0x4D: "MountainVillage", 0x4E: "PoeHut",
    0x4F: "DekuShrine", 0x50: "RoadToIkana", 0x51: "SwordsmansSchool", 0x52: "MusicBoxHouse",
    0x53: "IgosDuIkanasLair", 0x54: "TouristCenter", 0x55: "StoneTower", 0x56: "InvertedStoneTower",
    0x57: "MountainVillageSpring", 0x58: "PathToSnowhead", 0x59: "Snowhead", 0x5A: "TwinIslands",
    0x5B: "TwinIslandsSpring", 0x5C: "GyorgsLair", 0x5D: "SecretShrine", 0x5E: "StockPotInn",
    0x5F: "GreatBayCutscene", 0x60: "ClockTowerInterior", 0x61: "WoodsOfMystery", 0x62: "LostWoods",
    0x63: "LinkTrial", 0x64: "TheMoon", 0x65: "BombShop", 0x66: "GiantsChamber",
    0x67: "GormanRaceTrack", 0x68: "GoronRacetrack", 0x69: "EastClockTown", 0x6A: "WestClockTown",
    0x6B: "NorthClockTown", 0x6C: "SouthClockTown", 0x6D: "LaundryPool",
}


class Rom:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        magic = self.data[:4]
        if magic[0] == 0x80:  # .z64
            self.big = True
        elif magic[0] == 0x00 and magic[3] in (0x32, 0x36):  # .n64 starts 00 00 00 00 ... "N64"
            self.big = False
        else:
            # fallback: assume .z64
            self.big = True
        self.byteorder = ">" if self.big else "<"

    def u16(self, o):
        return struct.unpack_from(self.byteorder + "H", self.data, o)[0]

    def s16(self, o):
        return struct.unpack_from(self.byteorder + "h", self.data, o)[0]

    def u32(self, o):
        return struct.unpack_from(self.byteorder + "I", self.data, o)[0]

    def s32(self, o):
        return struct.unpack_from(self.byteorder + "i", self.data, o)[0]

    def u24(self, o):
        return self.u32(o) & 0xFFFFFF

    def dma_files(self):
        files = []
        i = 0
        while True:
            addr = self.s32(DMA_TABLE + i * 16)
            end = self.s32(DMA_TABLE + i * 16 + 4)
            if addr == end:
                break
            files.append((addr, end))
            i += 1
        return files

    def scene_table(self):
        entries = []
        i = 0
        while True:
            a = self.u24(SCENE_TABLE + i)
            if a == 0 or a > 0x4000000:
                break
            entries.append(a)
            i += 16
        return entries

    def walk_headers(self, addr):
        """Yield (cmd, count, addr) for each 8-byte header entry until 0x14."""
        k = addr
        while True:
            cmd = self.data[k]
            count = self.data[k + 1]
            a = self.u24(k + 4)
            yield cmd, count, a
            if cmd == 0x14:
                break
            k += 8


def find_scene_index(name):
    name = name.strip().lower()
    for idx, n in SCENES.items():
        if n.lower() == name:
            return idx
    try:
        return int(name, 0)
    except ValueError:
        raise SystemExit(f"unknown scene '{name}'")
def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        raise SystemExit(1)

    rom_path = args[0]
    scene_arg = args[1]
    rest = args[2:]

    map_idx = None
    start, end = 0, None
    dump_objects = False
    dma_idx = None
    i = 0
    while i < len(rest):
        if rest[i] == "--map":
            map_idx = int(rest[i + 1], 0)
            i += 2
        elif rest[i] == "--range":
            start = int(rest[i + 1], 0)
            end = int(rest[i + 2], 0)
            i += 3
        elif rest[i] == "--objects":
            dump_objects = True
            i += 1
        elif rest[i] == "--dma":
            dma_idx = int(rest[i + 1], 0)
            i += 2
        else:
            raise SystemExit(f"unknown arg {rest[i]}")

    rom = Rom(rom_path)
    print(f"# rom: {rom_path} ({len(rom.data):#x} bytes, {'big' if rom.big else 'little'}-endian)")

    files = rom.dma_files()
    scene_addrs = rom.scene_table()

    if dma_idx is not None:
        scene_addr = files[dma_idx][0]
        scene_idx = None
        for idx, a in enumerate(scene_addrs):
            if a == scene_addr:
                scene_idx = idx
                break
    else:
        scene_idx = find_scene_index(scene_arg)
        if scene_idx >= len(scene_addrs):
            raise SystemExit(f"scene index {scene_idx:#x} out of range (table has {len(scene_addrs)} entries)")
        scene_addr = scene_addrs[scene_idx]

    scene_name = SCENES.get(scene_idx, "?") if scene_idx is not None else "?"
    if scene_idx is not None:
        print(f"# scene: {scene_name} (table index {scene_idx:#x}) file @ {scene_addr:#x}")
    else:
        print(f"# scene file @ {scene_addr:#x} (dma {dma_idx})")

    # room list from scene headers
    rooms = None
    scene_actor = None  # (count, addr) if the scene file itself holds an actor list
    for cmd, count, a in rom.walk_headers(scene_addr):
        if cmd == 0x04:
            rooms = [rom.u24(a + j * 8) for j in range(count)]
            break
        if cmd == 0x01:
            scene_actor = (count, a)

    room_addrs = []
    if rooms:
        room_addrs = [(j, a) for j, a in enumerate(rooms)]
    elif scene_actor:
        room_addrs = [(0, scene_addr)]  # single-room scene, actor list embedded
    else:
        raise SystemExit("no rooms or actor list found in scene file")

    for ridx, raddr in room_addrs:
        if map_idx is not None and ridx != map_idx:
            continue
        actors = None
        objects = None
        for cmd, count, a in rom.walk_headers(raddr):
            if cmd == 0x01:
                actors = (count, a)
            elif cmd == 0x0B:
                objects = (count, a)
        print(f"\n=== map {ridx} @ {raddr:#x} ===")
        if actors is not None:
            count, addr = actors
            if end is None:
                end = count
            print(f"actor list: {count} actors @ {addr:#x}")
            for n in range(start, min(end, count)):
                o = addr + n * 16
                ident = rom.u16(o)
                pos = (rom.s16(o + 2), rom.s16(o + 4), rom.s16(o + 6))
                rx, ry, rz = (rom.s16(o + 8), rom.s16(o + 10), rom.s16(o + 12))
                var = rom.u16(o + 14)

                def dec(v):
                    v &= 0xFFFF
                    return (v >> 7, v & 0x7F)

                xdeg, xfl = dec(rx)
                ydeg, yfl = dec(ry)
                zdeg, zfl = dec(rz)
                print(f"  n[{n:03d}] id=0x{ident:04X} "
                      f"pos=({pos[0]:7d},{pos[1]:7d},{pos[2]:7d}) "
                      f"rot=({rx & 0xFFFF:04X},{ry & 0xFFFF:04X},{rz & 0xFFFF:04X}) "
                      f"[deg {xdeg:3d},{ydeg:3d},{zdeg:3d} | flags {xfl:02X},{yfl:02X},{zfl:02X}] "
                      f"var=0x{var:04X}")
            end = None  # reset for next map when --range was given
        if dump_objects and objects is not None:
            count, addr = objects
            objs = [rom.u16(addr + j * 2) for j in range(count)]
            print(f"object list ({count}): " + " ".join(f"0x{o:03X}" for o in objs))


if __name__ == "__main__":
    main()
