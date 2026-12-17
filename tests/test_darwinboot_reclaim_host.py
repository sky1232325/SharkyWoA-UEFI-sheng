#!/usr/bin/env python3
"""Host ASan+UBSan qualification suite for DarwinBoot Strategy A macOS RAM reclaim.

Exercises the exact EDK2 headers (MemoryWindow.h + LoaderInputs.h) inside a native
clang -fsanitize=address,undefined -Wall -Wextra -Werror binary, plus end-to-end
integration against the untouched MemoryMapLib.c memory map across 8/12/16 GiB SKUs.
"""
from __future__ import annotations

import json
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
DARWINBOOT_DIR = REPO_ROOT / "ThirdParty" / "DarwinBootPkg" / "Driver"
MM_DIR = REPO_ROOT / "Library" / "MemoryMapLib"
INC_DIR = REPO_ROOT / "Include"

# EFI_MEMORY_TYPE constants matching MdePkg/Include/Uefi/UefiMultiPhase.h
EFI_RESERVED = 0
EFI_LOADER_CODE = 1
EFI_LOADER_DATA = 2
EFI_BS_CODE = 3
EFI_BS_DATA = 4
EFI_RT_CODE = 5
EFI_RT_DATA = 6
EFI_CONV = 7
EFI_UNUSABLE = 8
EFI_ACPI_RECLAIM = 9
EFI_ACPI_NVS = 10
EFI_MMIO = 11

EFI_MEMORY_RUNTIME = 0x8000000000000000


def build_fdt(
    memory_ranges,
    reserved_nodes,
    memreserve=(),
    initrd=None,
    mpss_status: str | None = "disabled",
    extra_memory_nodes=None,
    extra_root_nodes=None,
    root_cells=(2, 2),
    res_cells=(2, 2),
    include_reserved_node=True,
    reg_before_device_type=False,
    initrd_32bit=False,
) -> bytes:
    strings = bytearray()
    str_off: dict[str, int] = {}

    def add_str(s: str) -> int:
        if s not in str_off:
            str_off[s] = len(strings)
            strings.extend(s.encode("ascii") + b"\x00")
        return str_off[s]

    dt = bytearray()

    def begin_node(name: str) -> None:
        dt.extend(struct.pack(">I", 1))
        dt.extend(name.encode("ascii") + b"\x00")
        while len(dt) % 4:
            dt.append(0)

    def end_node() -> None:
        dt.extend(struct.pack(">I", 2))

    def prop(name: str, val: bytes) -> None:
        dt.extend(struct.pack(">III", 3, len(val), add_str(name)))
        dt.extend(val)
        while len(dt) % 4:
            dt.append(0)

    begin_node("")
    if root_cells[0] is not None:
        prop("#address-cells", struct.pack(">I", root_cells[0]))
    if root_cells[1] is not None:
        prop("#size-cells", struct.pack(">I", root_cells[1]))

    for node_name, node_props in (extra_root_nodes or []):
        begin_node(node_name)
        for pname, pval in node_props:
            prop(pname, pval)
        end_node()

    for node_name, node_ranges, status in (extra_memory_nodes or []):
        begin_node(node_name)
        if reg_before_device_type:
            prop("reg", b"".join(struct.pack(">QQ", b, s) for b, s in node_ranges))
            prop("device_type", b"memory\x00")
        else:
            prop("device_type", b"memory\x00")
            prop("reg", b"".join(struct.pack(">QQ", b, s) for b, s in node_ranges))
        if status is not None:
            prop("status", status.encode("ascii") + b"\x00")
        end_node()

    if memory_ranges is not None:
        begin_node("memory")
        if reg_before_device_type:
            prop("reg", b"".join(struct.pack(">QQ", b, s) for b, s in memory_ranges))
            prop("device_type", b"memory\x00")
        else:
            prop("device_type", b"memory\x00")
            prop("reg", b"".join(struct.pack(">QQ", b, s) for b, s in memory_ranges))
        end_node()

    begin_node("chosen")
    if initrd is not None:
        fmt = ">I" if initrd_32bit else ">Q"
        if initrd[0] is not None:
            prop("linux,initrd-start", struct.pack(fmt, initrd[0]))
        if initrd[1] is not None:
            prop("linux,initrd-end", struct.pack(fmt, initrd[1]))
    end_node()

    if include_reserved_node:
        begin_node("reserved-memory")
        if res_cells[0] is not None:
            prop("#address-cells", struct.pack(">I", res_cells[0]))
        if res_cells[1] is not None:
            prop("#size-cells", struct.pack(">I", res_cells[1]))
        for name, ranges, status in reserved_nodes:
            begin_node(name)
            if ranges is not None:
                prop("reg", b"".join(struct.pack(">QQ", b, s) for b, s in ranges))
            if status is not None:
                prop("status", status.encode("ascii") + b"\x00")
            end_node()
        if mpss_status is not None:
            begin_node("mpss_region@89800000")
            prop("reg", struct.pack(">QQ", 0x89800000, 0x10800000))
            prop("status", mpss_status.encode("ascii") + b"\x00")
            end_node()
        end_node()

    end_node()
    dt.extend(struct.pack(">I", 9))

    rsv = b"".join(struct.pack(">QQ", b, s) for b, s in memreserve) + struct.pack(">QQ", 0, 0)
    off_rsv = 40
    off_struct = off_rsv + len(rsv)
    off_strings = off_struct + len(dt)
    total = off_strings + len(strings)
    hdr = struct.pack(
        ">IIIIIIIIII",
        0xD00DFEED, total, off_struct, off_strings, off_rsv,
        17, 16, 0, len(strings), len(dt),
    )
    return bytes(hdr + rsv + dt + strings)


def build_adt_node(props: list[tuple[str, bytes, bool]], children: list[bytes]) -> bytes:
    """Build a flattened Apple Device Tree (ADT) node."""
    out = bytearray(struct.pack("<II", len(props), len(children)))
    for name, val, template_flag in props:
        raw_name = name.encode("ascii")
        assert len(raw_name) < 32
        padded_name = raw_name + b"\x00" * (32 - len(raw_name))
        plen = len(val) | (0x80000000 if template_flag else 0)
        out.extend(padded_name)
        out.extend(struct.pack("<I", plen))
        out.extend(val)
        while len(out) % 4:
            out.append(0)
    for child in children:
        out.extend(child)
    return bytes(out)


def build_adt(
    kept_pairs: list[tuple[int, int]] | None,
    *,
    name_after_kept: bool = False,
    template_flag: bool = False,
    decoy_node_pairs: list[tuple[int, int]] | None = None,
    extra_chosen: bool = False,
    raw_kept_bytes: bytes | None = None,
) -> bytes:
    chosen_props: list[tuple[str, bytes, bool]] = []
    if not name_after_kept:
        chosen_props.append(("name", b"chosen\x00", False))
    if raw_kept_bytes is not None:
        chosen_props.append(("darwinboot-memory-outside-kept", raw_kept_bytes, template_flag))
    elif kept_pairs is not None:
        val = b"".join(struct.pack("<QQ", b, s) for b, s in kept_pairs)
        chosen_props.append(("darwinboot-memory-outside-kept", val, template_flag))
    if name_after_kept:
        chosen_props.append(("name", b"chosen\x00", False))

    children = []
    # Decoy sibling node with children before /chosen to verify recursive ADT walk
    if decoy_node_pairs is not None:
        decoy_val = b"".join(struct.pack("<QQ", b, s) for b, s in decoy_node_pairs)
        grandchild = build_adt_node([("name", b"sub0\x00", False)], [])
        decoy = build_adt_node(
            [("name", b"cpus\x00", False), ("darwinboot-memory-outside-kept", decoy_val, False)],
            [grandchild],
        )
        children.append(decoy)

    children.append(build_adt_node(chosen_props, []))
    if extra_chosen:
        children.append(build_adt_node(chosen_props, []))

    return build_adt_node([("name", b"device-tree\x00", False)], children)


