#!/usr/bin/env python3
"""Host ASan+UBSan and dual AArch64 ELF/COFF qualification suite for ShengWn8030Kbd.h.

Tests:
  1. "NANO IC" firmware image validation (valid, null, size bounds, magic, code size, checksum)
  2. Header (66B), 503B data chunk (513B), and control (67B) framing + byte/word checksums
  3. 68-byte frame parser (keyboard, consumer, touchpad, attach on/off/changing, accel, auth, invalid)
  4. USB HID keyboard report -> EFI_INPUT_KEY mapping, press-edge debounce, 6-key rollover,
     ErrorRollOver (0x01) protection, queue overflow, and detach/hall key-state reset
  5. Full end-to-end mock SM8550 hardware state machine:
     CmdDb (4B aligned) + APPS RSC TCS 2 (DRV v3 & v2) + GCC QUP2 + SE1 RCG DFS 19.2 MHz +
     TLMM GPIO 56/57/58/60/61/62/171/172 + 16-word GENI I2C FIFO + WN8030 Boot ROM
     (0xC8 -> Idle -> Header -> 99 chunks -> Verify -> Boot -> KEYBOARD_POWER=1 ->
      GPIO 62 latched edge -> key decode -> live hall gate -> 12s keepalive -> clean teardown)
  6. Strict SMMU & DMA isolation (0 accesses to apps_smmu 0x15000000, GENI_DMA_MODE==0)
  7. Fail-safety & zero-hang bounds (lid closed, tablet folded, bad cmd-db, halted clocks,
     bad GENI proto, stale active transfer recovery, NACK, mute/hung bus cancel->abort,
     mid-upload fault, warm-boot retry recovery, detached cover + hot-attach)
  8. Dual AArch64 cross-compile checks (aarch64-unknown-none-elf AND aarch64-unknown-windows-msvc)
     under -O2 -Wall -Wextra -Werror with ZERO undefined libc/__chkstk symbols.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
INC_DIR = REPO_ROOT / "Include"

HOST_TEST_C = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ShengWn8030Kbd.h"

/* ---------------- Synthetic SM8550 + GENI I2C + WN8030 Hardware Model ---------------- */

#define MOCK_CMD_DB_WORDS (SHENG_WN8030_CMD_DB_SIZE / 4u)
#define MOCK_GENI_DEPTH   16u

typedef struct {
  /* CmdDb (0x81C60000) */
  uint32_t CmdDb[MOCK_CMD_DB_WORDS];

  /* APPS RSC (0x17A20000) */
  uint32_t RscDrvId;
  uint32_t RscIrqEn;
  uint32_t RscIrqSt;
  uint32_t RscTcsCtrl[4];
  uint32_t RscTcsStatus[4];
  uint32_t RscTcsCmdEn[4];
  uint32_t RscTcsWait[4];
  uint32_t RscTcsMsgId[4];
  uint32_t RscTcsAddr[4];
  uint32_t RscTcsData[4];
  uint32_t RscTcsCmdStat[4];
  uint32_t RscAddrLog[32];
  uint32_t RscValLog[32];
  uint32_t RscWriteCount;
  int      RscMuteIrq;
  int      RscTcsBusy;
  int      RscHangAfterTrigger;
  int      RscTriggerInFlight[4];
  uint64_t RscTriggerAtUs[4];
  uint32_t RscIrqBit2EverSet;      /* MUST stay 0! */
  uint32_t RscCtrlWritesWhileBusy; /* MUST stay 0! */
  uint32_t RscEarlyPollOrClear;    /* MUST stay 0! */

  /* GCC (0x00100000) */
  uint32_t GccGpll0Mode;
  uint32_t GccGpll0Enable;
  uint32_t GccQup2Vote;
  uint32_t GccHaltCore;
  uint32_t GccHaltSAhb;
  uint32_t GccHaltMAhb;
  uint32_t GccHaltCore2x;
  uint32_t GccHaltSe1;
  uint32_t GccSe1PerfCfg[8];
  uint32_t GccSe1PerfM[8];
  uint32_t GccSe1PerfN[8];
  int      GccStuckClocks;

  /* TLMM (0x0F100000) */
  uint32_t PinCtl[200];
  uint32_t PinIo[200];
  uint32_t PinIntrCfg[200];
  uint32_t PinIntrSt[200];

  /* QUP2 SE1 GENI I2C (0x00884000) */
  uint32_t SeReg[0x1000 / 4u];
  uint32_t SeIrqStatus;
  int      SeActive;
  uint32_t SeOp;
  uint32_t SeAddr;
  int      SeHold;
  uint32_t SeLen;
  uint32_t TxLevel;
  uint32_t TxPeak;
  uint8_t  TxAccum[1024];
  uint32_t TxBytes;
  uint32_t RxQ[64];
  uint32_t RxHead;
  uint32_t RxLevel;
  uint32_t RxTotal;
  uint32_t RxSent;
  uint8_t  RxStream[128];
  uint32_t RxStreamLen;

  /* Fault injection & isolation assertions */
  int      BusMute;        /* Never completes transfers */
  int      BusCancelAck;   /* 1: CANCEL acks; 0: escalates to ABORT */
  int      BusAbortAck;    /* 1: ABORT acks; 0: timeout completes anyway */
  int      ForceNack;      /* NACK every I2C transaction */
  int      FailChunkAt;    /* >= 0: NACK on data chunk index FailChunkAt */
  int      BadIdAttempts;  /* Return 0xFF instead of 0xC8 for first N ID probes */
  uint32_t SmmuTouches;    /* MUST stay 0! */
  uint32_t UnalignedCmdDb; /* MUST stay 0! */
  uint32_t SeClkSelWhileActive; /* MUST stay 0! */
  uint64_t TotalStallUs;

  /* WN8030 Boot ROM + Runtime Firmware Model */
  int      RomBooted;
  uint8_t  RomState;
  uint8_t  LastRomCmd;
  uint32_t UploadedCodeSize;
  uint8_t  UploadedCode[65536];
  uint32_t ChunksReceived;
  uint32_t ControlsReceived;
  uint8_t  LastControlCmd;
  uint8_t  LastControlVal;
  uint8_t  PendingFrames[16][SHENG_WN8030_FRAME_BYTES];
  uint32_t PendingHead;
  uint32_t PendingCount;
  int      HoldPinHigh;
} MOCK_HW;

static void
MockQueueFrame (MOCK_HW *H, const uint8_t Frame[SHENG_WN8030_FRAME_BYTES])
{
  assert (H->PendingCount < 16u);
  uint32_t Slot = (H->PendingHead + H->PendingCount) % 16u;
  memcpy (H->PendingFrames[Slot], Frame, SHENG_WN8030_FRAME_BYTES);
  H->PendingCount++;
  /* Simulate brief rising-edge pulse on GPIO 62 latched by TLMM RAW_STATUS_EN! */
  if ((H->PinIntrCfg[SHENG_WN8030_GPIO_IRQ] & (1u << 4)) != 0u) {
    H->PinIntrSt[SHENG_WN8030_GPIO_IRQ] = 1u;
  }
}

static void
MockBuildCmdDb (MOCK_HW *H, int IncludeLdob12, int IncludeLdob13)
{
  memset (H->CmdDb, 0, sizeof (H->CmdDb));
  uint8_t *Db = (uint8_t *)H->CmdDb;
  /* version=1, magic=0x0C0330DB */
  Db[0] = 1u;
  Db[4] = 0xDBu; Db[5] = 0x30u; Db[6] = 0x03u; Db[7] = 0x0Cu;
  /* Slave 0: id=3 (VRM), hdr_off=0, data_off=0x100, count=2 */
  uint16_t Cnt = (uint16_t)((IncludeLdob12 ? 1u : 0u) + (IncludeLdob13 ? 1u : 0u));
  Db[8] = 3u; Db[9] = 0u;
  Db[10] = 0u; Db[11] = 0u;
  Db[12] = 0x00u; Db[13] = 0x01u;
  Db[14] = (uint8_t)Cnt; Db[15] = 0u;

  uint32_t EntryIdx = 0u;
  if (IncludeLdob12) {
    uint8_t *E = Db + 144u + 24u * EntryIdx++;
    memcpy (E, "ldob12", 6u);
    uint32_t Addr = 0x00040120u;
    memcpy (E + 16u, &Addr, 4u);
  }
  if (IncludeLdob13) {
    uint8_t *E = Db + 144u + 24u * EntryIdx++;
    memcpy (E, "ldob13", 6u);
    uint32_t Addr = 0x00040130u;
    memcpy (E + 16u, &Addr, 4u);
  }
}

static void
MockHwInit (MOCK_HW *H, uint32_t DrvMajor)
{
  memset (H, 0, sizeof (*H));
  MockBuildCmdDb (H, 1, 1);
  H->RscDrvId = (DrvMajor << 16) | 0x00000100u;
  for (uint32_t t = 0u; t < 4u; t++) {
    H->RscTcsStatus[t]  = 1u;          /* CONTROLLER_IDLE = 1 */
    H->RscTcsCmdStat[t] = (1u << 16);  /* Sticky CMD_STATUS_COMPL from prior boot/vote */
  }

  /* GCC GPLL0 ready + all QUP2 halts initially CLK_OFF until voted */
  H->GccGpll0Mode  = (1u << 31);
  H->GccHaltCore   = SHENG_WN8030_CBCR_CLK_OFF;
  H->GccHaltSAhb   = SHENG_WN8030_CBCR_CLK_OFF;
  H->GccHaltMAhb   = SHENG_WN8030_CBCR_CLK_OFF;
  H->GccHaltCore2x = SHENG_WN8030_CBCR_CLK_OFF;
  H->GccHaltSe1    = SHENG_WN8030_CBCR_CLK_OFF;
  /* Put 19.2 MHz (src=0 TCXO, mode=0, hid=0) at DFS level 2; level 0/1 = 100/75 MHz */
  H->GccSe1PerfCfg[0] = (1u << 8) | 11u; /* 600 MHz * 2 / 12 = 100 MHz */
  H->GccSe1PerfCfg[1] = (6u << 8) | 7u;  /* 300 MHz * 2 / 8 = 75 MHz */
  H->GccSe1PerfCfg[2] = 0u;              /* 19.2 MHz TCXO */

  /* Hall sensors open (high) by default; GPIO 56 status = 1 */
  H->PinIo[SHENG_WN8030_GPIO_HALL_LID]    = 1u;
  H->PinIo[SHENG_WN8030_GPIO_HALL_TABLET] = 1u;
  H->PinIo[SHENG_WN8030_GPIO_STATUS]      = 1u;

  /* QUP2 SE1 GENI I2C defaults */
  H->SeReg[SHENG_GENI_FW_REVISION / 4u] = (SHENG_GENI_PROTO_I2C << 8) | 0x47u;
  H->SeReg[SHENG_GENI_DMA_MODE / 4u]    = 1u; /* verify driver forces back to 0 */
  H->SeReg[SHENG_GENI_HW_PARAM_0 / 4u]  = (MOCK_GENI_DEPTH << 16);
  H->SeReg[SHENG_GENI_HW_PARAM_1 / 4u]  = (MOCK_GENI_DEPTH << 16);
  H->BusCancelAck = 1;
  H->BusAbortAck  = 1;
  H->FailChunkAt  = -1;
}

static void
MockWn8030ProcessWrite (MOCK_HW *H, const uint8_t *Data, uint32_t Len)
{
  /* Chip must be powered (ldob12+ldob13) and out of reset + sleep! */
  assert ((H->PinIo[SHENG_WN8030_GPIO_RESET] & 2u) != 0u);
  assert ((H->PinIo[SHENG_WN8030_GPIO_SLEEP] & 2u) != 0u);

  if (!H->RomBooted) {
    if (Len == 2u && Data[0] == SHENG_WN8030_REG_WRITE) {
      H->LastRomCmd = Data[1];
      if (Data[1] == SHENG_WN8030_ROM_VERIFY) {
        H->RomState = SHENG_WN8030_ROM_STATE_VERIFIED;
      } else if (Data[1] == SHENG_WN8030_ROM_BOOT) {
        assert (H->RomState == SHENG_WN8030_ROM_STATE_VERIFIED);
        H->RomBooted = 1;
      }
    } else if (Len == 1u + SHENG_WN8030_HEADER_CMD_BYTES && Data[0] == SHENG_WN8030_REG_WRITE && Data[1] == 0x06u) {
      assert (memcmp (Data + 2u, "NANO IC", 7u) == 0);
      assert (Data[65] == ShengWn8030Sum8 (Data + 2u, 63u));
      H->UploadedCodeSize = ShengWn8030Le32 (Data + 19u);
      H->RomState = SHENG_WN8030_ROM_STATE_HEADER;
    } else if (Len == 1u + SHENG_WN8030_DATA_CMD_BYTES && Data[0] == SHENG_WN8030_REG_WRITE && Data[1] == 0x07u) {
      uint32_t Off = ((uint32_t)Data[2] << 24) | ((uint32_t)Data[3] << 16) | ((uint32_t)Data[4] << 8) | Data[5];
      uint32_t N   = ((uint32_t)Data[6] << 24) | ((uint32_t)Data[7] << 16) | ((uint32_t)Data[8] << 8) | Data[9];
      assert (Off + N <= sizeof (H->UploadedCode));
      memcpy (H->UploadedCode + Off, Data + 10u, N);
      H->ChunksReceived++;
    }
  } else {
    if (Len == 1u + SHENG_WN8030_COMMAND_BYTES && Data[0] == SHENG_WN8030_REG_WRITE) {
      assert (Data[1] == 0x32u && Data[3] == 0x4Eu && Data[4] == 0x31u && Data[5] == 0x80u && Data[6] == 0x38u);
      uint8_t PLen = Data[8];
      assert (Data[9u + PLen] == ShengWn8030Sum8 (Data + 3u, 6u + PLen));
      H->ControlsReceived++;
      H->LastControlCmd = Data[7];
      H->LastControlVal = (PLen > 0u) ? Data[9] : 0u;
    }
  }
}

static void
MockGeniRxRefill (MOCK_HW *H)
{
  while (H->RxLevel < MOCK_GENI_DEPTH && H->RxSent < H->RxTotal) {
    uint32_t Word = 0u;
    for (uint32_t k = 0u; k < 4u && H->RxSent < H->RxTotal; k++) {
      uint8_t B = (H->RxSent < H->RxStreamLen) ? H->RxStream[H->RxSent] : 0u;
      Word |= ((uint32_t)B) << (8u * k);
      H->RxSent++;
    }
    H->RxQ[(H->RxHead + H->RxLevel++) % 64u] = Word;
  }
  if (H->RxLevel > 0u) {
    if (H->RxLevel >= H->SeReg[SHENG_GENI_RX_WATERMARK / 4u]) {
      H->SeIrqStatus |= SHENG_GENI_M_RX_WATERMARK;
    }
    if (H->RxSent == H->RxTotal) {
      H->SeIrqStatus |= SHENG_GENI_M_RX_LAST;
    }
  }
  if (H->RxSent == H->RxTotal && H->SeActive) {
    H->SeIrqStatus |= SHENG_GENI_M_CMD_DONE;
    H->SeActive = 0;
  }
}

static uint32_t
MockRead32 (void *Ctx, uint64_t Addr)
{
  MOCK_HW *H = (MOCK_HW *)Ctx;

  /* Strictly forbid ANY apps_smmu access! */
  if (Addr >= 0x15000000ULL && Addr < 0x15200000ULL) {
    H->SmmuTouches++;
    return 0u;
  }

  /* AOP cmd-db */
  if (Addr >= SHENG_WN8030_PA_CMD_DB && Addr < SHENG_WN8030_PA_CMD_DB + SHENG_WN8030_CMD_DB_SIZE) {
    uint64_t Off = Addr - SHENG_WN8030_PA_CMD_DB;
    if ((Off & 3ULL) != 0ULL) { H->UnalignedCmdDb++; }
    return H->CmdDb[Off / 4ULL];
  }

  /* APPS RSC */
  if (Addr >= SHENG_WN8030_PA_APPS_RSC && Addr < SHENG_WN8030_PA_APPS_RSC + 0x10000ULL) {
    uint32_t Off = (uint32_t)(Addr - SHENG_WN8030_PA_APPS_RSC);
    if (Off == 0u) { return H->RscDrvId; }
    if (Off == SHENG_WN8030_RSC_TCS_OFFSET) { return H->RscIrqEn; }
    if (Off == SHENG_WN8030_RSC_TCS_OFFSET + 0x04u) { return H->RscIrqSt; }
    if (Off >= SHENG_WN8030_RSC_TCS_OFFSET) {
      uint32_t Rel    = Off - SHENG_WN8030_RSC_TCS_OFFSET;
      uint32_t TcsIdx = Rel / 672u;
      uint32_t TcsOff = Rel % 672u;
      if (TcsIdx < 4u) {
        uint32_t Major  = (H->RscDrvId >> 16) & 0xFFu;
        uint32_t Status = (Major >= 3u) ? 0x28u : 0x18u;
        uint32_t CStat  = ((Major >= 3u) ? 0x3Cu : 0x38u) + 4u;
        if (TcsOff == Status || TcsOff == CStat) {
          if (H->RscTriggerInFlight[TcsIdx]) {
            if (H->TotalStallUs < H->RscTriggerAtUs[TcsIdx] + 10ULL) {
              /* Sampled before 19.2 MHz XO CDC latch window! */
              H->RscEarlyPollOrClear++;
            } else {
              H->RscTriggerInFlight[TcsIdx] = 0;
              if (H->RscHangAfterTrigger) {
                H->RscTcsStatus[TcsIdx]  = 0u; /* Hung mid-flight (CONTROLLER_IDLE=0) */
                H->RscTcsCmdStat[TcsIdx] = 0u;
              } else {
                H->RscTcsStatus[TcsIdx]  = 1u;
                H->RscTcsCmdStat[TcsIdx] = (1u << 16);
                if (!H->RscMuteIrq) {
                  H->RscIrqSt |= (1u << TcsIdx);
                }
              }
            }
          }
          if (TcsOff == Status) { return H->RscTcsBusy ? 0u : H->RscTcsStatus[TcsIdx]; }
          return H->RscTcsCmdStat[TcsIdx];
        }
      }
    }
    return 0u;
  }

  /* GCC */
  if (Addr >= SHENG_WN8030_PA_GCC && Addr < SHENG_WN8030_PA_GCC + 0x100000ULL) {
    uint32_t Off = (uint32_t)(Addr - SHENG_WN8030_PA_GCC);
    if (Off == SHENG_WN8030_GCC_GPLL0_MODE)   { return H->GccGpll0Mode; }
    if (Off == SHENG_WN8030_GCC_GPLL0_ENABLE) { return H->GccGpll0Enable; }
    if (Off == SHENG_WN8030_GCC_QUP2_VOTE)    { return H->GccQup2Vote; }
    if (Off == SHENG_WN8030_GCC_HALT_CORE)    { return H->GccHaltCore; }
    if (Off == SHENG_WN8030_GCC_HALT_S_AHB)   { return H->GccHaltSAhb; }
    if (Off == SHENG_WN8030_GCC_HALT_M_AHB)   { return H->GccHaltMAhb; }
    if (Off == SHENG_WN8030_GCC_HALT_CORE_2X) { return H->GccHaltCore2x; }
    if (Off == SHENG_WN8030_GCC_HALT_SE1)     { return H->GccHaltSe1; }
    if (Off >= SHENG_WN8030_GCC_SE1_RCG + 0x1Cu && Off < SHENG_WN8030_GCC_SE1_RCG + 0x3Cu) {
      return H->GccSe1PerfCfg[(Off - (SHENG_WN8030_GCC_SE1_RCG + 0x1Cu)) / 4u];
    }
    if (Off >= SHENG_WN8030_GCC_SE1_RCG + 0x5Cu && Off < SHENG_WN8030_GCC_SE1_RCG + 0x7Cu) {
      return H->GccSe1PerfM[(Off - (SHENG_WN8030_GCC_SE1_RCG + 0x5Cu)) / 4u];
    }
    if (Off >= SHENG_WN8030_GCC_SE1_RCG + 0x9Cu && Off < SHENG_WN8030_GCC_SE1_RCG + 0xBCu) {
      return H->GccSe1PerfN[(Off - (SHENG_WN8030_GCC_SE1_RCG + 0x9Cu)) / 4u];
    }
    return 0u;
  }

  /* TLMM */
  if (Addr >= SHENG_WN8030_PA_TLMM && Addr < SHENG_WN8030_PA_TLMM + 0x200000ULL) {
    uint32_t Off = (uint32_t)(Addr - SHENG_WN8030_PA_TLMM);
    uint32_t Pin = Off / SHENG_WN8030_TLMM_STRIDE;
    uint32_t Reg = Off % SHENG_WN8030_TLMM_STRIDE;
    assert (Pin < 200u);
    if (Reg == SHENG_WN8030_TLMM_CTL)         { return H->PinCtl[Pin]; }
    if (Reg == SHENG_WN8030_TLMM_IO)          {
      if (Pin == SHENG_WN8030_GPIO_IRQ && H->HoldPinHigh) { return 1u; }
      return H->PinIo[Pin];
    }
    if (Reg == SHENG_WN8030_TLMM_INTR_CFG)    { return H->PinIntrCfg[Pin]; }
    if (Reg == SHENG_WN8030_TLMM_INTR_STATUS) { return H->PinIntrSt[Pin]; }
    return 0u;
  }

  /* QUP2 SE1 GENI I2C */
  if (Addr >= SHENG_WN8030_PA_QUP2_SE1 && Addr < SHENG_WN8030_PA_QUP2_SE1 + 0x1000ULL) {
    /* Must NEVER touch SE1 while clocks are halted! */
    assert ((H->GccHaltSe1 & SHENG_WN8030_CBCR_CLK_OFF) == 0u);
    uint32_t Reg = (uint32_t)(Addr - SHENG_WN8030_PA_QUP2_SE1);
    if (Reg == SHENG_GENI_STATUS) {
      return H->SeActive ? 1u : 0u;
    }
    if (Reg == SHENG_GENI_M_IRQ_STATUS) {
      if (H->SeActive && !H->BusMute && H->SeOp == SHENG_GENI_OP_WRITE && H->TxLevel > 0u) {
        H->TxLevel = 0u;
        if (H->TxBytes == H->SeLen) {
          uint32_t DoneLen = H->TxBytes;
          H->TxBytes = 0u;
          H->SeActive = 0;
          int IsFailChunk = (H->FailChunkAt >= 0 && DoneLen == 1u + SHENG_WN8030_DATA_CMD_BYTES &&
                             H->TxAccum[1] == 0x07u && (int)H->ChunksReceived == H->FailChunkAt);
          if (H->ForceNack || IsFailChunk) {
            H->SeIrqStatus |= (1u << 10) | SHENG_GENI_M_CMD_DONE;
          } else {
            MockWn8030ProcessWrite (H, H->TxAccum, DoneLen);
            H->SeIrqStatus |= SHENG_GENI_M_CMD_DONE;
          }
        } else if (H->SeReg[SHENG_GENI_TX_WATERMARK / 4u] != 0u) {
          H->SeIrqStatus |= SHENG_GENI_M_TX_WATERMARK;
        }
      }
      if (H->SeActive && !H->BusMute && H->SeOp == SHENG_GENI_OP_READ && H->RxTotal > 0u) {
        MockGeniRxRefill (H);
      }
      return H->SeIrqStatus;
    }
    if (Reg == SHENG_GENI_TX_FIFO_STATUS) { return H->TxLevel; }
    if (Reg == SHENG_GENI_RX_FIFO_STATUS) { return H->RxLevel; }
    if (Reg == SHENG_GENI_RX_FIFO) {
      assert (H->RxLevel > 0u);
      uint32_t W = H->RxQ[H->RxHead++ % 64u];
      H->RxLevel--;
      return W;
    }
    return H->SeReg[Reg / 4u];
  }

  assert (0 && "Unexpected MMIO read address!");
  return 0u;
}

static void
MockWrite32 (void *Ctx, uint64_t Addr, uint32_t Val)
{
  MOCK_HW *H = (MOCK_HW *)Ctx;

  if (Addr >= 0x15000000ULL && Addr < 0x15200000ULL) {
    H->SmmuTouches++;
    return;
  }

  /* APPS RSC */
  if (Addr >= SHENG_WN8030_PA_APPS_RSC && Addr < SHENG_WN8030_PA_APPS_RSC + 0x10000ULL) {
    uint32_t Off = (uint32_t)(Addr - SHENG_WN8030_PA_APPS_RSC);
    if (Off == SHENG_WN8030_RSC_TCS_OFFSET) {
      if ((Val & (1u << SHENG_WN8030_RSC_TCS_INDEX)) != 0u) {
        H->RscIrqBit2EverSet++;
      }
      H->RscIrqEn = Val;
      return;
    }
    if (Off == SHENG_WN8030_RSC_TCS_OFFSET + 0x08u) {
      H->RscIrqSt &= ~Val;
      return;
    }
    uint32_t Rel    = Off - SHENG_WN8030_RSC_TCS_OFFSET;
    uint32_t TcsIdx = Rel / 672u;
    uint32_t TcsOff = Rel % 672u;
    assert (TcsIdx < 4u);
    uint32_t Major = (H->RscDrvId >> 16) & 0xFFu;
    uint32_t Ctrl  = (Major >= 3u) ? 0x24u : 0x14u;
    uint32_t CmdEn = (Major >= 3u) ? 0x2Cu : 0x1Cu;
    uint32_t Wait  = (Major >= 3u) ? 0x20u : 0x10u;
    uint32_t MsgId = (Major >= 3u) ? 0x34u : 0x30u;
    uint32_t CAddr = (Major >= 3u) ? 0x38u : 0x34u;
    uint32_t CData = (Major >= 3u) ? 0x3Cu : 0x38u;
    if (TcsOff == Ctrl) {
      if (H->RscTriggerInFlight[TcsIdx]) {
        H->RscEarlyPollOrClear++;
        H->RscCtrlWritesWhileBusy++;
      }
      if (H->RscTcsBusy || (H->RscTcsStatus[TcsIdx] & 1u) == 0u) {
        H->RscCtrlWritesWhileBusy++;
      }
      H->RscTcsCtrl[TcsIdx] = Val;
      if ((Val & ((1u << 16) | (1u << 24))) == ((1u << 16) | (1u << 24))) {
        assert (H->RscWriteCount < 32u);
        H->RscAddrLog[H->RscWriteCount] = H->RscTcsAddr[TcsIdx];
        H->RscValLog[H->RscWriteCount]  = H->RscTcsData[TcsIdx];
        H->RscWriteCount++;
        H->RscTriggerInFlight[TcsIdx] = 1;
        H->RscTriggerAtUs[TcsIdx]     = H->TotalStallUs;
      }
    } else if (TcsOff == CmdEn) {
      /* Read-only CMD0_STATUS stays sticky across CmdEn=0 on real SM8550 hardware. */
      H->RscTcsCmdEn[TcsIdx] = Val;
    }
    else if (TcsOff == Wait)    { H->RscTcsWait[TcsIdx]  = Val; }
    else if (TcsOff == MsgId)   { H->RscTcsMsgId[TcsIdx] = Val; }
    else if (TcsOff == CAddr)   { H->RscTcsAddr[TcsIdx]  = Val; }
    else if (TcsOff == CData)   { H->RscTcsData[TcsIdx]  = Val; }
    return;
  }

  /* GCC */
  if (Addr >= SHENG_WN8030_PA_GCC && Addr < SHENG_WN8030_PA_GCC + 0x100000ULL) {
    uint32_t Off = (uint32_t)(Addr - SHENG_WN8030_PA_GCC);
    if (Off == SHENG_WN8030_GCC_GPLL0_ENABLE) { H->GccGpll0Enable = Val; return; }
    if (Off == SHENG_WN8030_GCC_QUP2_VOTE) {
      H->GccQup2Vote = Val;
      if (!H->GccStuckClocks && (Val & SHENG_WN8030_GCC_QUP2_VOTE_BITS) == SHENG_WN8030_GCC_QUP2_VOTE_BITS) {
        H->GccHaltCore   = 0u;
        H->GccHaltSAhb   = 0u;
        H->GccHaltMAhb   = 0u;
        H->GccHaltCore2x = 0u;
        H->GccHaltSe1    = 0u;
      }
      return;
    }
    return;
  }

  /* TLMM */
  if (Addr >= SHENG_WN8030_PA_TLMM && Addr < SHENG_WN8030_PA_TLMM + 0x200000ULL) {
    uint32_t Off = (uint32_t)(Addr - SHENG_WN8030_PA_TLMM);
    uint32_t Pin = Off / SHENG_WN8030_TLMM_STRIDE;
    uint32_t Reg = Off % SHENG_WN8030_TLMM_STRIDE;
    assert (Pin < 200u);
    if (Reg == SHENG_WN8030_TLMM_CTL) { H->PinCtl[Pin] = Val; }
    else if (Reg == SHENG_WN8030_TLMM_IO) {
      H->PinIo[Pin] = Val;
      if (Pin == SHENG_WN8030_GPIO_RESET && (Val & 2u) == 0u) {
        /* Asserting reset puts WN8030 back into cold Boot ROM Idle! */
        H->RomBooted      = 0;
        H->RomState       = SHENG_WN8030_ROM_STATE_IDLE;
        H->ChunksReceived = 0u;
        H->PendingHead    = 0u;
        H->PendingCount   = 0u;
      }
    }
    else if (Reg == SHENG_WN8030_TLMM_INTR_CFG)    { H->PinIntrCfg[Pin] = Val; }
    else if (Reg == SHENG_WN8030_TLMM_INTR_STATUS) { H->PinIntrSt[Pin]  = Val; }
    return;
  }

  /* QUP2 SE1 GENI I2C */
  if (Addr >= SHENG_WN8030_PA_QUP2_SE1 && Addr < SHENG_WN8030_PA_QUP2_SE1 + 0x1000ULL) {
    assert ((H->GccHaltSe1 & SHENG_WN8030_CBCR_CLK_OFF) == 0u);
    uint32_t Reg = (uint32_t)(Addr - SHENG_WN8030_PA_QUP2_SE1);
    if ((Reg == SHENG_GENI_CLK_SEL || Reg == SHENG_GENI_FORCE_DEFAULT ||
         Reg == SHENG_GENI_SER_M_CLK_CFG || Reg == SHENG_GENI_SCL_COUNTERS) && H->SeActive) {
      H->SeClkSelWhileActive++;
    }
    if (Reg == SHENG_GENI_M_IRQ_CLEAR) {
      H->SeIrqStatus &= ~Val;
      return;
    }
    if (Reg == SHENG_GENI_M_CMD0) {
      if (H->SeActive) {
        H->SeIrqStatus |= SHENG_GENI_M_ILLEGAL_CMD | SHENG_GENI_M_CMD_DONE;
        return;
      }
      H->SeOp   = (Val >> 27) & 0x1Fu;
      H->SeAddr = (Val >> 9) & 0x7Fu;
      H->SeHold = (Val & SHENG_GENI_STOP_STRETCH) != 0u ? 1 : 0;
      assert (H->SeAddr == SHENG_WN8030_I2C_ADDR);
      H->SeActive = 1;
      if (H->SeOp == SHENG_GENI_OP_WRITE) {
        H->SeLen   = H->SeReg[SHENG_GENI_TX_LEN / 4u];
        H->TxBytes = 0u;
        H->TxLevel = 0u;
        if (!H->BusMute && H->SeReg[SHENG_GENI_TX_WATERMARK / 4u] != 0u) {
          H->SeIrqStatus |= SHENG_GENI_M_TX_WATERMARK;
        }
      } else if (H->SeOp == SHENG_GENI_OP_READ) {
        uint32_t N = H->SeReg[SHENG_GENI_RX_LEN / 4u];
        if (H->BusMute) {
          return;
        }
        if (H->ForceNack) {
          H->SeIrqStatus |= (1u << 10) | SHENG_GENI_M_CMD_DONE;
          H->SeActive = 0;
          return;
        }
        memset (H->RxStream, 0, sizeof (H->RxStream));
        if (!H->RomBooted && N == 1u) {
          if (H->LastRomCmd == SHENG_WN8030_ROM_ID) {
            if (H->BadIdAttempts > 0) {
              H->BadIdAttempts--;
              H->RxStream[0] = 0xFFu;
            } else {
              H->RxStream[0] = SHENG_WN8030_BOOT_ID;
            }
          } else if (H->LastRomCmd == SHENG_WN8030_ROM_STATE) {
            H->RxStream[0] = H->RomState;
          }
          H->RxStreamLen = 1u;
        } else if (H->RomBooted && N == SHENG_WN8030_FRAME_BYTES) {
          if (H->PendingCount > 0u) {
            memcpy (H->RxStream, H->PendingFrames[H->PendingHead], SHENG_WN8030_FRAME_BYTES);
            H->PendingHead = (H->PendingHead + 1u) % 16u;
            H->PendingCount--;
            /* If another frame is queued, simulate next rising edge immediately */
            if (H->PendingCount > 0u && (H->PinIntrCfg[SHENG_WN8030_GPIO_IRQ] & (1u << 4)) != 0u) {
              H->PinIntrSt[SHENG_WN8030_GPIO_IRQ] = 1u;
            }
          }
          H->RxStreamLen = SHENG_WN8030_FRAME_BYTES;
        }
        H->RxTotal = N;
        H->RxSent  = 0u;
        H->RxHead  = 0u;
        H->RxLevel = 0u;
        MockGeniRxRefill (H);
      }
      return;
    }
    if (Reg == SHENG_GENI_TX_WATERMARK) {
      H->SeReg[Reg / 4u] = Val;
      if (Val != 0u && H->SeActive && H->SeOp == SHENG_GENI_OP_WRITE && !H->BusMute) {
        H->SeIrqStatus |= SHENG_GENI_M_TX_WATERMARK;
      }
      return;
    }
    if (Reg == SHENG_GENI_TX_FIFO) {
      assert (H->SeActive && H->SeOp == SHENG_GENI_OP_WRITE);
      for (uint32_t k = 0u; k < 4u && H->TxBytes < H->SeLen; k++) {
        H->TxAccum[H->TxBytes++] = (uint8_t)((Val >> (8u * k)) & 0xFFu);
      }
      H->TxLevel++;
      assert (H->TxLevel <= MOCK_GENI_DEPTH);
      if (H->TxLevel > H->TxPeak) { H->TxPeak = H->TxLevel; }
      return;
    }
    if (Reg == SHENG_GENI_M_CMD_CTRL) {
      if ((Val & SHENG_GENI_CMD_CTRL_CANCEL) != 0u && H->BusCancelAck) {
        H->SeActive = 0;
        H->SeIrqStatus |= SHENG_GENI_M_CMD_CANCEL;
      }
      if ((Val & SHENG_GENI_CMD_CTRL_ABORT) != 0u && H->BusAbortAck) {
        H->SeActive = 0;
        H->SeIrqStatus |= SHENG_GENI_M_CMD_ABORT;
      }
      return;
    }
    H->SeReg[Reg / 4u] = Val;
    return;
  }

  assert (0 && "Unexpected MMIO write address!");
}

static void
MockStallUs (void *Ctx, uint32_t Us)
{
  MOCK_HW *H = (MOCK_HW *)Ctx;
  H->TotalStallUs += (uint64_t)Us;
}

static SHENG_WN8030_OPS
MockOps (MOCK_HW *H)
{
  SHENG_WN8030_OPS Ops;
  Ops.Read32  = MockRead32;
  Ops.Write32 = MockWrite32;
  Ops.StallUs = MockStallUs;
  Ops.Ctx     = H;
  return Ops;
}

/* ---------------- Synthetic Firmware & Frame Builders ---------------- */

static uint8_t *
BuildSynthFirmware (uint32_t TotalSize, uint32_t CodeSize)
{
  uint8_t *Img = (uint8_t *)calloc (1u, TotalSize);
  assert (Img != NULL);
  uint8_t *H = Img + SHENG_WN8030_IMAGE_HEADER;
  memcpy (H, "NANO IC", 7u);
  H[21] = 0x44u; H[22] = 0x00u; H[23] = 0x00u; H[24] = 0x1Fu; /* entry point */
  H[25] = 0x4Cu; H[26] = 0x12u; H[27] = 0x06u; H[28] = 0x32u; /* PID/VID */
  H[29] = 37u;   H[30] = 1u;                                  /* version */
  uint32_t Sum = 0u;
  for (uint32_t i = 0u; i < CodeSize; i++) {
    uint8_t B = (uint8_t)((i * 37u + 19u) & 0xFFu);
    Img[SHENG_WN8030_IMAGE_CODE + i] = B;
    Sum += B;
  }
  ShengWn8030PutLe32 (H + 48u, CodeSize);
  ShengWn8030PutLe32 (H + 52u, Sum);
  return Img;
}

static void
MakeKbdFrame (uint8_t Out[SHENG_WN8030_FRAME_BYTES], uint8_t Mod, const uint8_t Keys[6])
{
  memset (Out, 0, SHENG_WN8030_FRAME_BYTES);
  Out[0] = 0x57u;
  Out[2] = 0x0Au;
  Out[3] = SHENG_WN8030_KEYBOARD_ID;
  Out[4] = Mod;
  Out[5] = 0x00u;
  for (uint32_t i = 0u; i < 6u; i++) {
    Out[6u + i] = Keys[i];
  }
}

static void
MakeAttachFrame (uint8_t Out[SHENG_WN8030_FRAME_BYTES], uint8_t StateByte)
{
  memset (Out, 0, SHENG_WN8030_FRAME_BYTES);
  Out[0]  = 0x57u;
  Out[2]  = 0x10u;
  Out[3]  = 0x24u;
  Out[5]  = 0x38u;
  Out[6]  = 0x80u;
  Out[7]  = 0xA2u;
  Out[12] = StateByte;
}

/* ---------------- Test Cases ---------------- */

static void
TestCodecAndValidation (void)
{
  /* 1. Image check: realistic 82,524 B image with 49,756 B code (99 chunks!) */
  const uint32_t RealTotal = 82524u;
  const uint32_t RealCode  = 49756u;
  uint8_t *Img = BuildSynthFirmware (RealTotal, RealCode);
  uint32_t CodeOut = 0u;
  assert (ShengWn8030ImageCheck (Img, RealTotal, &CodeOut) == 0 && CodeOut == RealCode);
  assert (ShengWn8030ImageCheck (NULL, RealTotal, NULL) == -1);
  assert (ShengWn8030ImageCheck (Img, SHENG_WN8030_IMAGE_MIN - 1u, NULL) == -1);
  assert (ShengWn8030ImageCheck (Img, SHENG_WN8030_IMAGE_MAX + 1u, NULL) == -1);

  Img[SHENG_WN8030_IMAGE_HEADER] = 'X';
  assert (ShengWn8030ImageCheck (Img, RealTotal, NULL) == -2);
  Img[SHENG_WN8030_IMAGE_HEADER] = 'N';

  ShengWn8030PutLe32 (Img + SHENG_WN8030_IMAGE_HEADER + 48u, 0u);
  assert (ShengWn8030ImageCheck (Img, RealTotal, NULL) == -3);
  ShengWn8030PutLe32 (Img + SHENG_WN8030_IMAGE_HEADER + 48u, RealTotal - SHENG_WN8030_IMAGE_CODE + 1u);
  assert (ShengWn8030ImageCheck (Img, RealTotal, NULL) == -3);
  ShengWn8030PutLe32 (Img + SHENG_WN8030_IMAGE_HEADER + 48u, RealCode);

  Img[SHENG_WN8030_IMAGE_CODE + 123u] ^= 0x01u;
  assert (ShengWn8030ImageCheck (Img, RealTotal, NULL) == -4);
  Img[SHENG_WN8030_IMAGE_CODE + 123u] ^= 0x01u;

  /* 2. Header command framing & checksums */
  uint8_t Cmd[1u + SHENG_WN8030_DATA_CMD_BYTES];
  assert (ShengWn8030BuildHeaderCmd (Cmd, Img, RealCode) == 66u);
  assert (Cmd[0] == 0x5Cu && Cmd[1] == 0x06u && memcmp (Cmd + 2u, "NANO IC", 7u) == 0);
  assert (ShengWn8030Le16 (Cmd + 9u) == 0x8140u);
  assert (ShengWn8030Le32 (Cmd + 11u) == 0x2345u);
  assert (ShengWn8030Le32 (Cmd + 15u) == 0x40u);
  assert (ShengWn8030Le32 (Cmd + 19u) == RealCode);
  assert (ShengWn8030Le32 (Cmd + 54u) == ShengWn8030Sum32 (Img + SHENG_WN8030_IMAGE_CODE, RealCode));
  assert (Cmd[65] == ShengWn8030Sum8 (Cmd + 2u, 63u));

  /* 3. Data chunk framing across all 99 chunks */
  uint32_t Off = 0u, Next = 0u, Chunks = 0u, Copied = 0u;
  while (ShengWn8030BuildDataCmd (Cmd, Img, RealCode, Off, &Next) == 513u) {
    uint32_t WireOff = ((uint32_t)Cmd[2] << 24) | ((uint32_t)Cmd[3] << 16) | ((uint32_t)Cmd[4] << 8) | Cmd[5];
    uint32_t WireLen = ((uint32_t)Cmd[6] << 24) | ((uint32_t)Cmd[7] << 16) | ((uint32_t)Cmd[8] << 8) | Cmd[9];
    uint32_t ExpLen  = (RealCode - Off < 503u) ? (RealCode - Off) : 503u;
    assert (Cmd[0] == 0x5Cu && Cmd[1] == 0x07u && WireOff == Off && WireLen == ExpLen);
    assert (memcmp (Cmd + 10u, Img + SHENG_WN8030_IMAGE_CODE + Off, ExpLen) == 0);
    for (uint32_t z = 10u + ExpLen; z < 513u; z++) { assert (Cmd[z] == 0u); }
    Copied += ExpLen;
    Off = Next;
    Chunks++;
  }
  assert (Chunks == 99u && Copied == RealCode && ShengWn8030BuildDataCmd (Cmd, Img, RealCode, RealCode, &Next) == 0u);

  /* 4. Control command framing */
  uint8_t One = 1u;
  assert (ShengWn8030BuildControlCmd (Cmd, SHENG_WN8030_CMD_KEYBOARD_POWER, &One, 1u) == 67u);
  const uint8_t ExpPwr[] = { 0x5Cu, 0x32u, 0x00u, 0x4Eu, 0x31u, 0x80u, 0x38u, 0x25u, 0x01u, 0x01u, 0x5Eu };
  assert (memcmp (Cmd, ExpPwr, sizeof (ExpPwr)) == 0);
  for (uint32_t z = sizeof (ExpPwr); z < 67u; z++) { assert (Cmd[z] == 0u); }
  uint8_t TooBig[58];
  memset (TooBig, 0, sizeof (TooBig));
  assert (ShengWn8030BuildControlCmd (Cmd, 0x25u, TooBig, 58u) == 0u);
  assert (ShengWn8030BuildControlCmd (Cmd, 0x25u, NULL, 1u) == 0u);

  free (Img);
  printf ("[PASS] 1. NANO IC image validation + 66B header + 99x513B chunks + 67B control framing\n");
}

static void
TestFrameParserAndHidDebounce (void)
{
  uint8_t Frame[SHENG_WN8030_FRAME_BYTES];
  SHENG_WN8030_FRAME F;

  /* Invalid & empty frames */
  memset (Frame, 0, sizeof (Frame));
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameInvalid);
  Frame[0] = 0x57u;
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameInvalid);

  /* Keyboard, consumer, touchpad, attach, accel, auth, other */
  uint8_t Keys[6] = { 0x52u, 0u, 0u, 0u, 0u, 0u };
  MakeKbdFrame (Frame, 0u, Keys);
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameKeyboard && F.Length == 9u && F.Report[3] == 0x52u);

  Frame[3] = SHENG_WN8030_CONSUMER_ID;
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameConsumer && F.Length == 3u);
  Frame[3] = SHENG_WN8030_TOUCHPAD_ID;
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameTouchpad && F.Length == 21u);

  MakeAttachFrame (Frame, 0x23u);
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameAttach && F.Attached == 1);
  MakeAttachFrame (Frame, 0x00u);
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameAttach && F.Attached == 0);
  MakeAttachFrame (Frame, 0x01u);
  assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameAttach && F.Attached == -1);

  Frame[7] = 0x24u; assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameAuth);
  Frame[7] = 0x31u; assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameAuth);
  Frame[7] = 0x32u; assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameAuth);
  Frame[7] = 0x64u; Frame[8] = 0x06u; assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameAccel);
  Frame[8] = 0x05u; assert (ShengWn8030ParseFrame (Frame, &F) == ShengWn8030FrameOther);

  /* HID key map completeness */
  SHENG_WN8030_KEY K;
  assert (ShengWn8030MapHidKey (0x52u, &K) && K.ScanCode == SHENG_WN8030_SCAN_UP    && K.UnicodeChar == 0u);
  assert (ShengWn8030MapHidKey (0x51u, &K) && K.ScanCode == SHENG_WN8030_SCAN_DOWN  && K.UnicodeChar == 0u);
  assert (ShengWn8030MapHidKey (0x50u, &K) && K.ScanCode == SHENG_WN8030_SCAN_LEFT  && K.UnicodeChar == 0u);
  assert (ShengWn8030MapHidKey (0x4Fu, &K) && K.ScanCode == SHENG_WN8030_SCAN_RIGHT && K.UnicodeChar == 0u);
  assert (ShengWn8030MapHidKey (0x28u, &K) && K.ScanCode == 0u && K.UnicodeChar == SHENG_WN8030_CHAR_CR);
  assert (ShengWn8030MapHidKey (0x58u, &K) && K.ScanCode == 0u && K.UnicodeChar == SHENG_WN8030_CHAR_CR);
  assert (ShengWn8030MapHidKey (0x2Cu, &K) && K.ScanCode == 0u && K.UnicodeChar == (uint16_t)' ');
  assert (ShengWn8030MapHidKey (0x29u, &K) && K.ScanCode == SHENG_WN8030_SCAN_ESC   && K.UnicodeChar == 0u);
  for (uint8_t d = 0u; d < 6u; d++) {
    assert (ShengWn8030MapHidKey ((uint8_t)(0x1Eu + d), &K) && K.ScanCode == 0u && K.UnicodeChar == (uint16_t)('1' + d));
  }
  assert (ShengWn8030MapHidKey (0x07u, &K) && K.ScanCode == 0u && K.UnicodeChar == (uint16_t)'d');
  assert (!ShengWn8030MapHidKey (0x04u, &K)); /* 'a' unmapped */

  /* Press-edge debounce + multi-key rollover across report[3..8] + ErrorRollOver immunity */
  SHENG_WN8030_CTX Ctx;
  ShengWn8030Zero (&Ctx, (uint32_t)sizeof (Ctx));
  uint8_t R1[9] = { 0x05u, 0u, 0u, 0x52u, 0u, 0u, 0u, 0u, 0u }; /* Press Up */
  assert (ShengWn8030ProcessKeyboardReport (&Ctx, R1) == 1u);
  /* Holding Up across 5 frames must emit ZERO extra keys */
  for (int i = 0; i < 5; i++) {
    assert (ShengWn8030ProcessKeyboardReport (&Ctx, R1) == 0u);
  }
  /* Rollover: hold Up in slot 0, press Down in slot 1, press '3' in slot 5 (plus duplicate Down in slot 2!) */
  uint8_t R2[9] = { 0x05u, 0u, 0u, 0x52u, 0x51u, 0x51u, 0u, 0u, 0x20u };
  assert (ShengWn8030ProcessKeyboardReport (&Ctx, R2) == 2u);
  /* ErrorRollOver (all 0x01) must be ignored without wiping PrevKeys */
  uint8_t RErr[9] = { 0x05u, 0u, 0u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u };
  assert (ShengWn8030ProcessKeyboardReport (&Ctx, RErr) == 0u);
  /* Continuing to hold Up + Down + '3' after ErrorRollOver emits ZERO repeats */
  assert (ShengWn8030ProcessKeyboardReport (&Ctx, R2) == 0u);
  /* Release Up, keep Down, press Enter */
  uint8_t R3[9] = { 0x05u, 0u, 0u, 0x51u, 0x28u, 0u, 0u, 0u, 0u };
  assert (ShengWn8030ProcessKeyboardReport (&Ctx, R3) == 1u);
  /* Release all, then re-press Up -> fires new press edge */
  uint8_t RRel[9] = { 0x05u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
  assert (ShengWn8030ProcessKeyboardReport (&Ctx, RRel) == 0u);
  assert (ShengWn8030ProcessKeyboardReport (&Ctx, R1) == 1u);

  assert (ShengWn8030PopKey (&Ctx, &K) && K.ScanCode == SHENG_WN8030_SCAN_UP);
  assert (ShengWn8030PopKey (&Ctx, &K) && K.ScanCode == SHENG_WN8030_SCAN_DOWN);
  assert (ShengWn8030PopKey (&Ctx, &K) && K.UnicodeChar == (uint16_t)'3');
  assert (ShengWn8030PopKey (&Ctx, &K) && K.UnicodeChar == SHENG_WN8030_CHAR_CR);
  assert (ShengWn8030PopKey (&Ctx, &K) && K.ScanCode == SHENG_WN8030_SCAN_UP);
  assert (!ShengWn8030PopKey (&Ctx, &K));

  /* Queue overflow wraps cleanly keeping latest 16 keys */
  for (uint32_t i = 0u; i < 24u; i++) {
    SHENG_WN8030_KEY P = { 0u, (uint16_t)('A' + i) };
    ShengWn8030QueuePush (&Ctx, P);
  }
  assert (Ctx.QueueCount == SHENG_WN8030_KEY_QUEUE_CAP);
  for (uint32_t i = 8u; i < 24u; i++) {
    assert (ShengWn8030PopKey (&Ctx, &K) && K.UnicodeChar == (uint16_t)('A' + i));
  }
  assert (!ShengWn8030PopKey (&Ctx, &K));

  printf ("[PASS] 2. 68B frame parser + HID key map + press-edge debounce + rollover + queue wrap\n");
}

static void
TestFullBringupServeAndTeardown (uint32_t DrvMajor, uint32_t Khz)
{
  MOCK_HW Hw;
  MockHwInit (&Hw, DrvMajor);
  /* Simulate a stale active GENI transfer + stale IRQs + pre-set RSC bit 2 from warm reboot!
   * Driver MUST cancel GENI before CLK_SEL, clear RSC bit 2 while preserving bit 1, and NEVER set bit 2! */
  Hw.SeActive = 1;
  Hw.SeReg[SHENG_GENI_M_IRQ_EN / 4u]  = 0xFFFFFFFFu;
  Hw.SeReg[SHENG_GENI_SE_IRQ_EN / 4u] = SHENG_GENI_SE_M_IRQ_EN;
  Hw.RscIrqEn = (1u << 1) | (1u << SHENG_WN8030_RSC_TCS_INDEX);

  uint8_t *Img = BuildSynthFirmware (82524u, 49756u);
  SHENG_WN8030_CTX Ctx;
  SHENG_WN8030_OPS Ops = MockOps (&Hw);

  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, Khz) == 1);
  assert (Ctx.Active == 1u && Ctx.FirmwareBooted == 1u && Ctx.RomId == SHENG_WN8030_BOOT_ID);
  assert (Ctx.StatusPinLevel == 1u);
  assert (Hw.SmmuTouches == 0u && Hw.UnalignedCmdDb == 0u);
  assert (Hw.RscIrqBit2EverSet == 0u && Hw.RscCtrlWritesWhileBusy == 0u && Hw.RscEarlyPollOrClear == 0u);
  assert (Hw.RscIrqEn == (1u << 1)); /* Bit 2 cleared, bit 1 (ADSP TCS 1) preserved! */
  assert (Hw.SeClkSelWhileActive == 0u); /* Active GENI transfer cancelled BEFORE CLK_SEL! */

  /* Verify RPMh TCS 2 voted ldob12 (1800 mV) + ldob13 (3296 mV) and returned TCS 2 to idle */
  assert (Hw.RscWriteCount == 6u);
  assert (Hw.RscAddrLog[0] == 0x40128u && Hw.RscValLog[0] == 7u);
  assert (Hw.RscAddrLog[1] == 0x40120u && Hw.RscValLog[1] == 1800u);
  assert (Hw.RscAddrLog[2] == 0x40124u && Hw.RscValLog[2] == 1u);
  assert (Hw.RscAddrLog[3] == 0x40138u && Hw.RscValLog[3] == 7u);
  assert (Hw.RscAddrLog[4] == 0x40130u && Hw.RscValLog[4] == 3296u);
  assert (Hw.RscAddrLog[5] == 0x40134u && Hw.RscValLog[5] == 1u);
  assert (Hw.RscTcsCtrl[SHENG_WN8030_RSC_TCS_INDEX] == 0u && Hw.RscTcsCmdEn[SHENG_WN8030_RSC_TCS_INDEX] == 0u);

  /* Verify GENI pure FIFO mode, DFS level 2 selected, zero DMA, SPI 583 masked, TLMM IRQ_EN=0 */
  assert (Hw.SeReg[SHENG_GENI_DMA_MODE / 4u] == 0u);
  assert (Hw.SeReg[SHENG_GENI_SE_GSI_EVENT_EN / 4u] == 0u);
  assert (Hw.SeReg[SHENG_GENI_M_IRQ_EN / 4u] == 0u);
  assert ((Hw.SeReg[SHENG_GENI_SE_IRQ_EN / 4u] & SHENG_GENI_SE_M_IRQ_EN) == 0u);
  assert (Hw.SeReg[SHENG_GENI_CLK_SEL / 4u] == 2u);
  assert ((Hw.PinIntrCfg[SHENG_WN8030_GPIO_IRQ] & 1u) == 0u);
  assert ((Hw.PinIntrCfg[SHENG_WN8030_GPIO_IRQ] & (1u << 4)) != 0u);

  /* Verify all 99 chunks uploaded byte-for-byte identical + KEYBOARD_POWER=1 sent */
  assert (Hw.RomBooted == 1 && Hw.ChunksReceived == 99u && Hw.UploadedCodeSize == 49756u);
  assert (memcmp (Hw.UploadedCode, Img + SHENG_WN8030_IMAGE_CODE, 49756u) == 0);
  assert (Hw.TxPeak == MOCK_GENI_DEPTH);
  assert (Hw.ControlsReceived == 1u && Hw.LastControlCmd == SHENG_WN8030_CMD_KEYBOARD_POWER && Hw.LastControlVal == 1u);

  /* Inject Attach(1) + Down + Enter + 'd' frames via GPIO 62 latched edges */
  uint8_t F[SHENG_WN8030_FRAME_BYTES];
  MakeAttachFrame (F, 0x23u);
  MockQueueFrame (&Hw, F);
  uint8_t KDown[6]  = { 0x51u, 0u, 0u, 0u, 0u, 0u };
  uint8_t KEnter[6] = { 0x28u, 0u, 0u, 0u, 0u, 0u };
  uint8_t KD[6]     = { 0x07u, 0u, 0u, 0u, 0u, 0u };
  uint8_t KNone[6]  = { 0u, 0u, 0u, 0u, 0u, 0u };
  MakeKbdFrame (F, 0u, KDown);  MockQueueFrame (&Hw, F);
  MakeKbdFrame (F, 0u, KDown);  MockQueueFrame (&Hw, F); /* held repeat -> ignored */
  MakeKbdFrame (F, 0u, KEnter); MockQueueFrame (&Hw, F);
  MakeKbdFrame (F, 0u, KD);     MockQueueFrame (&Hw, F);
  MakeKbdFrame (F, 0u, KNone);  MockQueueFrame (&Hw, F);

  ShengWn8030Service (&Ctx, 10u);
  assert (Ctx.CoverAttached == 1u && Ctx.FramesRead == 6u);
  /* Attach(1) triggers KEYBOARD_POWER=1 since CoverAttached transitioned 0->1 */
  assert (Hw.ControlsReceived == 2u);

  SHENG_WN8030_KEY Out;
  assert (ShengWn8030PopKey (&Ctx, &Out) && Out.ScanCode == SHENG_WN8030_SCAN_DOWN);
  assert (ShengWn8030PopKey (&Ctx, &Out) && Out.UnicodeChar == SHENG_WN8030_CHAR_CR);
  assert (ShengWn8030PopKey (&Ctx, &Out) && Out.UnicodeChar == (uint16_t)'d');
  assert (!ShengWn8030PopKey (&Ctx, &Out));

  /* Live hall close (lid=0) suppresses keys & clears PrevKeys; reopen restores input! */
  Hw.PinIo[SHENG_WN8030_GPIO_HALL_LID] = 0u;
  MakeKbdFrame (F, 0u, KDown); MockQueueFrame (&Hw, F);
  ShengWn8030Service (&Ctx, 10u);
  assert (Ctx.HallGated == 1u && !ShengWn8030PopKey (&Ctx, &Out));

  Hw.PinIo[SHENG_WN8030_GPIO_HALL_LID] = 1u;
  MakeKbdFrame (F, 0u, KDown); MockQueueFrame (&Hw, F);
  ShengWn8030Service (&Ctx, 10u);
  assert (Ctx.HallGated == 0u && ShengWn8030PopKey (&Ctx, &Out) && Out.ScanCode == SHENG_WN8030_SCAN_DOWN);

  /* 12-second keepalive re-sends WN8030_CMD_KEYBOARD_POWER=1 */
  uint32_t CtrlBefore = Hw.ControlsReceived;
  ShengWn8030Service (&Ctx, SHENG_WN8030_KEEPALIVE_MS);
  assert (Hw.ControlsReceived == CtrlBefore + 1u && Hw.LastControlCmd == SHENG_WN8030_CMD_KEYBOARD_POWER && Hw.LastControlVal == 1u);

  /* Mandatory cold-reset teardown before OS handoff */
  Hw.RscIrqEn |= (1u << SHENG_WN8030_RSC_TCS_INDEX); /* Inject stale bit 2 -> Shutdown must clear it! */
  ShengWn8030Shutdown (&Ctx);
  assert (Ctx.Active == 0u && Ctx.FirmwareBooted == 0u && Ctx.HwTouched == 0u && Ctx.ClocksEnabled == 0u);
  assert (Hw.RscIrqBit2EverSet == 0u && (Hw.RscIrqEn & (1u << SHENG_WN8030_RSC_TCS_INDEX)) == 0u);
  assert (Hw.RscIrqEn == (1u << 1));
  assert (Hw.LastControlCmd == SHENG_WN8030_CMD_KEYBOARD_POWER && Hw.LastControlVal == 0u);
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_RESET] & 2u) == 0u);
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_SLEEP] & 2u) == 0u);
  assert (Hw.PinIntrCfg[SHENG_WN8030_GPIO_IRQ] == 0u && Hw.PinIntrSt[SHENG_WN8030_GPIO_IRQ] == 0u);
  assert (Hw.SeReg[SHENG_GENI_M_IRQ_EN / 4u] == 0u);
  assert ((Hw.SeReg[SHENG_GENI_SE_IRQ_EN / 4u] & SHENG_GENI_SE_M_IRQ_EN) == 0u);
  assert (Hw.SeReg[SHENG_GENI_DMA_MODE / 4u] == 0u);
  assert (Hw.SeReg[SHENG_GENI_SE_GSI_EVENT_EN / 4u] == 0u);
  assert (Hw.SeActive == 0 && Hw.RxLevel == 0u && Hw.RomBooted == 0);
  assert (Hw.SmmuTouches == 0u);
  /* Second shutdown call must be a safe idempotent no-op */
  ShengWn8030Shutdown (&Ctx);

  free (Img);
  printf ("[PASS] 3. Full Boot ROM -> 99-chunk FIFO -> keys -> hall gate -> 12s keepalive -> clean teardown (DRV v%u, %u kHz)\n",
          DrvMajor, Khz);
}

static void
TestFailSafetyAndZeroHang (void)
{
  uint8_t *Img = BuildSynthFirmware (82524u, 49756u);
  SHENG_WN8030_CTX Ctx;
  MOCK_HW Hw;

  /* 4a. Lid closed -> 0 ms delay, ZERO rails/clocks/bus touched */
  MockHwInit (&Hw, 3u);
  Hw.PinIo[SHENG_WN8030_GPIO_HALL_LID] = 0u;
  SHENG_WN8030_OPS Ops = MockOps (&Hw);
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageHallGated && Hw.RscWriteCount == 0u && Hw.GccQup2Vote == 0u && Hw.TotalStallUs <= 100ULL);

  /* 4b. Tablet folded -> 0 ms delay, ZERO rails/clocks/bus touched */
  MockHwInit (&Hw, 3u);
  Hw.PinIo[SHENG_WN8030_GPIO_HALL_TABLET] = 0u;
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageHallGated && Hw.RscWriteCount == 0u && Hw.GccQup2Vote == 0u);

  /* 4c. Missing ldob13 in cmd-db -> fails cleanly at StageRails, reset/sleep low */
  MockHwInit (&Hw, 3u);
  MockBuildCmdDb (&Hw, 1, 0);
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageRails && Ctx.FailDetail == 0x101 && Hw.GccQup2Vote == 0u);

  /* 4d. Stuck GCC QUP2 CBCR halt -> bounded wait, NEVER touches QUP2 SE1! */
  MockHwInit (&Hw, 3u);
  Hw.GccStuckClocks = 1;
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageClocks && Ctx.FailDetail == -60 && Hw.TotalStallUs < 100000ULL);

  /* 4e. Wrong GENI protocol -> fails at StageBus, clean teardown */
  MockHwInit (&Hw, 3u);
  Hw.SeReg[SHENG_GENI_FW_REVISION / 4u] = (2u << 8);
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageBus && Ctx.FailDetail == 0x202);
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_RESET] & 2u) == 0u && (Hw.PinIo[SHENG_WN8030_GPIO_SLEEP] & 2u) == 0u);

  /* 4f. Bus NACK on Boot ROM probe -> fast bounded failure + clean teardown */
  MockHwInit (&Hw, 3u);
  Hw.ForceNack = 1;
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageBootRom && Ctx.I2cErrors >= 2u && Hw.TotalStallUs < 500000ULL);
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_RESET] & 2u) == 0u && Hw.SeActive == 0);

  /* 4g1. Mute/clock-stretching slave (no CMD_DONE, clean CANCEL) -> bounded failure at BootRom */
  MockHwInit (&Hw, 3u);
  Hw.BusMute      = 1;
  Hw.BusCancelAck = 1;
  Hw.BusAbortAck  = 1;
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageBootRom && Hw.TotalStallUs < 300000ULL);
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_RESET] & 2u) == 0u && (Hw.PinIo[SHENG_WN8030_GPIO_SLEEP] & 2u) == 0u);

  /* 4g2. Permanently wedged GENI master (no CMD_DONE, no CANCEL ack, no ABORT ack) -> bounded bail at StageBus 0x301, ZERO hang! */
  MockHwInit (&Hw, 3u);
  Hw.BusMute      = 1;
  Hw.BusCancelAck = 0;
  Hw.BusAbortAck  = 0;
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageBus && Ctx.FailDetail == 0x301 && Hw.TotalStallUs < 300000ULL);
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_RESET] & 2u) == 0u && (Hw.PinIo[SHENG_WN8030_GPIO_SLEEP] & 2u) == 0u);

  /* 4h. Mid-upload NACK on chunk #42 -> fails safely, resets controller */
  MockHwInit (&Hw, 3u);
  Hw.FailChunkAt = 42;
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageUpload && Hw.RomBooted == 0);
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_RESET] & 2u) == 0u && Hw.SmmuTouches == 0u);

  /* 4i. Warm-boot recovery: attempt 0 returns stale ID 0xFF -> attempt 1 recovers with 0xC8! */
  MockHwInit (&Hw, 3u);
  Hw.BadIdAttempts = 1;
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 1);
  assert (Ctx.Active == 1u && Ctx.RomId == SHENG_WN8030_BOOT_ID && Hw.ChunksReceived == 99u);
  /* Verify stuck-high GPIO 62 pin reads at most once per tick (no infinite drain spin) */
  Hw.HoldPinHigh = 1;
  uint32_t BeforeFrames = Ctx.FramesRead;
  ShengWn8030Service (&Ctx, 10u);
  assert (Ctx.FramesRead == BeforeFrames + 1u);
  ShengWn8030Shutdown (&Ctx);
  assert (Hw.SmmuTouches == 0u);

  /* 4j. Warm-reset non-idle TCS 2 (CONTROLLER_IDLE == 0) -> fails safely without reprogramming Ctrl! */
  MockHwInit (&Hw, 3u);
  Hw.RscTcsBusy = 1;
  Hw.RscIrqEn   = (1u << 1) | (1u << SHENG_WN8030_RSC_TCS_INDEX);
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageRails && Ctx.FailDetail == 0x103);
  assert (Hw.RscCtrlWritesWhileBusy == 0u && Hw.RscWriteCount == 0u);
  assert (Hw.RscIrqBit2EverSet == 0u && Hw.RscIrqEn == (1u << 1));
  assert (Hw.GccQup2Vote == 0u && Hw.TotalStallUs < 20000ULL);

  /* 4k. Invalid APPS RSC DrvMajor (0 or >15) -> fails safely at StageRails 0x102 */
  MockHwInit (&Hw, 0u);
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageRails && Ctx.FailDetail == 0x102 && Hw.RscWriteCount == 0u);

  /* 4l. Teardown after I2C errors skips KEYBOARD_POWER(0) write to avoid bus stall while clearing RSC bit 2 */
  MockHwInit (&Hw, 3u);
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 1);
  uint32_t CtrlCountBefore = Hw.ControlsReceived;
  Ctx.I2cErrors = 1u;
  Hw.RscIrqEn = (1u << 1) | (1u << SHENG_WN8030_RSC_TCS_INDEX);
  ShengWn8030Shutdown (&Ctx);
  assert (Hw.ControlsReceived == CtrlCountBefore);
  assert (Hw.RscIrqBit2EverSet == 0u && Hw.RscIrqEn == (1u << 1));
  assert ((Hw.PinIo[SHENG_WN8030_GPIO_RESET] & 2u) == 0u && (Hw.PinIo[SHENG_WN8030_GPIO_SLEEP] & 2u) == 0u);

  /* 4m. Post-trigger hung TCS (Status drops to 0 after trigger) -> fails StageRails 0x103 without slamming Ctrl=0! */
  MockHwInit (&Hw, 3u);
  Hw.RscHangAfterTrigger = 1;
  Hw.RscIrqEn = (1u << 1);
  assert (ShengWn8030Init (&Ctx, &Ops, Img, 82524u, 1000u) == 0);
  assert (Ctx.FailStage == ShengWn8030StageRails && Ctx.FailDetail == 0x103);
  assert (Hw.RscWriteCount == 1u);
  assert (Hw.RscCtrlWritesWhileBusy == 0u && Hw.RscEarlyPollOrClear == 0u && Hw.RscIrqBit2EverSet == 0u);
  assert (Hw.RscIrqEn == (1u << 1) && Hw.GccQup2Vote == 0u && Hw.TotalStallUs < 10000ULL);

  free (Img);
  printf ("[PASS] 4. All fail-safe/timeout/NACK/hung-bus/hall/warm-retry/stuck-IRQ/RSC-busy/RSC-CDC-hang/GENI-order scenarios (0 SMMU touches)\n");
}

static void
TestRealFirmwareReadOnlyIfProvided (const char *Path)
{
  if (Path == NULL || Path[0] == '\0') {
    return;
  }
  FILE *Fp = fopen (Path, "rb");
  if (Fp == NULL) {
    return;
  }
  fseek (Fp, 0, SEEK_END);
  long Sz = ftell (Fp);
  fseek (Fp, 0, SEEK_SET);
  assert (Sz > 0 && (uint32_t)Sz <= SHENG_WN8030_IMAGE_MAX);
  uint8_t *Buf = (uint8_t *)malloc ((size_t)Sz);
  assert (Buf != NULL && fread (Buf, 1u, (size_t)Sz, Fp) == (size_t)Sz);
  fclose (Fp);

  uint32_t CodeSize = 0u;
  assert (ShengWn8030ImageCheck (Buf, (uint32_t)Sz, &CodeSize) == 0);
  assert (CodeSize == 49756u);

  MOCK_HW Hw;
  MockHwInit (&Hw, 3u);
  SHENG_WN8030_CTX Ctx;
  SHENG_WN8030_OPS Ops = MockOps (&Hw);
  assert (ShengWn8030Init (&Ctx, &Ops, Buf, (uint32_t)Sz, 1000u) == 1);
  assert (Hw.ChunksReceived == 99u && memcmp (Hw.UploadedCode, Buf + SHENG_WN8030_IMAGE_CODE, CodeSize) == 0);
  ShengWn8030Shutdown (&Ctx);
  assert (Hw.SmmuTouches == 0u);
  free (Buf);
  printf ("[PASS] 5. Read-only verification against local MCU_Upgrade.bin (%ld B, %u B code, 99 blocks)\n", Sz, CodeSize);
}

int
main (int argc, char **argv)
{
  TestCodecAndValidation ();
  TestFrameParserAndHidDebounce ();
  TestFullBringupServeAndTeardown (3u, 1000u);
  TestFullBringupServeAndTeardown (2u, 400u);
  TestFullBringupServeAndTeardown (3u, 100u);
  TestFailSafetyAndZeroHang ();
  if (argc >= 2 && argv[1][0] != '\0') {
    TestRealFirmwareReadOnlyIfProvided (argv[1]);
  }
  printf ("ALL_WN8030_UEFI_HOST_TESTS_PASS\n");
  return 0;
}
"""