C_RUNNER = r"""
#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef int32_t  INT32;
typedef int64_t  INT64;
typedef size_t   UINTN;
typedef char     CHAR8;
typedef int      BOOLEAN;
typedef void     VOID;
typedef uint64_t EFI_PHYSICAL_ADDRESS;
typedef uint64_t EFI_VIRTUAL_ADDRESS;

#define STATIC static
#define CONST  const
#define TRUE   1
#define FALSE  0
#define MAX_UINT64 UINT64_MAX
#define EFI_PAGE_SIZE 0x1000ULL
#define SIZE_16KB     0x4000ULL
#define SIZE_64KB     0x10000ULL
#define SIZE_1MB      0x100000ULL
#define SIZE_2MB      0x200000ULL
#define SIZE_32MB     0x2000000ULL

typedef enum {
  EfiReservedMemoryType      = 0,
  EfiLoaderCode              = 1,
  EfiLoaderData              = 2,
  EfiBootServicesCode        = 3,
  EfiBootServicesData        = 4,
  EfiRuntimeServicesCode     = 5,
  EfiRuntimeServicesData     = 6,
  EfiConventionalMemory      = 7,
  EfiUnusableMemory          = 8,
  EfiACPIReclaimMemory       = 9,
  EfiACPIMemoryNVS           = 10,
  EfiMemoryMappedIO          = 11,
  EfiMemoryMappedIOPortSpace = 12,
  EfiPalCode                 = 13,
  EfiPersistentMemory        = 14
} EFI_MEMORY_TYPE;

typedef struct {
  UINT32                Type;
  EFI_PHYSICAL_ADDRESS  PhysicalStart;
  EFI_VIRTUAL_ADDRESS   VirtualStart;
  UINT64                NumberOfPages;
  UINT64                Attribute;
} EFI_MEMORY_DESCRIPTOR;

static inline UINT16 ReadUnaligned16(CONST UINT16 *p) { UINT16 v; memcpy(&v, p, 2); return v; }
static inline UINT64 ReadUnaligned64(CONST UINT64 *p) { UINT64 v; memcpy(&v, p, 8); return v; }
static inline UINT32 WriteUnaligned32(UINT32 *p, UINT32 v) { memcpy(p, &v, 4); return v; }
static inline UINT64 WriteUnaligned64(UINT64 *p, UINT64 v) { memcpy(p, &v, 8); return v; }
static inline VOID *ZeroMem(VOID *d, UINTN n) { return memset(d, 0, n); }
static inline INT32 CompareMem(CONST VOID *a, CONST VOID *b, UINTN n) { return memcmp(a, b, n); }

#include "LoaderInputs.h"

/* Suppress -Wunused-function only for helpers from LoaderInputs.h/MemoryWindow.h not called directly here. */
static void keep_unused_refs(void) {
  (void)DarwinHobValue;
  (void)DarwinHobListSize;
  (void)DarwinHobScanSize;
  (void)DarwinDescribeInputs;
  (void)DarwinReleaseOutsidePayload;
  (void)DarwinWriteInputs;
  (void)DarwinPackedFatGeometry;
  (void)DarwinPackedFatChunk;
  (void)DarwinFdtUnusedPil;
  (void)DarwinReleaseOutsideReservedRanges;
  (void)DarwinWindowExclusions;
  (void)DarwinWindowStart;
  (void)DarwinDynamicHighWindowSize;
  (void)DarwinOutsideRanges;
}

static UINT8 *read_file_all(const char *path, size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz < 0) { fclose(f); exit(2); }
  UINT8 *buf = (UINT8 *)malloc((size_t)(sz ? sz : 1));
  assert(buf != NULL);
  if (sz > 0) {
    size_t n = fread(buf, 1, (size_t)sz, f);
    assert(n == (size_t)sz);
  }
  fclose(f);
  *out_len = (size_t)sz;
  return buf;
}

/* Command line modes:
 *   allow-bs <req> <payload_sz> <logical> <has_initrd>
 *   adt-kept <adt_file> <max_out>
 *   fdt-reclaim <fdt_file> <fdt_base_hex> <extra_file_or_dash> <max_out>
 *   bootarg <cmdline> <token>
 *   pipeline <fdt_file> <fdt_base_hex> <adt_file> <map_bin> <stride> <cap_descs>
 *            <win_base_hex> <win_size_hex> <outside_bs> <fdt_reclaim_en> <splash_en>
 *            <video_base_hex> <video_bytes_hex> <unreleased_bin_or_dash>
 */
int main(int argc, char **argv) {
  (void)keep_unused_refs;
  if (argc < 2) return 2;

  if (strcmp(argv[1], "allow-bs") == 0) {
    assert(argc == 6);
    BOOLEAN req = atoi(argv[2]) != 0;
    UINT64 psz = strtoull(argv[3], NULL, 0);
    BOOLEAN logical = atoi(argv[4]) != 0;
    BOOLEAN initrd = atoi(argv[5]) != 0;
    printf("%d\n", DarwinAllowOutsideBootServices(req, psz, logical, initrd) ? 1 : 0);
    return 0;
  }

  if (strcmp(argv[1], "bootarg") == 0) {
    assert(argc == 4);
    printf("%d\n", DarwinBootArgDisabled(argv[2], argv[3]) ? 1 : 0);
    return 0;
  }

  if (strcmp(argv[1], "adt-kept") == 0) {
    assert(argc == 4);
    size_t sz = 0;
    UINT8 *tree = NULL;
    if (strcmp(argv[2], "-") != 0) {
      tree = read_file_all(argv[2], &sz);
    }
    UINTN max_out = (UINTN)strtoull(argv[3], NULL, 0);
    DARWIN_PHYS_RANGE *out = max_out ? (DARWIN_PHYS_RANGE *)calloc(max_out, sizeof(*out)) : NULL;
    UINTN cnt = DarwinAdtFindOutsideKept(tree, sz, out, max_out);
    printf("{\"count\":%zu,\"ranges\":[", cnt);
    for (UINTN i = 0; i < cnt; i++) {
      printf("%s[%" PRIu64 ",%" PRIu64 "]", i ? "," : "", out[i].Base, out[i].Size);
    }
    printf("]}\n");
    free(out);
    free(tree);
    return 0;
  }

  if (strcmp(argv[1], "fdt-reclaim") == 0) {
    assert(argc == 6);
    size_t fdt_sz = 0;
    UINT8 *fdt = NULL;
    if (strcmp(argv[2], "-") != 0) {
      fdt = read_file_all(argv[2], &fdt_sz);
    }
    UINT64 fdt_base = strtoull(argv[3], NULL, 0);
    DARWIN_PHYS_RANGE *extra = NULL;
    UINTN extra_cnt = 0;
    if (strcmp(argv[4], "-") != 0) {
      size_t esz = 0;
      UINT8 *ebuf = read_file_all(argv[4], &esz);
      assert((esz % 16) == 0);
      extra_cnt = esz / 16;
      extra = (DARWIN_PHYS_RANGE *)calloc(extra_cnt ? extra_cnt : 1, sizeof(*extra));
      for (UINTN i = 0; i < extra_cnt; i++) {
        extra[i].Base = ReadUnaligned64((CONST UINT64 *)(ebuf + i * 16));
        extra[i].Size = ReadUnaligned64((CONST UINT64 *)(ebuf + i * 16 + 8));
      }
      free(ebuf);
    }
    UINTN max_out = (UINTN)strtoull(argv[5], NULL, 0);
    DARWIN_PHYS_RANGE *out = max_out ? (DARWIN_PHYS_RANGE *)calloc(max_out, sizeof(*out)) : NULL;
    UINTN cnt = DarwinFdtShengReclaimRanges(fdt, fdt_base, extra, extra_cnt, out, max_out);
    printf("{\"count\":%zu,\"ranges\":[", cnt);
    for (UINTN i = 0; i < cnt; i++) {
      printf("%s[%" PRIu64 ",%" PRIu64 "]", i ? "," : "", out[i].Base, out[i].Size);
    }
    printf("]}\n");
    free(out);
    free(extra);
    free(fdt);
    return 0;
  }

  if (strcmp(argv[1], "pipeline") == 0) {
    assert(argc == 16);
    size_t fdt_sz = 0, adt_sz = 0, map_raw_sz = 0;
    UINT8 *fdt = strcmp(argv[2], "-") ? read_file_all(argv[2], &fdt_sz) : NULL;
    UINT64 fdt_base = strtoull(argv[3], NULL, 0);
    UINT8 *adt = strcmp(argv[4], "-") ? read_file_all(argv[4], &adt_sz) : NULL;
    UINT8 *map_raw = read_file_all(argv[5], &map_raw_sz);
    UINTN stride = (UINTN)strtoull(argv[6], NULL, 0);
    UINTN cap_descs = (UINTN)strtoull(argv[7], NULL, 0);
    UINT64 win_base = strtoull(argv[8], NULL, 0);
    UINT64 win_size = strtoull(argv[9], NULL, 0);
    BOOLEAN outside_bs = atoi(argv[10]) != 0;
    BOOLEAN fdt_reclaim_en = atoi(argv[11]) != 0;
    BOOLEAN splash_en = atoi(argv[12]) != 0;
    UINT64 video_base = strtoull(argv[13], NULL, 0);
    UINT64 video_bytes = strtoull(argv[14], NULL, 0);

    DARWIN_PHYS_RANGE unreleased[8];
    UINTN unreleased_cnt = 0;
    if (strcmp(argv[15], "-") != 0) {
      size_t usz = 0;
      UINT8 *ubuf = read_file_all(argv[15], &usz);
      assert((usz % 16) == 0 && (usz / 16) <= 8);
      unreleased_cnt = usz / 16;
      for (UINTN i = 0; i < unreleased_cnt; i++) {
        unreleased[i].Base = ReadUnaligned64((CONST UINT64 *)(ubuf + i * 16));
        unreleased[i].Size = ReadUnaligned64((CONST UINT64 *)(ubuf + i * 16 + 8));
      }
      free(ubuf);
    }

    assert(stride >= sizeof(EFI_MEMORY_DESCRIPTOR));
    assert((map_raw_sz % 32) == 0);
    UINTN init_descs = map_raw_sz / 32;
    assert(cap_descs >= init_descs);
    UINTN capacity = cap_descs * stride;
    UINT8 *map = (UINT8 *)calloc(capacity ? capacity : 1, 1);
    assert(map != NULL);
    for (UINTN i = 0; i < init_descs; i++) {
      EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(map + i * stride);
      d->Type          = (UINT32)ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 0));
      d->PhysicalStart = ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 8));
      d->NumberOfPages = ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 16));
      d->Attribute     = ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 24));
    }
    UINTN map_size = init_descs * stride;

    DARWIN_PHYS_RANGE kept[DARWIN_OUTSIDE_KEPT_MAX];
    UINTN kept_cnt = adt ? DarwinAdtFindOutsideKept(adt, adt_sz, kept, DARWIN_OUTSIDE_KEPT_MAX) : 0;

    BOOLEAN has_fdt_initrd = FALSE;
    if (fdt) {
      UINT64 initrd_s = 0, initrd_e = 0;
      has_fdt_initrd = DarwinFdtInitrd(fdt, &initrd_s, &initrd_e);
    }

    DARWIN_PHYS_RANGE ex[8 + DARWIN_OUTSIDE_KEPT_MAX];
    UINTN ex_cnt = 0;
    for (UINTN i = 0; i < unreleased_cnt; i++) ex[ex_cnt++] = unreleased[i];
    for (UINTN i = 0; i < kept_cnt; i++) ex[ex_cnt++] = kept[i];

    UINT64 splash_bytes = 0;
    if (splash_en && fdt) {
      splash_bytes = DarwinReleaseOutsideSplashTail(
          map, &map_size, capacity, stride, win_base, win_size, fdt, video_base, video_bytes, SIZE_2MB);
    }

    DARWIN_PHYS_RANGE fdt_reclaim[32];
    UINTN fdt_reclaim_cnt = 0;
    UINT64 fdt_reclaim_bytes = 0;
    if (fdt_reclaim_en && fdt) {
      fdt_reclaim_cnt = DarwinFdtShengReclaimRanges(fdt, fdt_base, ex, ex_cnt, fdt_reclaim, 32);
      if (fdt_reclaim_cnt != 0) {
        fdt_reclaim_bytes = DarwinReleaseOutsideShengFdtReclaim(
            map, &map_size, capacity, stride, win_base, win_size, fdt_reclaim, fdt_reclaim_cnt);
      }
    }

    UINT8 table[16 * 16] __attribute__((aligned(8)));
    memset(table, 0, sizeof(table));
    UINT64 outside_bytes = 0;
    UINTN outside_cnt = DarwinOutsideRangesEx(
        map, map_size, stride, win_base, win_size,
        outside_bs ? SIZE_16KB : SIZE_64KB,
        outside_bs ? SIZE_16KB : SIZE_1MB,
        outside_bs,
        ex, ex_cnt,
        table, 16, &outside_bytes);

    printf("{\"kept_cnt\":%zu,\"has_fdt_initrd\":%d,\"splash_bytes\":%" PRIu64 ",\"fdt_reclaim_cnt\":%zu,"
           "\"fdt_reclaim_bytes\":%" PRIu64 ",\"map_descs\":%zu,"
           "\"outside_cnt\":%zu,\"outside_bytes\":%" PRIu64 ",\"outside\":[",
           kept_cnt, has_fdt_initrd ? 1 : 0, splash_bytes, fdt_reclaim_cnt, fdt_reclaim_bytes, map_size / stride,
           outside_cnt, outside_bytes);
    for (UINTN i = 0; i < outside_cnt; i++) {
      UINT64 b = DarwinRangeBase(table, i);
      UINT64 s = DarwinRangeSize(table, i);
      printf("%s[%" PRIu64 ",%" PRIu64 "]", i ? "," : "", b, s);
    }
    printf("]}\n");

    free(map);
    free(map_raw);
    free(adt);
    free(fdt);
    return 0;
  }

  if (strcmp(argv[1], "window-16k") == 0) {
    assert(argc == 7);
    size_t map_raw_sz = 0;
    UINT8 *map_raw = read_file_all(argv[2], &map_raw_sz);
    UINTN stride = (UINTN)strtoull(argv[3], NULL, 0);
    UINT64 floor = strtoull(argv[4], NULL, 0);
    UINT64 head = strtoull(argv[5], NULL, 0);
    UINT64 fallback = strtoull(argv[6], NULL, 0);
    assert(stride >= sizeof(EFI_MEMORY_DESCRIPTOR));
    assert((map_raw_sz % 32) == 0);
    UINTN init_descs = map_raw_sz / 32;
    UINTN map_len = init_descs * stride;
    UINT8 *map = (UINT8 *)calloc(map_len ? map_len : 1, 1);
    assert(map != NULL);
    for (UINTN i = 0; i < init_descs; i++) {
      EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(map + i * stride);
      d->Type          = (UINT32)ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 0));
      d->PhysicalStart = ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 8));
      d->VirtualStart  = 0;
      d->NumberOfPages = ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 16));
      d->Attribute     = ReadUnaligned64((CONST UINT64 *)(map_raw + i * 32 + 24));
    }
    UINT64 hi_min = 0, hi_max = 0, hi_usable = 0, usable = 0;
    UINT64 dyn = DarwinDynamicHighWindowSizeFloor(
        map, map_len, stride, SIZE_32MB, 0x10000000ULL, 0x400000000ULL,
        floor, fallback, &hi_min, &hi_max, &hi_usable);
    UINT64 addr = DarwinWindowStartFloor(
        map, map_len, stride, SIZE_32MB, 0, head, dyn, floor, MAX_UINT64, 0, &usable);
    printf("{\"dyn_size\":%" PRIu64 ",\"addr\":%" PRIu64 ",\"usable\":%" PRIu64
           ",\"hi_min\":%" PRIu64 ",\"hi_max\":%" PRIu64 "}\n",
           dyn, addr, usable, hi_min, hi_max);
    free(map);
    free(map_raw);
    return 0;
  }

  return 2;
}
"""