CROSS_WN8030_ONLY_C = r"""
typedef unsigned char      UINT8;
typedef unsigned short     UINT16;
typedef unsigned int       UINT32;
typedef unsigned long long UINT64;
typedef int                INT32;

#define SHARKY_UEFI_TYPES 1
#include "ShengWn8030Kbd.h"

int
TestWn8030CrossOnly (
  SHENG_WN8030_CTX       *Ctx,
  const SHENG_WN8030_OPS *Ops,
  const UINT8            *Fw,
  UINT32                  FwSize,
  SHENG_WN8030_KEY       *OutKey
  )
{
  int Ok = ShengWn8030Init (Ctx, Ops, Fw, FwSize, 1000u);
  if (Ok) {
    ShengWn8030Service (Ctx, 10u);
    (void)ShengWn8030PopKey (Ctx, OutKey);
    ShengWn8030Shutdown (Ctx);
  }
  return Ok;
}
"""

CROSS_COMPILE_C = r"""
typedef unsigned char      UINT8;
typedef unsigned short     UINT16;
typedef unsigned int       UINT32;
typedef unsigned long long UINT64;
typedef short              INT16;
typedef int                INT32;
typedef long long          INT64;
typedef unsigned long long UINTN;
typedef char               CHAR8;
#ifndef NULL
#define NULL ((void *)0)
#endif

#define SHARKY_UEFI_TYPES 1
#include "ShengWn8030Kbd.h"
#include "SharkyBootMenu.h"

int
TestCrossEntry (
  SHENG_WN8030_CTX       *Ctx,
  const SHENG_WN8030_OPS *Ops,
  const UINT8            *Fw,
  UINT32                  FwSize,
  SHENG_WN8030_KEY       *OutKey,
  SHARKY_FB              *Fb,
  SHARKY_MENU_SPEC       *Spec,
  SHARKY_MENU_LAYOUT     *Layout
  )
{
  int Ok = ShengWn8030Init (Ctx, Ops, Fw, FwSize, 1000u);
  SharkyInitMenuSpec (Spec, 0u);
  Spec->KeyboardReady = Ok ? 1u : 0u;
  Spec->ItemCount = 2u;
  SharkyMenuRenderRich (Fb, Spec, 0u, 0u, 800u, "5", SHARKY_COL_STATUS_TX, Layout);
  if (Ok) {
    ShengWn8030Service (Ctx, 10u);
    (void)ShengWn8030PopKey (Ctx, OutKey);
    ShengWn8030Shutdown (Ctx);
  }
  return Ok;
}
"""