def compile_runner(work: Path) -> Path:
    src = work / "runner.c"
    exe = work / "runner"
    src.write_text(C_RUNNER)
    subprocess.run(
        [
            "clang",
            "-fsanitize=address,undefined",
            "-fno-omit-frame-pointer",
            "-O1",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-Wunused-function",
            "-I",
            str(DARWINBOOT_DIR),
            str(src),
            "-o",
            str(exe),
        ],
        check=True,
    )
    return exe


def run_cmd(exe: Path, *args: str) -> str:
    env = dict(os.environ)
    env["ASAN_OPTIONS"] = "detect_leaks=0:abort_on_error=1"
    env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
    proc = subprocess.run([str(exe), *args], capture_output=True, text=True, env=env)
    if proc.returncode != 0:
        raise AssertionError(
            f"runner failed rc={proc.returncode} args={args}\nstdout:\n{proc.stdout}\nstderr:\n{proc.stderr}"
        )
    return proc.stdout.strip()


def pack_ranges(ranges: list[tuple[int, int]]) -> bytes:
    return b"".join(struct.pack("<QQ", b, s) for b, s in ranges)


def pack_map(descs: list[tuple[int, int, int, int]]) -> bytes:
    """Pack (type, phys_start, num_pages, attr) descriptors."""
    return b"".join(struct.pack("<QQQQ", t, p, n, a) for t, p, n, a in descs)