def find_cross_clang() -> tuple[str, str]:
    """Return (clang_path, nm_path) capable of ELF + Windows COFF AArch64 targets."""
    brew_clang = Path("/opt/homebrew/opt/llvm/bin/clang")
    brew_nm = Path("/opt/homebrew/opt/llvm/bin/llvm-nm")
    if brew_clang.is_file() and brew_nm.is_file():
        return str(brew_clang), str(brew_nm)
    clang = shutil.which("clang")
    nm = shutil.which("llvm-nm") or shutil.which("nm")
    assert clang and nm, "clang and nm/llvm-nm are required"
    return clang, nm


def check_cross_target(
    clang: str,
    nm: str,
    src: Path,
    obj: Path,
    target: str,
    label: str,
    allowed_undef: set[str],
    extra_flags: list[str] | None = None,
) -> None:
    cmd = [
        clang,
        "-target", target,
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        *(extra_flags or []),
        f"-I{INC_DIR}",
        "-c",
        str(src),
        "-o",
        str(obj),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"Cross-compile failed for {label} ({target}):\n{res.stdout}\n{res.stderr}")
    nm_res = subprocess.run([nm, "-u", str(obj)], capture_output=True, text=True, check=True)
    undef = [line.strip() for line in nm_res.stdout.splitlines() if line.strip()]
    bad = [u for u in undef if u not in allowed_undef]
    if bad:
        raise RuntimeError(f"Unexpected undefined symbols for {label} ({target}): {bad}")
    print(f"[PASS] Cross-compile {label} {target} (-O2 -Wall -Wextra -Werror, undef={undef})")


def main() -> int:
    ap = argparse.ArgumentParser(description="Host ASan/UBSan + AArch64 ELF/COFF tests for ShengWn8030Kbd.h")
    ap.add_argument("--real-fw", type=str, default="", help="Optional read-only path to local MCU_Upgrade.bin")
    args = ap.parse_args()

    real_fw = args.real_fw
    if not real_fw:
        cand = REPO_ROOT.parent.parent / "macos_on_mipad6spro" / "UniXNU-sheng" / ".cache" / "firmware" / "nanosic" / "MCU_Upgrade.bin"
        if cand.is_file():
            real_fw = str(cand)

    with tempfile.TemporaryDirectory(prefix="wn8030_uefi_host_") as tmp:
        td = Path(tmp)
        host_src = td / "test_wn8030_host.c"
        host_exe = td / "test_wn8030_host"
        host_src.write_text(HOST_TEST_C, encoding="utf-8")

        clang = shutil.which("clang") or "/opt/homebrew/opt/llvm/bin/clang"
        cc_cmd = [
            clang,
            "-fsanitize=address,undefined",
            "-O1",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            f"-I{INC_DIR}",
            str(host_src),
            "-o",
            str(host_exe),
        ]
        subprocess.run(cc_cmd, check=True)
        run_cmd = [str(host_exe)]
        if real_fw:
            run_cmd.append(real_fw)
        subprocess.run(run_cmd, check=True)

        # Dual AArch64 cross-compile verification (EDK2 ELF + CLANGPDB COFF)
        cross_clang, cross_nm = find_cross_clang()
        wn_src = td / "cross_wn8030_only.c"
        wn_src.write_text(CROSS_WN8030_ONLY_C, encoding="utf-8")
        check_cross_target(cross_clang, cross_nm, wn_src, td / "wn8030_only_elf.o", "aarch64-unknown-none-elf", "ShengWn8030Kbd.h", set())
        check_cross_target(cross_clang, cross_nm, wn_src, td / "wn8030_only_coff.o", "aarch64-unknown-windows-msvc", "ShengWn8030Kbd.h", set())

        cross_src = td / "cross_check.c"
        cross_src.write_text(CROSS_COMPILE_C, encoding="utf-8")
        check_cross_target(
            cross_clang, cross_nm, cross_src, td / "wn8030_menu_elf.o",
            "aarch64-unknown-none-elf", "ShengWn8030Kbd+SharkyBootMenu",
            {"U memcpy"}, ["-ffreestanding", "-fno-builtin"],
        )
        check_cross_target(
            cross_clang, cross_nm, cross_src, td / "wn8030_menu_coff.o",
            "aarch64-unknown-windows-msvc", "ShengWn8030Kbd+SharkyBootMenu",
            {"U memcpy"}, ["-ffreestanding", "-fno-builtin"],
        )

    print("ALL_WN8030_UEFI_CHECKS_OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