def overlaps(a0: int, a1: int, b0: int, b1: int) -> bool:
    return a0 < b1 and b0 < a1


def assert_no_overlap(ranges: list[list[int]], lo: int, hi: int, label: str) -> None:
    for base, size in ranges:
        end = base + size
        assert not overlaps(base, end, lo, hi), (
            f"{label}: forbidden [{hex(lo)}, {hex(hi)}) overlaps [{hex(base)}, {hex(end)})"
        )


def assert_contains(ranges: list[list[int]], lo: int, hi: int, label: str) -> None:
    covered = 0
    for base, size in ranges:
        end = base + size
        a = max(base, lo)
        b = min(end, hi)
        if a < b:
            covered += b - a
    assert covered == (hi - lo), (
        f"{label}: expected full coverage of [{hex(lo)}, {hex(hi)}) ({hi - lo:#x} B), "
        f"got {covered:#x} B in {[(hex(b), hex(b + s)) for b, s in ranges]}"
    )


def build_realistic_sheng_12g_map(
    *,
    hob_only_as_gap: bool = False,
    include_hyperos_initrd: bool = True,
    fdt_base: int = 0xB5E00000,
    fdt_size: int = 0x60000,
) -> list[tuple[int, int, int, int]]:
    """Build a realistic UEFI GetMemoryMap() matching SharkyWoA/UEFI-sheng MemoryMapLib.c on 12 GiB sheng.

    Note:
    - DBI Dump (0xA6100000+0xF00000) is NoHob -> intentionally ABSENT from GetMemoryMap()!
    - HobOnlyNoCacheSetting regions (0xE7CB0000..0xFF800000, 0xFFE00000..0x100000000) are tested both
      as EfiReservedMemoryType and as absent GCD gaps (hob_only_as_gap=True).
    """
    descs: list[tuple[int, int, int, int]] = []

    def add(mtype: int, start: int, length: int, attr: int = 0) -> None:
        assert start % 0x1000 == 0 and length % 0x1000 == 0 and length > 0
        descs.append((mtype, start, length // 0x1000, attr))

    # Low bank matching SharkyWoA MemoryMapLib.c dynamic 12 GiB output
    add(EFI_RESERVED, 0x80000000, 0x011D0000)          # hyp/cpusys/hyp-tags
    add(EFI_CONV,     0x811D0000, 0x00030000)          # NOMAP 811D0000 reclaimed
    add(EFI_RESERVED, 0x81200000, 0x00280000)          # XBL Ramdump
    add(EFI_CONV,     0x81480000, 0x00580000)          # RSRV0 gap0 reclaimed
    add(EFI_RESERVED, 0x81A00000, 0x00040000)          # XBL DT
    add(EFI_CONV,     0x81A40000, 0x001C0000)          # XBL Ramdump reclaimed
    add(EFI_RESERVED, 0x81C00000, 0x00320000)          # AOP/SMEM/adsp-mhi
    add(EFI_CONV,     0x81F20000, 0x006E0000)          # free gap
    add(EFI_RESERVED, 0x82600000, 0x00200000)          # global-sync/tz-stat
    add(EFI_RESERVED, 0x82800000, 0x04600000)          # cdsp_secure_heap
    add(EFI_CONV,     0x86E00000, 0x02A00000)          # RSRV1 reclaimed
    add(EFI_CONV,     0x89800000, 0x11880000)          # mpss disabled + PIL Reserved gap0 reclaimed
    add(EFI_RESERVED, 0x9B080000, 0x0001C000)          # ipa/gpu ucode
    add(EFI_CONV,     0x9B09C000, 0x00064000)          # PIL Reserved gap1 reclaimed
    add(EFI_RESERVED, 0x9B100000, 0x07F80000)          # spss/camera/video/cvp/cdsp/adspslpi
    add(EFI_RESERVED, 0xA3080000, 0x02500000)          # Display Demura gap0 (static Reserv in SharkyWoA)
    add(EFI_RESERVED, 0xA5580000, 0x00B80000)          # ABL/Demura tail
    # 0xA6100000..0xA7000000 = DBI Dump (NoHob => intentionally OMITTED from GetMemoryMap!)
    add(EFI_BS_DATA,  0xA7000000, 0x00601000)          # FD/UEFI FD/CPU Vectors
    add(EFI_RT_DATA,  0xA7601000, 0x00001000, EFI_MEMORY_RUNTIME)  # Info Blk
    add(EFI_BS_DATA,  0xA7602000, 0x00003000)          # MMU PageTables
    add(EFI_RT_DATA,  0xA7605000, 0x00008000, EFI_MEMORY_RUNTIME)  # Log Buffer
    add(EFI_BS_DATA,  0xA760D000, 0x009F3000)          # UEFI Stack/Heaps/FV/RESV
    add(EFI_RESERVED, 0xA8000000, 0x10000000)          # Kernel (256 MiB, holds FDT + optional HyperOS initrd)
    add(EFI_RESERVED, 0xB8000000, 0x02B00000)          # Display Reserved (43 MiB; GOP FB at 0xB8000000)
    # DXE Heap + boot services allocations + gaps
    add(EFI_CONV,     0xBAB00000, 0x04000000)          # DXE Heap Conv
    add(EFI_BS_DATA,  0xBEB00000, 0x08000000)          # DXE BootServicesData (~128 MiB)
    add(EFI_BS_CODE,  0xC6B00000, 0x00600000)          # DXE BootServicesCode (~6 MiB)
    add(EFI_CONV,     0xC7100000, 0x05C00000)          # DXE tail + DRAM gap 0xC7CC0000
    add(EFI_RESERVED, 0xCCD00000, 0x00280000)          # rmtfs-region@ccd00000
    add(EFI_CONV,     0xCCF80000, 0x03080000)          # DRAM gap 0xCCF80000
    add(EFI_RESERVED, 0xD0000000, 0x00010000)          # ADSP DMA 0xD0000000
    add(EFI_CONV,     0xD0010000, 0x04CF0000)          # DRAM gap 0xD0010000
    add(EFI_RESERVED, 0xD4D00000, 0x0BA1D000)          # 0xD4D00000..0xE671D000 reserved/TZ/hwfence
    add(EFI_CONV,     0xE671D000, 0x01593000)          # 0xE671D000..0xE7CB0000 (21.57 MiB Conv)
    if not hob_only_as_gap:
        add(EFI_RESERVED, 0xE7CB0000, 0x0BB50000)      # DRAM gap 0xE7CB0000 (HobOnlyNoCacheSetting)
        add(EFI_RESERVED, 0xF3800000, 0x0C000000)      # HyperOS3 VM Reserved (HobOnlyNoCacheSetting)
        add(EFI_RESERVED, 0xFF800000, 0x00600000)      # llcc-lpi-region@ff800000
        add(EFI_RESERVED, 0xFFE00000, 0x00200000)      # NOMAP FFE00000 (HobOnlyNoCacheSetting)
    else:
        # Only llcc-lpi-region present; HobOnlyNoCacheSetting regions absent from GetMemoryMap
        add(EFI_RESERVED, 0xFF800000, 0x00600000)

    # Bank 1: low 0x880000000..0x8B8700000 (903 MiB Conv, kept by macOS ADT) + high 9 GiB window
    add(EFI_CONV, 0x880000000, 0x038700000)
    add(EFI_CONV, 0x8C0000000, 0x240000000)

    # Verify FDT + initrd live inside Kernel region in this model
    assert 0xA8000000 <= fdt_base and fdt_base + fdt_size <= 0xB8000000
    if include_hyperos_initrd:
        assert 0xA8000000 <= 0xB604B000 and 0xB604B000 + 0x1FB3C00 <= 0xB8000000
    return descs


def main() -> None:
    with tempfile.TemporaryDirectory() as td_str:
        td = Path(td_str)
        exe = compile_runner(td)

        # ------------------------------------------------------------------
        # 1. DarwinAllowOutsideBootServices() — all safety matrix cases
        # ------------------------------------------------------------------
        assert run_cmd(exe, "allow-bs", "0", "0", "1", "0") == "0"         # outside-bs=0 kill switch
        assert run_cmd(exe, "allow-bs", "0", "0x2000000", "0", "1") == "0"  # outside-bs=0 overrides payload
        assert run_cmd(exe, "allow-bs", "1", "0x1FB3C00", "1", "1") == "1"  # live boot_a (located initrd)
        assert run_cmd(exe, "allow-bs", "1", "0x2000000", "0", "1") == "1"  # UniXNU RAM disk located
        assert run_cmd(exe, "allow-bs", "1", "0", "1", "0") == "1"          # standalone UFS fastboot boot (ramdisk=0)
        assert run_cmd(exe, "allow-bs", "1", "0", "1", "1") == "0"          # logical part + unlocated FDT initrd -> FAIL CLOSED
        assert run_cmd(exe, "allow-bs", "1", "0", "0", "0") == "0"          # non-logical (RAM disk) + missing payload -> FAIL CLOSED
        assert run_cmd(exe, "allow-bs", "1", "0", "0", "1") == "0"          # non-logical + unlocated initrd -> FAIL CLOSED
        print("[PASS] 1. DarwinAllowOutsideBootServices() matrix (8/8)")

        # ------------------------------------------------------------------
        # 2. Kill-switch boot-arg parsing (outside-fdt-reclaim=0)
        # ------------------------------------------------------------------
        assert run_cmd(exe, "bootarg", "debug=0x144 outside-fdt-reclaim=0 serial=3", "outside-fdt-reclaim=0") == "1"
        assert run_cmd(exe, "bootarg", "outside-fdt-reclaim=0", "outside-fdt-reclaim=0") == "1"
        assert run_cmd(exe, "bootarg", "debug=0x144 outside-fdt-reclaim=01", "outside-fdt-reclaim=0") == "0"
        assert run_cmd(exe, "bootarg", "debug=0x144", "outside-fdt-reclaim=0") == "0"
        print("[PASS] 2. DarwinBootArgDisabled('outside-fdt-reclaim=0') (4/4)")

        # ------------------------------------------------------------------
        # 3. DarwinAdtFindOutsideKept() — valid, edge, and malformed ADTs
        # ------------------------------------------------------------------
        kept_sheng = [(0x880000000, 0x280000000), (0xD0000000, 0x11000)]
        adt_ok = td / "adt_ok.bin"
        adt_ok.write_bytes(build_adt(kept_sheng, decoy_node_pairs=[(0x90000000, 0x10000)]))
        res = json.loads(run_cmd(exe, "adt-kept", str(adt_ok), "16"))
        assert res["count"] == 2 and res["ranges"] == [[0x880000000, 0x280000000], [0xD0000000, 0x11000]], res

        # Property name='chosen' placed AFTER darwinboot-memory-outside-kept + template bit set
        adt_reordered = td / "adt_reordered.bin"
        adt_reordered.write_bytes(build_adt(kept_sheng, name_after_kept=True, template_flag=True))
        res = json.loads(run_cmd(exe, "adt-kept", str(adt_reordered), "16"))
        assert res["count"] == 2 and res["ranges"] == [[0x880000000, 0x280000000], [0xD0000000, 0x11000]], res

        # Absent outside-kept -> returns 0 cleanly
        adt_none = td / "adt_none.bin"
        adt_none.write_bytes(build_adt(None, decoy_node_pairs=[(0x90000000, 0x10000)]))
        res = json.loads(run_cmd(exe, "adt-kept", str(adt_none), "16"))
        assert res["count"] == 0, res

        # Truncated, non-16-aligned, overflow pair, duplicate /chosen, NULL -> fail closed (0)
        adt_trunc = td / "adt_trunc.bin"
        adt_trunc.write_bytes(adt_ok.read_bytes()[:-5])
        assert json.loads(run_cmd(exe, "adt-kept", str(adt_trunc), "16"))["count"] == 0

        adt_badlen = td / "adt_badlen.bin"
        adt_badlen.write_bytes(build_adt(None, raw_kept_bytes=b"\x00" * 12))
        assert json.loads(run_cmd(exe, "adt-kept", str(adt_badlen), "16"))["count"] == 0

        adt_ovf = td / "adt_ovf.bin"
        adt_ovf.write_bytes(build_adt([(0xFFFFFFFFFFFF0000, 0x20000)]))
        assert json.loads(run_cmd(exe, "adt-kept", str(adt_ovf), "16"))["count"] == 0

        adt_dup = td / "adt_dup.bin"
        adt_dup.write_bytes(build_adt(kept_sheng, extra_chosen=True))
        assert json.loads(run_cmd(exe, "adt-kept", str(adt_dup), "16"))["count"] == 0

        assert json.loads(run_cmd(exe, "adt-kept", "-", "16"))["count"] == 0
        print("[PASS] 3. DarwinAdtFindOutsideKept() valid/decoy/reordered/malformed (8/8)")

        # ------------------------------------------------------------------
        # 4. DarwinFdtShengReclaimRanges() — 8/12/16 GiB, reserved splits,
        #    non-memory /soc reg, reg-before-device_type, mpss toggle, malformed
        # ------------------------------------------------------------------
        base_reserved = [
            ("hyp_region@80000000", [(0x80000000, 0x011D0000)], "okay"),
            ("cdsp_secure_heap@82800000", [(0x82800000, 0x04600000)], "okay"),
            ("dump_display_region@a4a80000", [(0xA4A80000, 0x00400000)], "okay"),
            ("splash_region@b8000000", [(0xB8000000, 0x02B00000)], "okay"),
            ("tz_region@d8000000", [(0xD8000000, 0x0B940000)], "okay"),
            ("llcc-lpi-region@ff800000", [(0xFF800000, 0x00600000)], "okay"),
        ]
        # Non-memory depth-2 nodes with weird reg lengths (4 B, 8 B, 12 B) must NEVER break parsing
        non_mem_nodes = [
            ("soc@0", [("reg", struct.pack(">II", 0x0, 0x10000000))]),
            ("timer", [("reg", struct.pack(">I", 0x1234))]),
            ("firmware", [("reg", struct.pack(">III", 1, 2, 3))]),
        ]

        # 4a. 12 GiB split high-bank + live boot_a HyperOS initrd + FDT inside Kernel + reg-before-device_type
        mem_12g_a = [(0x80000000, 0x80000000), (0x880000000, 0x39D00000), (0x8B9F00000, 0x01E00000)]
        mem_12g_b = [(0x8C0000000, 0x100000000), (0x9C0000000, 0x140000000)]
        fdt_12g_bytes = build_fdt(
            mem_12g_a,
            base_reserved,
            memreserve=[(0xAA000000, 0x00100000)],  # 1 MiB /memreserve/ inside Kernel
            initrd=(0xB604B000, 0xB604B000 + 0x1FB3C00),
            mpss_status="disabled",
            extra_memory_nodes=[("memory@8c0000000", mem_12g_b, "okay")],
            extra_root_nodes=non_mem_nodes,
            reg_before_device_type=True,
        )
        fdt_12g_path = td / "fdt_12g.dtb"
        fdt_12g_path.write_bytes(fdt_12g_bytes)
        fdt_base = 0xB5E00000
        fdt_end_aligned = (fdt_base + len(fdt_12g_bytes) + 0xFFF) & ~0xFFF

        r12 = json.loads(run_cmd(exe, "fdt-reclaim", str(fdt_12g_path), hex(fdt_base), "-", "32"))
        ranges12 = r12["ranges"]
        assert r12["count"] >= 7, r12
        # Demura gap0 split around dump_display_region@a4a80000 (+4 MiB)
        assert_contains(ranges12, 0xA3080000, 0xA4A80000, "12G Demura-pre")
        assert_contains(ranges12, 0xA4E80000, 0xA5580000, "12G Demura-post")
        assert_no_overlap(ranges12, 0xA4A80000, 0xA4E80000, "12G dump_display_region")
        # DBI Dump
        assert_contains(ranges12, 0xA6100000, 0xA7000000, "12G DBI Dump")
        # Kernel split around /memreserve/ 0xAA000000+1M, FDT, and HyperOS initrd
        assert_contains(ranges12, 0xA8000000, 0xAA000000, "12G Kernel-pre-memrsv")
        assert_contains(ranges12, 0xAA100000, fdt_base, "12G Kernel-mid")
        assert_contains(ranges12, fdt_end_aligned, 0xB604B000, "12G Kernel-post-fdt")
        assert_no_overlap(ranges12, 0xAA000000, 0xAA100000, "12G memreserve")
        assert_no_overlap(ranges12, fdt_base, fdt_end_aligned, "12G FDT self")
        assert_no_overlap(ranges12, 0xB604B000, 0xB7FFF000, "12G HyperOS initrd")
        # rmtfs reclaimed because mpss_region is disabled
        assert_contains(ranges12, 0xCCD00000, 0xCCF80000, "12G rmtfs (mpss disabled)")
        # 0xE7CB0000..0xFF800000 and NOMAP FFE00000
        assert_contains(ranges12, 0xE7CB0000, 0xFF800000, "12G E7CB..FF80")
        assert_no_overlap(ranges12, 0xFF800000, 0xFFE00000, "12G llcc-lpi")
        assert_contains(ranges12, 0xFFE00000, 0x100000000, "12G NOMAP FFE00000")
        # Never touches UEFI FD 0xA7000000..0xA8000000 or ADSP DMA 0xD0000000..0xD0011000
        assert_no_overlap(ranges12, 0xA7000000, 0xA8000000, "12G UEFI FD")
        assert_no_overlap(ranges12, 0xD0000000, 0xD0011000, "12G ADSP DMA")
        print(f"[PASS] 4a. 12 GiB FDT reclaim: {r12['count']} ranges, {sum(s for _, s in ranges12)/(1<<20):.2f} MiB")

        # 4b. Active /reserved-memory at 0xF3800000 (CN HyperOS3 VM) + mpss_region ENABLED
        fdt_h3_path = td / "fdt_h3.dtb"
        fdt_h3_path.write_bytes(
            build_fdt(
                mem_12g_a,
                base_reserved + [("hyperos3_vm@f3800000", [(0xF3800000, 0x0C000000)], "okay")],
                mpss_status="okay",
                extra_memory_nodes=[("memory@8c0000000", mem_12g_b, "okay")],
            )
        )
        rh3 = json.loads(run_cmd(exe, "fdt-reclaim", str(fdt_h3_path), "0", "-", "32"))
        assert_contains(rh3["ranges"], 0xE7CB0000, 0xF3800000, "H3 E7CB..F380")
        assert_no_overlap(rh3["ranges"], 0xF3800000, 0xFF800000, "H3 active VM reserved")
        assert_no_overlap(rh3["ranges"], 0xCCD00000, 0xCCF80000, "H3 rmtfs when mpss enabled")
        print(f"[PASS] 4b. HyperOS3 active reserved + mpss enabled: {sum(s for _, s in rh3['ranges'])/(1<<20):.2f} MiB")

        # 4c. 8 GiB and 16 GiB FDTs both work cleanly
        for sku, mem in [
            ("8G", [(0x80000000, 0x80000000), (0x880000000, 0x3B300000), (0x8C0000000, 0x140000000)]),
            ("16G", [(0x80000000, 0x80000000), (0x880000000, 0x38700000), (0x8B8900000, 0x01E00000), (0x8C0000000, 0x340000000)]),
        ]:
            p = td / f"fdt_{sku}.dtb"
            p.write_bytes(build_fdt(mem, base_reserved, mpss_status="disabled"))
            rs = json.loads(run_cmd(exe, "fdt-reclaim", str(p), "0", "-", "32"))
            assert_contains(rs["ranges"], 0xA8000000, 0xB8000000, f"{sku} Kernel")
            assert_contains(rs["ranges"], 0xE7CB0000, 0xFF800000, f"{sku} E7CB..FF80")
            print(f"[PASS] 4c. {sku} FDT reclaim: {rs['count']} ranges, {sum(s for _, s in rs['ranges'])/(1<<20):.2f} MiB")

        # 4d. Malformed / non-sheng FDTs all fail closed (0 ranges, zero ASan/UBSan findings)
        # Note: LocateFirmwareFdt guarantees at least Total readable bytes; test header/struct/memreserve bounds directly.
        trunc_no_end = bytearray(fdt_12g_bytes)
        # Shrink size_dt_struct to cut mid-tree before FDT_END while keeping buffer >= Total
        orig_dt_sz = struct.unpack_from(">I", trunc_no_end, 36)[0]
        struct.pack_into(">I", trunc_no_end, 36, orig_dt_sz // 2)

        bad_totalsize = bytearray(fdt_12g_bytes[:40])
        struct.pack_into(">I", bad_totalsize, 4, 20)  # Total < 40

        bad_struct_oob = bytearray(fdt_12g_bytes[:40])
        struct.pack_into(">I", bad_struct_oob, 4, 40)
        struct.pack_into(">I", bad_struct_oob, 8, 40)
        struct.pack_into(">I", bad_struct_oob, 36, 16)  # StructOffset + StructSize > Total

        unterm_rsv = bytearray(fdt_12g_bytes)
        # Overwrite the (0,0) memreserve terminator at off_rsv=40 with non-zero and clamp Total to 56
        struct.pack_into(">QQ", unterm_rsv, 40, 0x90000000, 0x1000)
        struct.pack_into(">I", unterm_rsv, 4, 56)
        struct.pack_into(">I", unterm_rsv, 8, 56)
        struct.pack_into(">I", unterm_rsv, 36, 0)
        struct.pack_into(">I", unterm_rsv, 12, 56)
        struct.pack_into(">I", unterm_rsv, 32, 0)

        bad_fdts: list[tuple[str, bytes]] = [
            ("bad_magic", b"\x00" * 64),
            ("totalsize_lt_40", bytes(bad_totalsize)),
            ("struct_oob", bytes(bad_struct_oob)),
            ("truncated_no_fdt_end", bytes(trunc_no_end)),
            ("unterminated_memreserve", bytes(unterm_rsv)),
            ("no_reserved_node", build_fdt(mem_12g_a + mem_12g_b, [], include_reserved_node=False)),
            ("bad_root_cells", build_fdt(mem_12g_a + mem_12g_b, base_reserved, root_cells=(1, 1))),
            ("bad_res_cells", build_fdt(mem_12g_a + mem_12g_b, base_reserved, res_cells=(1, 2))),
            ("half_initrd", build_fdt(mem_12g_a + mem_12g_b, base_reserved, initrd=(0xB6000000, None))),
            ("inverted_initrd", build_fdt(mem_12g_a + mem_12g_b, base_reserved, initrd=(0xB7000000, 0xB6000000))),
            ("non_sheng_addr", build_fdt([(0x40000000, 0x200000000)], base_reserved)),
            ("overlapping_mem", build_fdt([(0x80000000, 0x60000000), (0xC0000000, 0x40000000), (0x8C0000000, 0x140000000)], base_reserved)),
            ("missing_high_bank", build_fdt([(0x80000000, 0x80000000)], base_reserved)),
        ]
        for label, blob in bad_fdts:
            bp = td / f"bad_{label}.dtb"
            bp.write_bytes(blob)
            rb = json.loads(run_cmd(exe, "fdt-reclaim", str(bp), "0", "-", "32"))
            assert rb["count"] == 0, f"malformed FDT {label} did not fail closed: {rb}"
        assert json.loads(run_cmd(exe, "fdt-reclaim", "-", "0", "-", "32"))["count"] == 0
        print(f"[PASS] 4d. Malformed / non-sheng FDT fail-closed ({len(bad_fdts) + 1}/{len(bad_fdts) + 1})")

        # ------------------------------------------------------------------
        # 5. End-to-end DarwinBoot pipeline on realistic 12 GiB SharkyWoA map
        #    (comparing baseline BEFORE vs Strategy A AFTER, both live boot_a
        #    and standalone fastboot boot, and HobOnlyNoCacheSetting as gap)
        # ------------------------------------------------------------------
        fdt_live_12g = build_fdt(
            mem_12g_a,
            base_reserved,
            initrd=(0xB604B000, 0xB604B000 + 0x1FB3C00),
            mpss_status="disabled",
            extra_memory_nodes=[("memory@8c0000000", mem_12g_b, "okay")],
            extra_root_nodes=non_mem_nodes,
        )
        fdt_live_path = td / "fdt_live_12g.dtb"
        fdt_live_path.write_bytes(fdt_live_12g)

        fdt_standalone_12g = build_fdt(
            mem_12g_a,
            base_reserved,
            initrd=None,
            mpss_status="disabled",
            extra_memory_nodes=[("memory@8c0000000", mem_12g_b, "okay")],
            extra_root_nodes=non_mem_nodes,
        )
        fdt_standalone_path = td / "fdt_standalone_12g.dtb"
        fdt_standalone_path.write_bytes(fdt_standalone_12g)

        unreleased_initrd_path = td / "unreleased_initrd.bin"
        unreleased_initrd_path.write_bytes(pack_ranges([(0xB604B000, 0x1FB3C00)]))

        # Video: 3048x1904x4 = 0x01627800 (~22.15 MiB) -> 24 MiB guard -> tail 0xB9800000..0xBAB00000 (19 MiB)
        video_base = 0xB8000000
        video_bytes = 3048 * 4 * 1904
        # With 32 MiB HeadPrefix alignment, AllocateSpan(Offset=0) places Address at exact floor 0x8C0000000.
        win_base = 0x8C0000000
        win_size = 0x240000000

        for hob_gap in (False, True):
            map_descs = build_realistic_sheng_12g_map(hob_only_as_gap=hob_gap)
            map_path = td / f"map_12g_gap{int(hob_gap)}.bin"
            map_path.write_bytes(pack_map(map_descs))
            cap_descs = len(map_descs) + 96

            # Baseline (no outside-kept pre-filter, no FDT reclaim)
            base_out = json.loads(
                run_cmd(
                    exe, "pipeline",
                    str(fdt_live_path), hex(0xB5E00000), "-", str(map_path),
                    "48", str(cap_descs), hex(win_base), hex(win_size),
                    "1", "0", "1", hex(video_base), hex(video_bytes), str(unreleased_initrd_path),
                )
            )
            # Notice baseline wastes a slot on Bank 1 low 0x880000000..0x8B8700000!
            assert any(b == 0x880000000 for b, _ in base_out["outside"]), "expected baseline to waste slot on Bank 1 low"
            base_low_bytes = sum(s for b, s in base_out["outside"] if b < 0x100000000)

            # Strategy A on live boot_a (with HyperOS initrd excluded + outside-kept + FDT reclaim)
            new_boot_a = json.loads(
                run_cmd(
                    exe, "pipeline",
                    str(fdt_live_path), hex(0xB5E00000), str(adt_ok), str(map_path),
                    "48", str(cap_descs), hex(win_base), hex(win_size),
                    "1", "1", "1", hex(video_base), hex(video_bytes), str(unreleased_initrd_path),
                )
            )
            assert new_boot_a["kept_cnt"] == 2 and new_boot_a["has_fdt_initrd"] == 1
            assert new_boot_a["outside_cnt"] <= 16
            # Bank 1 low MUST NOT appear in the 16-slot outside table
            assert_no_overlap(new_boot_a["outside"], 0x880000000, 0xB00000000, "boot_a Bank1 kept")
            assert_no_overlap(new_boot_a["outside"], 0xD0000000, 0xD0011000, "boot_a ADSP kept")
            assert_no_overlap(new_boot_a["outside"], 0xA4A80000, 0xA4E80000, "boot_a dump_display")
            assert_no_overlap(new_boot_a["outside"], 0xB5E00000, 0xB5E00000 + ((len(fdt_live_12g) + 0xFFF) & ~0xFFF), "boot_a FDT")
            assert_no_overlap(new_boot_a["outside"], 0xB604B000, 0xB7FFF000, "boot_a HyperOS initrd")
            assert_no_overlap(new_boot_a["outside"], 0xFF800000, 0xFFE00000, "boot_a llcc-lpi")
            assert_no_overlap(new_boot_a["outside"], 0xA7601000, 0xA7602000, "boot_a Info Blk RtData")
            assert_no_overlap(new_boot_a["outside"], 0xA7605000, 0xA760D000, "boot_a Log Buffer RtData")
            # Reclaimed regions MUST appear (including NoHob DBI Dump & HobOnly E7CB..FF80 & NOMAP FFE00000)
            # Every emitted outside range must be strictly 16 KiB aligned for native 16 KiB XNU.
            for b, s in new_boot_a["outside"]:
                assert (b & 0x3FFF) == 0 and (s & 0x3FFF) == 0, f"unaligned 16K outside range {(hex(b), hex(s))}"
            assert_contains(new_boot_a["outside"], 0xA3080000, 0xA4A80000, "boot_a Demura-pre")
            assert_contains(new_boot_a["outside"], 0xA6100000, 0xA7000000, "boot_a DBI Dump NoHob")
            assert_contains(new_boot_a["outside"], 0xA8000000, 0xB5E00000, "boot_a Kernel")
            assert_contains(new_boot_a["outside"], 0xCCD00000, 0xCCF80000, "boot_a rmtfs")
            assert_contains(new_boot_a["outside"], 0xE6720000, 0xFF800000, "boot_a E672..FF80 coalesced (16K inward)")
            assert_contains(new_boot_a["outside"], 0xFFE00000, 0x100000000, "boot_a NOMAP FFE00000")
            gain_mib = (new_boot_a["outside_bytes"] - base_low_bytes) / (1 << 20)
            assert gain_mib > 610.0, f"expected >610 MiB gain on boot_a, got {gain_mib:.2f} MiB"

            # Strategy A on standalone fastboot boot (ramdisk_size == 0 -> no HyperOS initrd, outside-bs stays ON!)
            new_standalone = json.loads(
                run_cmd(
                    exe, "pipeline",
                    str(fdt_standalone_path), hex(0xB5E00000), str(adt_ok), str(map_path),
                    "48", str(cap_descs), hex(win_base), hex(win_size),
                    "1", "1", "1", hex(video_base), hex(video_bytes), "-",
                )
            )
            assert new_standalone["has_fdt_initrd"] == 0
            assert run_cmd(exe, "allow-bs", "1", "0", "1", str(new_standalone["has_fdt_initrd"])) == "1"
            for b, s in new_standalone["outside"]:
                assert (b & 0x3FFF) == 0 and (s & 0x3FFF) == 0, f"unaligned 16K standalone outside {(hex(b), hex(s))}"
            assert_contains(new_standalone["outside"], 0xB604C000, 0xB8000000, "standalone full Kernel tail (16K inward)")
            standalone_gain_mib = (new_standalone["outside_bytes"] - base_low_bytes) / (1 << 20)
            assert standalone_gain_mib > 640.0, f"expected >640 MiB gain standalone, got {standalone_gain_mib:.2f} MiB"
            total_boot_a_gib = (win_size + new_boot_a["outside_bytes"]) / (1 << 30)
            total_standalone_gib = (win_size + new_standalone["outside_bytes"]) / (1 << 30)
            print(
                f"[PASS] 5. 12G pipeline (hob_only_as_gap={int(hob_gap)}): "
                f"slots={new_boot_a['outside_cnt']}/16 "
                f"boot_a={total_boot_a_gib:.4f} GiB (+{gain_mib:.1f} MiB), "
                f"standalone={total_standalone_gib:.4f} GiB (+{standalone_gain_mib:.1f} MiB)"
            )

        # ------------------------------------------------------------------
        # 6. Non-reserved descriptor protection & capacity-exhaustion safety
        #    Inject EfiMemoryMappedIO, EfiRuntimeServicesData, EfiUnusableMemory,
        #    EfiACPIReclaimMemory, and EfiReservedMemoryType|EFI_MEMORY_RUNTIME
        #    INSIDE allowlisted reclaim windows -> must NEVER be exposed!
        # ------------------------------------------------------------------
        guarded_descs = [
            (EFI_RESERVED,     0xA3080000, 0x02500000 // 0x1000, 0),
            (EFI_MMIO,         0xA6200000, 0x00100000 // 0x1000, 0),                 # MMIO inside NoHob DBI Dump
            (EFI_RT_DATA,      0xA9000000, 0x00200000 // 0x1000, EFI_MEMORY_RUNTIME),# RtData inside Kernel
            (EFI_UNUSABLE,     0xAA000000, 0x00100000 // 0x1000, 0),                 # Unusable inside Kernel
            (EFI_ACPI_RECLAIM, 0xAB000000, 0x00100000 // 0x1000, 0),                 # ACPI inside Kernel
            (EFI_RESERVED,     0xEC000000, 0x00200000 // 0x1000, EFI_MEMORY_RUNTIME),# Runtime-attributed Reserv!
            (EFI_CONV,         0x8C0000000, 0x240000000 // 0x1000, 0),
        ]
        guarded_map_path = td / "guarded_map.bin"
        guarded_map_path.write_bytes(pack_map(guarded_descs))
        rg = json.loads(
            run_cmd(
                exe, "pipeline",
                str(fdt_standalone_path), "0", str(adt_ok), str(guarded_map_path),
                "48", str(len(guarded_descs) + 64), hex(win_base), hex(win_size),
                "1", "1", "0", "0", "0", "-",
            )
        )
        assert_no_overlap(rg["outside"], 0xA6200000, 0xA6300000, "guarded MMIO in DBI Dump")
        assert_no_overlap(rg["outside"], 0xA9000000, 0xA9200000, "guarded RtData in Kernel")
        assert_no_overlap(rg["outside"], 0xAA000000, 0xAA100000, "guarded Unusable in Kernel")
        assert_no_overlap(rg["outside"], 0xAB000000, 0xAB100000, "guarded ACPI in Kernel")
        assert_no_overlap(rg["outside"], 0xEC000000, 0xEC200000, "guarded Runtime-Reserv")
        # Surrounding pieces of DBI Dump & Kernel still reclaim cleanly
        assert_contains(rg["outside"], 0xA6100000, 0xA6200000, "guarded DBI-pre")
        assert_contains(rg["outside"], 0xA6300000, 0xA7000000, "guarded DBI-post")
        assert_contains(rg["outside"], 0xA8000000, 0xA9000000, "guarded Kernel-pre")
        print("[PASS] 6. Non-reserved/MMIO/RtData/Unusable/ACPI/Runtime-Reserv protection (8/8)")

        # Capacity exhaustion: zero extra capacity slots -> must fail safely with 0 bytes added & no ASan OOB
        rcap = json.loads(
            run_cmd(
                exe, "pipeline",
                str(fdt_standalone_path), "0", str(adt_ok), str(guarded_map_path),
                "48", str(len(guarded_descs)), hex(win_base), hex(win_size),
                "1", "1", "0", "0", "0", "-",
            )
        )
        assert rcap["fdt_reclaim_bytes"] == 0 and rcap["map_descs"] == len(guarded_descs), rcap
        print("[PASS] 7. Map capacity exhaustion fails safely with zero OOB")

        # Window overlap clipping: if window somehow sat in low bank (e.g. 0xA8000000+0x4000000),
        # DarwinReleaseOutsideShengFdtReclaim must NEVER add descriptors inside [win_base, win_base + win_size).
        rwin = json.loads(
            run_cmd(
                exe, "pipeline",
                str(fdt_standalone_path), "0", str(adt_ok), str(guarded_map_path),
                "48", str(len(guarded_descs) + 64), hex(0xA8000000), hex(0x04000000),
                "1", "1", "0", "0", "0", "-",
            )
        )
        assert_no_overlap(rwin["outside"], 0xA8000000, 0xAC000000, "window overlap clip")
        assert_contains(rwin["outside"], 0xAC000000, 0xB8000000, "post-window Kernel tail")
        print("[PASS] 8. Strict clipping outside [WindowBase, WindowBase + WindowSize)")

        # 9. Native 16 KiB 32 MiB HeadPrefix window placement on sheng 12 GiB map + DarwinBoot.c invariants
        w16 = json.loads(
            run_cmd(
                exe, "window-16k",
                str(td / "map_12g_gap0.bin"), "48", hex(0x8C0000000), hex(0x16000000), hex(0x240000000),
            )
        )
        assert w16["dyn_size"] == 0x240000000, w16
        assert w16["addr"] == 0x8C0000000, w16
        assert w16["usable"] == 0x240000000, w16
        assert w16["addr"] + w16["dyn_size"] == 0xB00000000, w16
        db_src = (DARWINBOOT_DIR / "DarwinBoot.c").read_text()
        assert "#define BLOCK_SIZE   SIZE_32MB" in db_src
        assert "HeadPrefix = Kernel.Base & (BLOCK_SIZE - 1);" in db_src
        assert "Args->VirtualBase = Kernel.Base - HeadPrefix;" in db_src
        assert db_src.count("OutsideBootServices ? SIZE_16KB : SIZE_64KB,") == 2
        assert db_src.count("OutsideBootServices ? SIZE_16KB : SIZE_1MB,") == 2
        print("[PASS] 9. 16 KiB 32 MiB HeadPrefix sheng 12 GiB window (0x8C0000000..0xB00000000) & DarwinBoot.c invariants")

        print("ALL_DARWINBOOT_RECLAIM_TESTS_PASS")


if __name__ == "__main__":
    main()
