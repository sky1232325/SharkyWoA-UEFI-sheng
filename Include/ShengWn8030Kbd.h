// SPDX-License-Identifier: MIT
// ShengWn8030Kbd.h — Portable, zero-libc, zero-heap bare-metal UEFI driver for the
// Xiaomi Pad 6S Pro (sheng / SM8550) magnetic pogo-pin keyboard cover (Nanosic WN8030
// on I2C9 / QUP2 SE1 @ 0x00884000, 7-bit client 0x4C).
//
// Hardware Design & Safety Guarantees:
//   - 100% pure GENI I2C FIFO/MMIO polling (GENI_DMA_MODE = 0, SE_GSI_EVENT_EN = 0):
//     NEVER touches QUP2 DMA or apps_smmu (0x15000000), keeping macOS Sm8550AppsSmmu
//     and Windows 11 SMMU state completely untouched.
//   - Direct 4-byte-aligned AOP cmd-db lookup (0x81C60000) + APPS RSC TCS 2 (0x17A20000)
//     for vreg_l12b_1p8 ("ldob12", 1800 mV) and vreg_l13b_3p3 ("ldob13", 3296 mV).
//     Zero 128 KiB stack/BSS cmd-db copy; zero __chkstk emission on CLANGPDB COFF.
//   - Pogo-pin power: UniXNU-sheng hardware bring-up (commit 519889a / 87dd80c) proved
//     vreg_l12b_1p8 + vreg_l13b_3p3 + WN8030 RAM firmware + WN8030_CMD_KEYBOARD_POWER(1)
//     power and enumerate the magnetic cover without ADSP battmgr property 0xE4
//     (0xE4 is sent only after Wn8030Attach for battery/charging power accounting, and
//     cover auth lockout occurs only after 7 unanswered ~1/min requests = 6-8 minutes,
//     far beyond a UEFI boot menu session).
//   - Runtime firmware loading ONLY (NEVER commit proprietary MCU_Upgrade.bin into git
//     or embed it in UEFI-sheng.img!):
//       Primary ESP path:  \EFI\SharkyWoA\wn8030_mcu.bin
//       Fallback ESP path: \EFI\UniXNU\wn8030_mcu.bin
//     Deployment example (Windows 11 Admin CMD):
//       mountvol S: /S
//       mkdir S:\EFI\SharkyWoA
//       copy MCU_Upgrade.bin S:\EFI\SharkyWoA\wn8030_mcu.bin
//     Or on macOS/Linux with WINESP mounted at /mnt/winesp:
//       mkdir -p /mnt/winesp/EFI/SharkyWoA
//       cp UniXNU-sheng/.cache/firmware/nanosic/MCU_Upgrade.bin \
//          /mnt/winesp/EFI/SharkyWoA/wn8030_mcu.bin
//   - Zero-delay graceful fallback when firmware is absent/invalid or cover is closed
//     (GPIO 171 lid hall low) / folded behind tablet (GPIO 172 tablet hall low).
//   - Bounded timeouts on EVERY hardware loop (clock, GENI FIFO, cancel/abort, RPMh)
//     so a detached cover or bus fault can NEVER hang boot.
//   - Mandatory cold-reset teardown (ShengWn8030Shutdown) before EVERY OS handoff
//     (Windows 11, macOS 27.3, HyperOS, Fastboot, Power Off): asserts reset (GPIO 58)
//     and sleep (GPIO 57) low, masks/clears TLMM interrupts, aborts & drains QUP2 SE1.
#ifndef SHENG_WN8030_KBD_H
#define SHENG_WN8030_KBD_H

#if defined(SHARKY_UEFI_TYPES)
typedef UINT8   wn8030_u8;
typedef UINT16  wn8030_u16;
typedef UINT32  wn8030_u32;
typedef UINT64  wn8030_u64;
typedef INT32   wn8030_i32;
#else
#include <stdint.h>
#include <stddef.h>
typedef uint8_t  wn8030_u8;
typedef uint16_t wn8030_u16;
typedef uint32_t wn8030_u32;
typedef uint64_t wn8030_u64;
typedef int32_t  wn8030_i32;
#endif

/* ---------- SM8550 Physical MMIO Bases (already mapped in MemoryMapLib.c) ---------- */
#define SHENG_WN8030_PA_GCC              0x00100000ULL
#define SHENG_WN8030_PA_QUP2_SE1         0x00884000ULL
#define SHENG_WN8030_PA_TLMM             0x0F100000ULL
#define SHENG_WN8030_PA_APPS_RSC         0x17A20000ULL
#define SHENG_WN8030_PA_CMD_DB           0x81C60000ULL
#define SHENG_WN8030_CMD_DB_SIZE         0x00020000u
#define SHENG_WN8030_CMD_DB_MAGIC        0x0C0330DBu
#define SHENG_WN8030_RSC_TCS_OFFSET      0x0D00u
#define SHENG_WN8030_RSC_TCS_INDEX       2u

/* ---------- GCC QUP2 SE1 Clock Registers (gcc-sm8550.c / KeyboardProbe.cpp) ---------- */
#define SHENG_WN8030_GCC_GPLL0_MODE      0x00000u
#define SHENG_WN8030_GCC_GPLL0_ENABLE    0x52018u
#define SHENG_WN8030_GCC_QUP2_VOTE       0x52010u
#define SHENG_WN8030_GCC_QUP2_VOTE_BITS  ((1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 5))
#define SHENG_WN8030_GCC_HALT_CORE       0x233D4u
#define SHENG_WN8030_GCC_HALT_S_AHB      0x233D0u
#define SHENG_WN8030_GCC_HALT_M_AHB      0x233CCu
#define SHENG_WN8030_GCC_HALT_CORE_2X    0x23004u
#define SHENG_WN8030_GCC_HALT_SE1        0x1E13Cu
#define SHENG_WN8030_GCC_SE1_RCG         0x1E148u
#define SHENG_WN8030_CBCR_CLK_OFF        (1u << 31)
#define SHENG_WN8030_DFS_LEVELS          8u

/* ---------- TLMM GPIO Layout (pinctrl-sm8550.c / KeyboardProbe.cpp) ---------- */
#define SHENG_WN8030_TLMM_STRIDE         0x1000u
#define SHENG_WN8030_TLMM_CTL            0x0u
#define SHENG_WN8030_TLMM_IO             0x4u
#define SHENG_WN8030_TLMM_INTR_CFG       0x8u
#define SHENG_WN8030_TLMM_INTR_STATUS    0xCu

#define SHENG_WN8030_GPIO_STATUS         56u  /* input, no pull (diagnostic status) */
#define SHENG_WN8030_GPIO_SLEEP          57u  /* output, active-low, pull-down */
#define SHENG_WN8030_GPIO_RESET          58u  /* output, active-low, no pull */
#define SHENG_WN8030_GPIO_SDA            60u  /* func 1 (qup2_se1), no pull, 2 mA */
#define SHENG_WN8030_GPIO_SCL            61u  /* func 1 (qup2_se1), no pull, 2 mA */
#define SHENG_WN8030_GPIO_IRQ            62u  /* input, rising-edge latched */
#define SHENG_WN8030_GPIO_HALL_LID       171u /* input, pull-up, active-low (0 = closed) */
#define SHENG_WN8030_GPIO_HALL_TABLET    172u /* input, pull-up, active-low (0 = folded back) */

/* ---------- GENI I2C Serial Engine Registers (QUP2 SE1 0x00884000) ---------- */
#define SHENG_GENI_FORCE_DEFAULT         0x0020u
#define SHENG_GENI_OUTPUT_CTRL           0x0024u
#define SHENG_GENI_CGC_CTRL              0x0028u
#define SHENG_GENI_STATUS                0x0040u
#define SHENG_GENI_SER_M_CLK_CFG         0x0048u
#define SHENG_GENI_IF_DISABLE            0x0064u
#define SHENG_GENI_FW_REVISION           0x0068u
#define SHENG_GENI_CLK_SEL               0x007Cu
#define SHENG_GENI_BYTE_GRAN             0x0254u
#define SHENG_GENI_DMA_MODE              0x0258u
#define SHENG_GENI_TX_PACK0              0x0260u
#define SHENG_GENI_TX_PACK1              0x0264u
#define SHENG_GENI_TX_LEN                0x026Cu
#define SHENG_GENI_RX_LEN                0x0270u
#define SHENG_GENI_SCL_COUNTERS          0x0278u
#define SHENG_GENI_RX_PACK0              0x0284u
#define SHENG_GENI_RX_PACK1              0x0288u
#define SHENG_GENI_M_CMD0                0x0600u
#define SHENG_GENI_M_CMD_CTRL            0x0604u
#define SHENG_GENI_M_IRQ_STATUS          0x0610u
#define SHENG_GENI_M_IRQ_EN              0x0614u
#define SHENG_GENI_M_IRQ_CLEAR           0x0618u
#define SHENG_GENI_TX_FIFO               0x0700u
#define SHENG_GENI_RX_FIFO               0x0780u
#define SHENG_GENI_TX_FIFO_STATUS        0x0800u
#define SHENG_GENI_RX_FIFO_STATUS        0x0804u
#define SHENG_GENI_TX_WATERMARK          0x080Cu
#define SHENG_GENI_RX_WATERMARK          0x0810u
#define SHENG_GENI_RX_RFR_WATERMARK      0x0814u
#define SHENG_GENI_SE_GSI_EVENT_EN       0x0E18u
#define SHENG_GENI_SE_IRQ_EN             0x0E1Cu
#define SHENG_GENI_HW_PARAM_0            0x0E24u
#define SHENG_GENI_HW_PARAM_1            0x0E28u
#define SHENG_GENI_SE_DMA_GENERAL_CFG    0x0E30u

#define SHENG_GENI_PROTO_I2C             3u
#define SHENG_GENI_OP_WRITE              1u
#define SHENG_GENI_OP_READ               2u
#define SHENG_GENI_STOP_STRETCH          (1u << 2)
#define SHENG_GENI_CMD_CTRL_ABORT        (1u << 1)
#define SHENG_GENI_CMD_CTRL_CANCEL       (1u << 2)
#define SHENG_GENI_SE_M_IRQ_EN           (1u << 2)

#define SHENG_GENI_M_CMD_DONE            (1u << 0)
#define SHENG_GENI_M_CMD_OVERRUN         (1u << 1)
#define SHENG_GENI_M_ILLEGAL_CMD         (1u << 2)
#define SHENG_GENI_M_CMD_FAILURE         (1u << 3)
#define SHENG_GENI_M_CMD_CANCEL          (1u << 4)
#define SHENG_GENI_M_CMD_ABORT           (1u << 5)
#define SHENG_GENI_M_GP_IRQ              (0x3Fu << 9)
#define SHENG_GENI_M_RX_WATERMARK        (1u << 26)
#define SHENG_GENI_M_RX_LAST             (1u << 27)
#define SHENG_GENI_M_TX_WATERMARK        (1u << 30)
#define SHENG_GENI_M_ERRORS              (SHENG_GENI_M_CMD_OVERRUN | SHENG_GENI_M_ILLEGAL_CMD | \
                                          SHENG_GENI_M_CMD_FAILURE | SHENG_GENI_M_GP_IRQ)

/* ---------- Nanosic WN8030 Wire Protocol Constants (Wn8030.h) ---------- */
#define SHENG_WN8030_I2C_ADDR            0x4Cu
#define SHENG_WN8030_REG_WRITE           0x5Cu
#define SHENG_WN8030_REG_READ            0x4Cu
#define SHENG_WN8030_FRAME_BYTES         68u
#define SHENG_WN8030_COMMAND_BYTES       66u
#define SHENG_WN8030_BOOT_ID             0xC8u

#define SHENG_WN8030_ROM_ID              0x04u
#define SHENG_WN8030_ROM_STATE           0x05u
#define SHENG_WN8030_ROM_VERIFY          0x08u
#define SHENG_WN8030_ROM_BOOT            0x09u

#define SHENG_WN8030_ROM_STATE_IDLE      0u
#define SHENG_WN8030_ROM_STATE_HEADER    1u
#define SHENG_WN8030_ROM_STATE_VERIFIED  3u

#define SHENG_WN8030_IMAGE_HEADER        0x7FC0u
#define SHENG_WN8030_IMAGE_CODE          0x8000u
#define SHENG_WN8030_IMAGE_MIN           0xA000u
#define SHENG_WN8030_IMAGE_MAX           0x40000u /* 256 KiB sanity cap */
#define SHENG_WN8030_HEADER_CMD_BYTES    65u
#define SHENG_WN8030_DATA_CMD_BYTES      512u
#define SHENG_WN8030_DATA_CHUNK          503u

#define SHENG_WN8030_CMD_KEYBOARD_POWER  0x25u
#define SHENG_WN8030_KEYBOARD_ID         0x05u
#define SHENG_WN8030_CONSUMER_ID         0x06u
#define SHENG_WN8030_TOUCHPAD_ID         0x19u
#define SHENG_WN8030_KEYBOARD_REPORT     9u

#define SHENG_WN8030_RAIL_LDOB12_MV      1800u /* vreg_l12b_1p8 (VDDIO) */
#define SHENG_WN8030_RAIL_LDOB13_MV      3296u /* vreg_l13b_3p3 (DVDD, exact 8 mV PM8550B step) */
#define SHENG_WN8030_KEEPALIVE_MS        12000u
#define SHENG_WN8030_KEY_QUEUE_CAP       16u
#define SHENG_WN8030_DRAIN_BUDGET        8u
#define SHENG_WN8030_DEFAULT_KHZ         1000u

/* Standard UEFI EFI_INPUT_KEY scan / char constants (MdePkg SimpleTextIn.h) */
#define SHENG_WN8030_SCAN_NULL           0x0000u
#define SHENG_WN8030_SCAN_UP             0x0001u
#define SHENG_WN8030_SCAN_DOWN           0x0002u
#define SHENG_WN8030_SCAN_RIGHT          0x0003u
#define SHENG_WN8030_SCAN_LEFT           0x0004u
#define SHENG_WN8030_SCAN_ESC            0x0017u
#define SHENG_WN8030_CHAR_CR             0x000Du

typedef enum {
  ShengWn8030FrameInvalid = 0,
  ShengWn8030FrameKeyboard,
  ShengWn8030FrameConsumer,
  ShengWn8030FrameTouchpad,
  ShengWn8030FrameAttach,
  ShengWn8030FrameAccel,
  ShengWn8030FrameAuth,
  ShengWn8030FrameOther
} SHENG_WN8030_FRAME_KIND;

typedef struct {
  SHENG_WN8030_FRAME_KIND Kind;
  const wn8030_u8        *Report;
  wn8030_u32              Length;
  wn8030_i32              Attached; /* 1 = on, 0 = off, -1 = transitional/unknown */
} SHENG_WN8030_FRAME;

typedef struct {
  wn8030_u16 ScanCode;
  wn8030_u16 UnicodeChar;
} SHENG_WN8030_KEY;

/* Hardware I/O abstraction (real volatile MMIO + gBS->Stall on UEFI; mock on host tests). */
typedef struct {
  wn8030_u32 (*Read32)  (void *Ctx, wn8030_u64 PhysAddr);
  void       (*Write32) (void *Ctx, wn8030_u64 PhysAddr, wn8030_u32 Value);
  void       (*StallUs) (void *Ctx, wn8030_u32 Microseconds);
  void        *Ctx;
} SHENG_WN8030_OPS;

/* Diagnostic stage / error codes recorded in SHENG_WN8030_CTX.FailStage / FailDetail */
typedef enum {
  ShengWn8030StageNone       = 0,
  ShengWn8030StageImage      = 1,
  ShengWn8030StageHallGated  = 2,
  ShengWn8030StageRails      = 3,
  ShengWn8030StageClocks     = 4,
  ShengWn8030StageBus        = 5,
  ShengWn8030StageBootRom    = 6,
  ShengWn8030StageUpload     = 7,
  ShengWn8030StageReady      = 8
} SHENG_WN8030_STAGE;

typedef struct {
  SHENG_WN8030_OPS Ops;
  wn8030_u32       Khz;
  wn8030_u32       TxFifoWords;
  wn8030_u32       RxFifoWords;
  wn8030_u8        Active;         /* 1 when controller booted & serving in menu */
  wn8030_u8        FirmwareBooted; /* 1 after WN8030_ROM_BOOT succeeded */
  wn8030_u8        HwTouched;      /* 1 once any pin/rail/clock/bus state was modified */
  wn8030_u8        RscTouched;     /* 1 once APPS RSC DRV2 was validated/used */
  wn8030_u8        ClocksEnabled;  /* 1 once QUP2 clocks are confirmed running */
  wn8030_u8        CoverAttached;  /* 1 after Wn8030Attach(1) or keyboard input observed */
  wn8030_u8        HallGated;      /* 1 while lid closed (171==0) or tablet folded (172==0) */
  wn8030_u8        StatusPinLevel; /* Diagnostic read of GPIO 56 */
  wn8030_u8        RomId;
  wn8030_u8        PrevKeys[6];
  wn8030_u8        QueueHead;
  wn8030_u8        QueueCount;
  SHENG_WN8030_KEY KeyQueue[SHENG_WN8030_KEY_QUEUE_CAP];
  wn8030_u32       KeepaliveAccumMs;
  wn8030_u32       FramesRead;
  wn8030_u32       KeysQueued;
  wn8030_u32       I2cErrors;
  wn8030_u32       LastIrqStatus;
  wn8030_i32       FailStage;
  wn8030_i32       FailDetail;
  wn8030_u8        TxBuf[1u + SHENG_WN8030_DATA_CMD_BYTES];
  wn8030_u8        RxFrame[SHENG_WN8030_FRAME_BYTES];
} SHENG_WN8030_CTX;

/* ---------- Pure Zero-Libc Byte Helpers (volatile prevents -O2 memset/memcpy lowering) ---------- */

static inline void
ShengWn8030Zero (void *Dst, wn8030_u32 Len)
{
  volatile wn8030_u8 *P = (volatile wn8030_u8 *)Dst;
  for (wn8030_u32 i = 0u; i < Len; i++) {
    P[i] = 0u;
  }
}

static inline void
ShengWn8030Copy (void *Dst, const void *Src, wn8030_u32 Len)
{
  volatile wn8030_u8 *D = (volatile wn8030_u8 *)Dst;
  const wn8030_u8    *S = (const wn8030_u8 *)Src;
  for (wn8030_u32 i = 0u; i < Len; i++) {
    D[i] = S[i];
  }
}

static inline wn8030_u16
ShengWn8030Le16 (const wn8030_u8 *P)
{
  return (wn8030_u16)((wn8030_u16)P[0] | ((wn8030_u16)P[1] << 8));
}

static inline wn8030_u32
ShengWn8030Le32 (const wn8030_u8 *P)
{
  return (wn8030_u32)P[0] |
         ((wn8030_u32)P[1] << 8) |
         ((wn8030_u32)P[2] << 16) |
         ((wn8030_u32)P[3] << 24);
}

static inline void
ShengWn8030PutLe16 (wn8030_u8 *P, wn8030_u32 V)
{
  P[0] = (wn8030_u8)(V & 0xFFu);
  P[1] = (wn8030_u8)((V >> 8) & 0xFFu);
}

static inline void
ShengWn8030PutLe32 (wn8030_u8 *P, wn8030_u32 V)
{
  P[0] = (wn8030_u8)(V & 0xFFu);
  P[1] = (wn8030_u8)((V >> 8) & 0xFFu);
  P[2] = (wn8030_u8)((V >> 16) & 0xFFu);
  P[3] = (wn8030_u8)((V >> 24) & 0xFFu);
}

static inline void
ShengWn8030PutBe32 (wn8030_u8 *P, wn8030_u32 V)
{
  P[0] = (wn8030_u8)((V >> 24) & 0xFFu);
  P[1] = (wn8030_u8)((V >> 16) & 0xFFu);
  P[2] = (wn8030_u8)((V >> 8) & 0xFFu);
  P[3] = (wn8030_u8)(V & 0xFFu);
}

static inline wn8030_u8
ShengWn8030Sum8 (const wn8030_u8 *Bytes, wn8030_u32 Length)
{
  wn8030_u8 Sum = 0u;
  for (wn8030_u32 i = 0u; i < Length; i++) {
    Sum = (wn8030_u8)(Sum + Bytes[i]);
  }
  return Sum;
}

static inline wn8030_u32
ShengWn8030Sum32 (const wn8030_u8 *Bytes, wn8030_u32 Length)
{
  wn8030_u32 Sum = 0u;
  for (wn8030_u32 i = 0u; i < Length; i += 4u) {
    wn8030_u32 Word = 0u;
    for (wn8030_u32 k = 0u; k < 4u && (i + k) < Length; k++) {
      Word |= ((wn8030_u32)Bytes[i + k]) << (8u * k);
    }
    Sum += Word;
  }
  return Sum;
}

/* ---------- WN8030 Firmware Image Validation & Command Builders ---------- */

/* Validates a Nanosic WN8030 RAM image ("NANO IC" header at 0x7FC0, code from 0x8000,
 * byte-sum checksum at header+52). Returns 0 on success, negative on error:
 *   -1 bad size/null, -2 bad magic, -3 bad code size, -4 bad checksum. */
static inline wn8030_i32
ShengWn8030ImageCheck (
  const wn8030_u8 *Image,
  wn8030_u32       Size,
  wn8030_u32      *OutCodeSize
  )
{
  static const wn8030_u8 kMagic[7] = { 'N', 'A', 'N', 'O', ' ', 'I', 'C' };
  if (Image == (const wn8030_u8 *)0 || Size < SHENG_WN8030_IMAGE_MIN || Size > SHENG_WN8030_IMAGE_MAX) {
    return -1;
  }
  const wn8030_u8 *H = Image + SHENG_WN8030_IMAGE_HEADER;
  for (wn8030_u32 i = 0u; i < 7u; i++) {
    if (H[i] != kMagic[i]) {
      return -2;
    }
  }
  wn8030_u32 Code = ShengWn8030Le32 (H + 48u);
  if (Code == 0u || Code > (Size - SHENG_WN8030_IMAGE_CODE)) {
    return -3;
  }
  wn8030_u32 Sum = 0u;
  for (wn8030_u32 i = 0u; i < Code; i++) {
    Sum += (wn8030_u32)Image[SHENG_WN8030_IMAGE_CODE + i];
  }
  if (Sum != ShengWn8030Le32 (H + 52u)) {
    return -4;
  }
  if (OutCodeSize != (wn8030_u32 *)0) {
    *OutCodeSize = Code;
  }
  return 0;
}

/* Builds the 66-byte Boot ROM header upload write ({0x5C, 0x06, ...}). */
static inline wn8030_u32
ShengWn8030BuildHeaderCmd (
  wn8030_u8        Out[1u + SHENG_WN8030_HEADER_CMD_BYTES],
  const wn8030_u8 *Image,
  wn8030_u32       CodeSize
  )
{
  const wn8030_u8 *H = Image + SHENG_WN8030_IMAGE_HEADER;
  wn8030_u8 *C = Out + 1u;
  Out[0] = SHENG_WN8030_REG_WRITE;
  ShengWn8030Zero (C, SHENG_WN8030_HEADER_CMD_BYTES);
  C[0] = 0x06u;
  ShengWn8030Copy (C + 1u, H, 7u);
  ShengWn8030PutLe16 (C + 8u,  0x8140u);  /* Boot ROM chip ID */
  ShengWn8030PutLe32 (C + 10u, 0x2345u);  /* code source */
  ShengWn8030PutLe32 (C + 14u, 0x40u);    /* code destination */
  ShengWn8030PutLe32 (C + 18u, CodeSize);
  ShengWn8030Copy (C + 22u, H + 21u, 4u); /* entry point */
  ShengWn8030Copy (C + 26u, H + 25u, 4u); /* PID/VID */
  C[30] = H[29];
  C[31] = H[30]; /* version */
  ShengWn8030PutLe32 (C + 53u, ShengWn8030Sum32 (Image + SHENG_WN8030_IMAGE_CODE, CodeSize));
  C[64] = ShengWn8030Sum8 (C + 1u, 63u);
  return 1u + SHENG_WN8030_HEADER_CMD_BYTES;
}

/* Builds one 513-byte Boot ROM code chunk write ({0x5C, 0x07, be32(off), be32(len), bytes...}). */
static inline wn8030_u32
ShengWn8030BuildDataCmd (
  wn8030_u8        Out[1u + SHENG_WN8030_DATA_CMD_BYTES],
  const wn8030_u8 *Image,
  wn8030_u32       CodeSize,
  wn8030_u32       Offset,
  wn8030_u32      *OutNext
  )
{
  if (Offset >= CodeSize) {
    return 0u;
  }
  wn8030_u32 Rem = CodeSize - Offset;
  wn8030_u32 N   = (Rem < SHENG_WN8030_DATA_CHUNK) ? Rem : SHENG_WN8030_DATA_CHUNK;
  wn8030_u8 *C   = Out + 1u;
  Out[0] = SHENG_WN8030_REG_WRITE;
  ShengWn8030Zero (C, SHENG_WN8030_DATA_CMD_BYTES);
  C[0] = 0x07u;
  ShengWn8030PutBe32 (C + 1u, Offset);
  ShengWn8030PutBe32 (C + 5u, N);
  ShengWn8030Copy (C + 9u, Image + SHENG_WN8030_IMAGE_CODE + Offset, N);
  if (OutNext != (wn8030_u32 *)0) {
    *OutNext = Offset + N;
  }
  return 1u + SHENG_WN8030_DATA_CMD_BYTES;
}

/* Builds a 67-byte runtime control write ({0x5C, 0x32, 0x00, 0x4E, 0x31, 0x80, 0x38, cmd, len, payload..., sum8}). */
static inline wn8030_u32
ShengWn8030BuildControlCmd (
  wn8030_u8        Out[1u + SHENG_WN8030_COMMAND_BYTES],
  wn8030_u8        Command,
  const wn8030_u8 *Payload,
  wn8030_u8        Length
  )
{
  if (Length > (SHENG_WN8030_COMMAND_BYTES - 9u) || (Length != 0u && Payload == (const wn8030_u8 *)0)) {
    return 0u;
  }
  wn8030_u8 *F = Out + 1u;
  Out[0] = SHENG_WN8030_REG_WRITE;
  ShengWn8030Zero (F, SHENG_WN8030_COMMAND_BYTES);
  F[0] = 0x32u;
  F[2] = 0x4Eu;
  F[3] = 0x31u;
  F[4] = 0x80u;
  F[5] = 0x38u;
  F[6] = Command;
  F[7] = Length;
  if (Length != 0u) {
    ShengWn8030Copy (F + 8u, Payload, (wn8030_u32)Length);
  }
  F[8u + Length] = ShengWn8030Sum8 (F + 2u, 6u + (wn8030_u32)Length);
  return 1u + SHENG_WN8030_COMMAND_BYTES;
}

/* ---------- 68-Byte Frame Parser & USB HID Boot Keyboard Decoder ---------- */

static inline SHENG_WN8030_FRAME_KIND
ShengWn8030ParseFrame (
  const wn8030_u8    Frame[SHENG_WN8030_FRAME_BYTES],
  SHENG_WN8030_FRAME *Out
  )
{
  if (Out == (SHENG_WN8030_FRAME *)0 || Frame == (const wn8030_u8 *)0) {
    return ShengWn8030FrameInvalid;
  }
  Out->Kind     = ShengWn8030FrameInvalid;
  Out->Report   = (const wn8030_u8 *)0;
  Out->Length   = 0u;
  Out->Attached = -1;

  if (Frame[0] != 0x57u || Frame[2] == 0u) {
    return Out->Kind;
  }
  Out->Report = Frame + 3u;
  switch (Frame[3]) {
    case SHENG_WN8030_KEYBOARD_ID:
      Out->Length = SHENG_WN8030_KEYBOARD_REPORT;
      Out->Kind   = ShengWn8030FrameKeyboard;
      return Out->Kind;
    case SHENG_WN8030_CONSUMER_ID:
      Out->Length = 3u;
      Out->Kind   = ShengWn8030FrameConsumer;
      return Out->Kind;
    case SHENG_WN8030_TOUCHPAD_ID:
      Out->Length = 21u;
      Out->Kind   = ShengWn8030FrameTouchpad;
      return Out->Kind;
    case 0x22u:
    case 0x23u:
    case 0x24u:
      break;
    default:
      Out->Report = (const wn8030_u8 *)0;
      Out->Kind   = ShengWn8030FrameOther;
      return Out->Kind;
  }

  Out->Report = (const wn8030_u8 *)0;
  if (Frame[5] != 0x38u || Frame[6] != 0x80u) {
    Out->Kind = ShengWn8030FrameOther;
    return Out->Kind;
  }
  switch (Frame[7]) {
    case 0xA2u:
      if ((Frame[12] & 3u) == 3u) {
        Out->Attached = 1;
      } else if ((Frame[12] & 3u) == 0u) {
        Out->Attached = 0;
      } else {
        Out->Attached = -1;
      }
      Out->Kind = ShengWn8030FrameAttach;
      return Out->Kind;
    case 0x64u:
      Out->Kind = (Frame[8] == 0x06u) ? ShengWn8030FrameAccel : ShengWn8030FrameOther;
      return Out->Kind;
    case 0x24u:
    case 0x31u:
    case 0x32u:
      Out->Kind = ShengWn8030FrameAuth;
      return Out->Kind;
    default:
      Out->Kind = ShengWn8030FrameOther;
      return Out->Kind;
  }
}

/* Maps a USB HID Usage Page 0x07 keycode to UEFI EFI_INPUT_KEY (ScanCode / UnicodeChar).
 * Returns 1 if mapped to a boot-menu navigation/action key, 0 otherwise. */
static inline int
ShengWn8030MapHidKey (wn8030_u8 HidUsage, SHENG_WN8030_KEY *OutKey)
{
  if (OutKey == (SHENG_WN8030_KEY *)0) {
    return 0;
  }
  OutKey->ScanCode    = SHENG_WN8030_SCAN_NULL;
  OutKey->UnicodeChar = 0u;

  if (HidUsage == 0x52u) { OutKey->ScanCode = SHENG_WN8030_SCAN_UP;    return 1; }
  if (HidUsage == 0x51u) { OutKey->ScanCode = SHENG_WN8030_SCAN_DOWN;  return 1; }
  if (HidUsage == 0x50u) { OutKey->ScanCode = SHENG_WN8030_SCAN_LEFT;  return 1; }
  if (HidUsage == 0x4Fu) { OutKey->ScanCode = SHENG_WN8030_SCAN_RIGHT; return 1; }
  if (HidUsage == 0x28u || HidUsage == 0x58u) {
    OutKey->UnicodeChar = SHENG_WN8030_CHAR_CR;
    return 1;
  }
  if (HidUsage == 0x2Cu) { OutKey->UnicodeChar = (wn8030_u16)' ';  return 1; }
  if (HidUsage == 0x29u) { OutKey->ScanCode    = SHENG_WN8030_SCAN_ESC; return 1; }
  if (HidUsage >= 0x1Eu && HidUsage <= 0x23u) {
    OutKey->UnicodeChar = (wn8030_u16)('1' + (HidUsage - 0x1Eu));
    return 1;
  }
  if (HidUsage == 0x07u) { OutKey->UnicodeChar = (wn8030_u16)'d';  return 1; }
  return 0;
}

static inline void
ShengWn8030QueuePush (SHENG_WN8030_CTX *Ctx, SHENG_WN8030_KEY Key)
{
  if (Ctx->QueueCount >= SHENG_WN8030_KEY_QUEUE_CAP) {
    /* Drop oldest key if queue fills so recent user intent is preserved. */
    Ctx->QueueHead = (wn8030_u8)((Ctx->QueueHead + 1u) % SHENG_WN8030_KEY_QUEUE_CAP);
    Ctx->QueueCount--;
  }
  wn8030_u8 Tail = (wn8030_u8)((Ctx->QueueHead + Ctx->QueueCount) % SHENG_WN8030_KEY_QUEUE_CAP);
  Ctx->KeyQueue[Tail] = Key;
  Ctx->QueueCount++;
  Ctx->KeysQueued++;
}

static inline int
ShengWn8030PopKey (SHENG_WN8030_CTX *Ctx, SHENG_WN8030_KEY *OutKey)
{
  if (Ctx == (SHENG_WN8030_CTX *)0 || OutKey == (SHENG_WN8030_KEY *)0 || Ctx->QueueCount == 0u) {
    return 0;
  }
  *OutKey = Ctx->KeyQueue[Ctx->QueueHead];
  Ctx->QueueHead = (wn8030_u8)((Ctx->QueueHead + 1u) % SHENG_WN8030_KEY_QUEUE_CAP);
  Ctx->QueueCount--;
  return 1;
}

/* Processes one 9-byte WN8030 keyboard report (report[0] == 0x05, report[3..8] = 6 key slots)
 * with press-edge debouncing & rollover tracking. Returns number of newly queued keys. */
static inline wn8030_u32
ShengWn8030ProcessKeyboardReport (
  SHENG_WN8030_CTX *Ctx,
  const wn8030_u8   Report[SHENG_WN8030_KEYBOARD_REPORT]
  )
{
  if (Ctx == (SHENG_WN8030_CTX *)0 || Report == (const wn8030_u8 *)0 || Report[0] != SHENG_WN8030_KEYBOARD_ID) {
    return 0u;
  }
  /* USB HID ErrorRollOver (0x01 in key array): preserve PrevKeys without spurious re-triggers. */
  if (Report[3] == 0x01u) {
    return 0u;
  }

  wn8030_u32 Queued = 0u;
  for (wn8030_u32 i = 0u; i < 6u; i++) {
    wn8030_u8 Kc = Report[3u + i];
    if (Kc <= 0x03u) {
      continue;
    }
    int SeenBefore = 0;
    for (wn8030_u32 p = 0u; p < 6u; p++) {
      if (Ctx->PrevKeys[p] == Kc) {
        SeenBefore = 1;
        break;
      }
    }
    if (!SeenBefore) {
      for (wn8030_u32 j = 0u; j < i; j++) {
        if (Report[3u + j] == Kc) {
          SeenBefore = 1;
          break;
        }
      }
    }
    if (!SeenBefore) {
      SHENG_WN8030_KEY Key;
      if (ShengWn8030MapHidKey (Kc, &Key)) {
        ShengWn8030QueuePush (Ctx, Key);
        Queued++;
      }
    }
  }

  for (wn8030_u32 i = 0u; i < 6u; i++) {
    wn8030_u8 Kc = Report[3u + i];
    Ctx->PrevKeys[i] = (Kc > 0x03u) ? Kc : 0u;
  }
  return Queued;
}

/* ---------- MMIO / TLMM / CmdDb / RPMh / GCC / GENI I2C Hardware Primitives ---------- */

static inline wn8030_u32
ShengWn8030Rd32 (const SHENG_WN8030_CTX *Ctx, wn8030_u64 Addr)
{
  return Ctx->Ops.Read32 (Ctx->Ops.Ctx, Addr);
}

static inline void
ShengWn8030Wr32 (const SHENG_WN8030_CTX *Ctx, wn8030_u64 Addr, wn8030_u32 Val)
{
  Ctx->Ops.Write32 (Ctx->Ops.Ctx, Addr, Val);
}

static inline void
ShengWn8030StallUs (const SHENG_WN8030_CTX *Ctx, wn8030_u32 Us)
{
  Ctx->Ops.StallUs (Ctx->Ops.Ctx, Us);
}

static inline void
ShengWn8030StallMs (const SHENG_WN8030_CTX *Ctx, wn8030_u32 Ms)
{
  for (wn8030_u32 i = 0u; i < Ms; i++) {
    Ctx->Ops.StallUs (Ctx->Ops.Ctx, 1000u);
  }
}

static inline wn8030_u64
ShengWn8030PinAddr (wn8030_u32 Pin, wn8030_u32 RegOff)
{
  return SHENG_WN8030_PA_TLMM + ((wn8030_u64)Pin * (wn8030_u64)SHENG_WN8030_TLMM_STRIDE) + (wn8030_u64)RegOff;
}

static inline void
ShengWn8030PinSetOut (const SHENG_WN8030_CTX *Ctx, wn8030_u32 Pin, int High)
{
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (Pin, SHENG_WN8030_TLMM_IO), High ? 2u : 0u);
}

static inline int
ShengWn8030PinLevel (const SHENG_WN8030_CTX *Ctx, wn8030_u32 Pin)
{
  return (ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (Pin, SHENG_WN8030_TLMM_IO)) & 1u) != 0u ? 1 : 0;
}

/* Reads lid (GPIO 171) and tablet-mode (GPIO 172) hall sensors (both active-low, pull-up).
 * Returns 1 if cover is open/usable (neither closed over screen nor folded behind tablet),
 * 0 if closed or folded behind tablet. */
static inline int
ShengWn8030CheckHall (SHENG_WN8030_CTX *Ctx, int ConfigurePullups)
{
  if (ConfigurePullups) {
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_LID, SHENG_WN8030_TLMM_INTR_CFG),
                     ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_LID, SHENG_WN8030_TLMM_INTR_CFG)) & ~1u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_TABLET, SHENG_WN8030_TLMM_INTR_CFG),
                     ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_TABLET, SHENG_WN8030_TLMM_INTR_CFG)) & ~1u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_LID, SHENG_WN8030_TLMM_CTL), 3u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_TABLET, SHENG_WN8030_TLMM_CTL), 3u);
    ShengWn8030StallUs (Ctx, 50u);
  }
  int LidClosed  = !ShengWn8030PinLevel (Ctx, SHENG_WN8030_GPIO_HALL_LID);
  int TabletMode = !ShengWn8030PinLevel (Ctx, SHENG_WN8030_GPIO_HALL_TABLET);
  Ctx->HallGated = (wn8030_u8)((LidClosed || TabletMode) ? 1u : 0u);
  return Ctx->HallGated ? 0 : 1;
}

/* Strictly 4-byte-aligned reads from AOP cmd-db (0x81C60000, UNCACHED_UNBUFFERED_XN). */
static inline wn8030_u8
ShengWn8030CmdDbU8 (const SHENG_WN8030_CTX *Ctx, wn8030_u32 Off)
{
  wn8030_u32 Word = ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_CMD_DB + (wn8030_u64)(Off & ~3u));
  return (wn8030_u8)((Word >> (8u * (Off & 3u))) & 0xFFu);
}

static inline wn8030_u16
ShengWn8030CmdDbLe16 (const SHENG_WN8030_CTX *Ctx, wn8030_u32 Off)
{
  return (wn8030_u16)((wn8030_u16)ShengWn8030CmdDbU8 (Ctx, Off) |
                      ((wn8030_u16)ShengWn8030CmdDbU8 (Ctx, Off + 1u) << 8));
}

static inline wn8030_u32
ShengWn8030CmdDbLe32 (const SHENG_WN8030_CTX *Ctx, wn8030_u32 Off)
{
  if ((Off & 3u) == 0u) {
    return ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_CMD_DB + (wn8030_u64)Off);
  }
  return (wn8030_u32)ShengWn8030CmdDbLe16 (Ctx, Off) |
         ((wn8030_u32)ShengWn8030CmdDbLe16 (Ctx, Off + 2u) << 16);
}

static inline int
ShengWn8030CmdDbFindAddr (
  const SHENG_WN8030_CTX *Ctx,
  const char             *Name,
  wn8030_u32             *OutAddr
  )
{
  if (Ctx == (const SHENG_WN8030_CTX *)0 || Name == (const char *)0 || OutAddr == (wn8030_u32 *)0) {
    return 0;
  }
  if (ShengWn8030CmdDbLe32 (Ctx, 4u) != SHENG_WN8030_CMD_DB_MAGIC) {
    return 0;
  }
  wn8030_u8 Id[8];
  ShengWn8030Zero (Id, 8u);
  for (wn8030_u32 i = 0u; i < 8u && Name[i] != '\0'; i++) {
    Id[i] = (wn8030_u8)Name[i];
  }
  for (wn8030_u32 s = 0u; s < 8u; s++) {
    wn8030_u32 SlaveOff = 8u + 16u * s;
    if (ShengWn8030CmdDbLe16 (Ctx, SlaveOff) == 0u) {
      break;
    }
    wn8030_u32 Heads = 144u + (wn8030_u32)ShengWn8030CmdDbLe16 (Ctx, SlaveOff + 2u);
    wn8030_u32 Data  = 144u + (wn8030_u32)ShengWn8030CmdDbLe16 (Ctx, SlaveOff + 4u);
    wn8030_u32 Count = (wn8030_u32)ShengWn8030CmdDbLe16 (Ctx, SlaveOff + 6u);
    if (Heads > SHENG_WN8030_CMD_DB_SIZE || Count > (SHENG_WN8030_CMD_DB_SIZE - Heads) / 24u) {
      return 0;
    }
    for (wn8030_u32 e = 0u; e < Count; e++) {
      wn8030_u32 EntryOff = Heads + 24u * e;
      int Match = 1;
      for (wn8030_u32 i = 0u; i < 8u; i++) {
        if (ShengWn8030CmdDbU8 (Ctx, EntryOff + i) != Id[i]) {
          Match = 0;
          break;
        }
      }
      if (!Match) {
        continue;
      }
      wn8030_u32 Addr   = ShengWn8030CmdDbLe32 (Ctx, EntryOff + 16u);
      wn8030_u32 AuxLen = (wn8030_u32)ShengWn8030CmdDbLe16 (Ctx, EntryOff + 20u);
      wn8030_u32 AuxOff = (wn8030_u32)ShengWn8030CmdDbLe16 (Ctx, EntryOff + 22u);
      if (Addr == 0u || Data > SHENG_WN8030_CMD_DB_SIZE || AuxOff > (SHENG_WN8030_CMD_DB_SIZE - Data) ||
          AuxLen > (SHENG_WN8030_CMD_DB_SIZE - Data - AuxOff)) {
        return 0;
      }
      *OutAddr = Addr;
      return 1;
    }
  }
  return 0;
}

/* Sends one active-only RPMh write via APPS RSC DRV2 TCS 2 (matching QcomRpmh.c,
 * KeyboardProbe.cpp, and CpuFreqProbe.cpp:580-595).
 * NEVER enables RSC_DRV_IRQ_ENABLE bit 2 (macOS AdspProbe SPI 5 handler only services
 * TCS 1, so leaving bit 2 set causes an unhandled level-IRQ storm on CPU 0).
 * Returns 1 on success, 0 if TCS 2 stayed busy (non-idle) across a warm reset. */
static inline int
ShengWn8030RpmhSendOne (
  const SHENG_WN8030_CTX *Ctx,
  wn8030_u32              DrvMajor,
  wn8030_u32              Addr,
  wn8030_u32              Val
  )
{
  const wn8030_u64 TcsBlock = SHENG_WN8030_PA_APPS_RSC + (wn8030_u64)SHENG_WN8030_RSC_TCS_OFFSET;
  const wn8030_u32 TcsIdx   = SHENG_WN8030_RSC_TCS_INDEX;
  const wn8030_u32 TcsBit   = 1u << TcsIdx;
  const wn8030_u32 TcsBase  = 672u * TcsIdx;

  const wn8030_u32 IrqClr = 0x08u;
  const wn8030_u32 Wait   = (DrvMajor >= 3u) ? 0x20u : 0x10u;
  const wn8030_u32 Ctrl   = (DrvMajor >= 3u) ? 0x24u : 0x14u;
  const wn8030_u32 Status = (DrvMajor >= 3u) ? 0x28u : 0x18u;
  const wn8030_u32 CmdEn  = (DrvMajor >= 3u) ? 0x2Cu : 0x1Cu;
  const wn8030_u32 MsgId  = (DrvMajor >= 3u) ? 0x34u : 0x30u;
  const wn8030_u32 CAddr  = (DrvMajor >= 3u) ? 0x38u : 0x34u;
  const wn8030_u32 CData  = (DrvMajor >= 3u) ? 0x3Cu : 0x38u;
  const wn8030_u32 CStat  = CData + 4u; /* CMD0_STATUS: BIT(16) = CMD_STATUS_COMPL */

  /* Explicitly keep RSC_DRV_IRQ_ENABLE bit 2 cleared (never leak SPI 5 bit 2 to macOS). */
  wn8030_u32 IrqEn = ShengWn8030Rd32 (Ctx, TcsBlock);
  if ((IrqEn & TcsBit) != 0u) {
    ShengWn8030Wr32 (Ctx, TcsBlock, IrqEn & ~TcsBit);
  }

  /* Wait bounded (up to 5 ms) for TCS 2 CONTROLLER_IDLE (bit 0) before programming.
   * Refuses safely instead of overwriting an in-flight TCS left across a warm reset. */
  int Idle = 0;
  for (wn8030_u32 t = 0u; t < 500u; t++) {
    if ((ShengWn8030Rd32 (Ctx, TcsBlock + TcsBase + Status) & 1u) != 0u) {
      Idle = 1;
      break;
    }
    ShengWn8030StallUs (Ctx, 10u);
  }
  if (!Idle) {
    return 0;
  }

  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + Ctrl,  0u);
  ShengWn8030Wr32 (Ctx, TcsBlock + IrqClr,          TcsBit);
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + MsgId, 8u | (1u << 8) | (1u << 16));
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + CAddr, Addr);
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + CData, Val);
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + Wait,  1u);
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + CmdEn, 1u);
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + Ctrl,  (1u << 16));
  ShengWn8030StallUs (Ctx, 2u);
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + Ctrl,  (1u << 16) | (1u << 24));

  /* Mandatory post-trigger settle (~384 cycles of 19.2 MHz XO clock) so RSC latches
   * AMC_MODE_TRIGGER across the CDC boundary before we sample Status / CMD0_STATUS
   * (read-only CMD0_STATUS retains BIT(16) from the prior vote until trigger latches). */
  ShengWn8030StallUs (Ctx, 20u);

  /* Bounded wait up to 2 ms: confirm via CONTROLLER_IDLE (bit 0) + CMD_STATUS_COMPL (bit 16),
   * matching CpuFreqProbe.cpp:584-595 without ever enabling RSC_DRV_IRQ_ENABLE bit 2. */
  int Done = 0;
  for (wn8030_u32 t = 0u; t < 200u; t++) {
    if ((ShengWn8030Rd32 (Ctx, TcsBlock + TcsBase + Status) & 1u) != 0u &&
        (ShengWn8030Rd32 (Ctx, TcsBlock + TcsBase + CStat) & (1u << 16)) != 0u) {
      Done = 1;
      break;
    }
    ShengWn8030StallUs (Ctx, 10u);
  }

  ShengWn8030Wr32 (Ctx, TcsBlock + IrqClr, TcsBit);
  if (!Done) {
    /* Only clear Ctrl/CmdEn if controller returned to IDLE; never slam a still-busy TCS! */
    if ((ShengWn8030Rd32 (Ctx, TcsBlock + TcsBase + Status) & 1u) != 0u) {
      ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + Ctrl,  0u);
      ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + CmdEn, 0u);
    }
    return 0;
  }

  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + Ctrl,  0u);
  ShengWn8030Wr32 (Ctx, TcsBlock + TcsBase + CmdEn, 0u);
  return 1;
}

static inline int
ShengWn8030SetupRails (SHENG_WN8030_CTX *Ctx)
{
  wn8030_u32 Addr12 = 0u;
  wn8030_u32 Addr13 = 0u;
  if (!ShengWn8030CmdDbFindAddr (Ctx, "ldob12", &Addr12)) {
    Ctx->FailStage  = ShengWn8030StageRails;
    Ctx->FailDetail = 0x100;
    return 0;
  }
  if (!ShengWn8030CmdDbFindAddr (Ctx, "ldob13", &Addr13)) {
    Ctx->FailStage  = ShengWn8030StageRails;
    Ctx->FailDetail = 0x101;
    return 0;
  }

  wn8030_u32 DrvMajor = (ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_APPS_RSC) >> 16) & 0xFFu;
  if (DrvMajor == 0u || DrvMajor > 15u) {
    Ctx->FailStage  = ShengWn8030StageRails;
    Ctx->FailDetail = 0x102;
    return 0;
  }
  Ctx->RscTouched = 1u;

  /* Mode 7 (HPM), voltage in mV, enable = 1 (exact order from KeyboardProbe.cpp:318-322). */
  if (!ShengWn8030RpmhSendOne (Ctx, DrvMajor, Addr12 + 8u, 7u) ||
      !ShengWn8030RpmhSendOne (Ctx, DrvMajor, Addr12,      SHENG_WN8030_RAIL_LDOB12_MV) ||
      !ShengWn8030RpmhSendOne (Ctx, DrvMajor, Addr12 + 4u, 1u) ||
      !ShengWn8030RpmhSendOne (Ctx, DrvMajor, Addr13 + 8u, 7u) ||
      !ShengWn8030RpmhSendOne (Ctx, DrvMajor, Addr13,      SHENG_WN8030_RAIL_LDOB13_MV) ||
      !ShengWn8030RpmhSendOne (Ctx, DrvMajor, Addr13 + 4u, 1u)) {
    Ctx->FailStage  = ShengWn8030StageRails;
    Ctx->FailDetail = 0x103;
    return 0;
  }
  return 1;
}

static inline wn8030_u64
ShengWn8030DfsLevelHz (wn8030_u32 Cfg, wn8030_u32 MReg, wn8030_u32 NReg)
{
  wn8030_u32 Src  = (Cfg >> 8) & 7u;
  wn8030_u32 Mode = (Cfg >> 12) & 3u;
  wn8030_u32 Hid  = Cfg & 0x1Fu;
  wn8030_u64 Rate = (Src == 0u) ? 19200000ULL :
                    (Src == 1u) ? 600000000ULL :
                    (Src == 6u) ? 300000000ULL : 0ULL;
  if (Rate == 0ULL) {
    return 0ULL;
  }
  if (Hid != 0u) {
    Rate = (Rate * 2ULL) / (wn8030_u64)(Hid + 1u);
  }
  if (Mode != 0u) {
    wn8030_u32 M = MReg & 0xFFFFu;
    wn8030_u32 N = ((~NReg) & 0xFFFFu) + M;
    if (N != 0u) {
      Rate = (Rate * (wn8030_u64)M) / (wn8030_u64)N;
    }
  }
  return Rate;
}

static inline int
ShengWn8030SetupClocks (SHENG_WN8030_CTX *Ctx)
{
  static const wn8030_u32 kHalts[5] = {
    SHENG_WN8030_GCC_HALT_CORE,
    SHENG_WN8030_GCC_HALT_S_AHB,
    SHENG_WN8030_GCC_HALT_M_AHB,
    SHENG_WN8030_GCC_HALT_CORE_2X,
    SHENG_WN8030_GCC_HALT_SE1
  };
  wn8030_u32 GpllEn = ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_GPLL0_ENABLE);
  ShengWn8030Wr32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_GPLL0_ENABLE, GpllEn | 1u);
  int PllOk = 0;
  for (wn8030_u32 i = 0u; i < 2000u; i++) {
    if ((ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_GPLL0_MODE) & (1u << 31)) != 0u) {
      PllOk = 1;
      break;
    }
    ShengWn8030StallUs (Ctx, 10u);
  }
  if (!PllOk) {
    Ctx->FailStage  = ShengWn8030StageClocks;
    Ctx->FailDetail = -1;
    return 0;
  }

  wn8030_u32 Vote = ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_QUP2_VOTE);
  ShengWn8030Wr32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_QUP2_VOTE, Vote | SHENG_WN8030_GCC_QUP2_VOTE_BITS);

  for (wn8030_u32 t = 0u; t < 2000u; t++) {
    int Running = 1;
    for (wn8030_u32 k = 0u; k < 5u; k++) {
      wn8030_u32 V = ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_GCC + kHalts[k]);
      if ((V & SHENG_WN8030_CBCR_CLK_OFF) != 0u && (V & 2u) == 0u) {
        Running = 0;
        break;
      }
    }
    if (Running) {
      /* Brief post-vote settle so HW_CTL branches finish ungating before QUP2 SE1 MMIO. */
      ShengWn8030StallUs (Ctx, 50u);
      Ctx->ClocksEnabled = 1u;
      return 1;
    }
    ShengWn8030StallUs (Ctx, 10u);
  }
  Ctx->FailStage  = ShengWn8030StageClocks;
  Ctx->FailDetail = -60;
  return 0;
}

/* ---------- Pure FIFO/MMIO Polling GENI I2C Engine (Zero DMA, Zero Interrupts) ---------- */

static inline void
ShengGeniDrainRxDiscard (const SHENG_WN8030_CTX *Ctx)
{
  const wn8030_u64 Se = SHENG_WN8030_PA_QUP2_SE1;
  wn8030_u32 Words = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_RX_FIFO_STATUS) & 0x01FFFFFFu;
  if (Words > 64u) {
    Words = 64u;
  }
  for (wn8030_u32 i = 0u; i < Words; i++) {
    (void)ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_RX_FIFO);
  }
}

static inline void
ShengGeniCancelAbort (const SHENG_WN8030_CTX *Ctx)
{
  const wn8030_u64 Se = SHENG_WN8030_PA_QUP2_SE1;
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_WATERMARK, 0u);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_CMD_CTRL, SHENG_GENI_CMD_CTRL_CANCEL);
  int Cancelled = 0;
  for (wn8030_u32 i = 0u; i < 500u; i++) {
    wn8030_u32 St = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_M_IRQ_STATUS);
    if ((St & SHENG_GENI_M_CMD_CANCEL) != 0u) {
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, St);
      Cancelled = 1;
      break;
    }
    if ((ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_STATUS) & 1u) == 0u) {
      if (St != 0u) {
        ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, St);
      }
      Cancelled = 1;
      break;
    }
    ShengWn8030StallUs (Ctx, 10u);
  }
  if (!Cancelled) {
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_CMD_CTRL, SHENG_GENI_CMD_CTRL_ABORT);
    for (wn8030_u32 i = 0u; i < 1000u; i++) {
      wn8030_u32 St = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_M_IRQ_STATUS);
      if ((St & SHENG_GENI_M_CMD_ABORT) != 0u) {
        ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, St);
        break;
      }
      if ((ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_STATUS) & 1u) == 0u) {
        if (St != 0u) {
          ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, St);
        }
        break;
      }
      ShengWn8030StallUs (Ctx, 10u);
    }
  }
  ShengGeniDrainRxDiscard (Ctx);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
}

static inline int
ShengWn8030SetupBus (SHENG_WN8030_CTX *Ctx)
{
  const wn8030_u64 Se = SHENG_WN8030_PA_QUP2_SE1;
  wn8030_u32 Proto = (ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_FW_REVISION) >> 8) & 0xFFu;
  if (Proto != SHENG_GENI_PROTO_I2C) {
    Ctx->FailStage  = ShengWn8030StageBus;
    Ctx->FailDetail = (wn8030_i32)(0x200u | Proto);
    return 0;
  }
  if ((ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_IF_DISABLE) & 1u) != 0u) {
    Ctx->FailStage  = ShengWn8030StageBus;
    Ctx->FailDetail = 0x2FF;
    return 0;
  }

  /* Quiesce any stale warm-reset transfer & mask SPI 583 BEFORE changing clocks/pin defaults. */
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_EN, 0u);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_SE_IRQ_EN,
                   ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_SE_IRQ_EN) & ~SHENG_GENI_SE_M_IRQ_EN);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_WATERMARK, 0u);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_RX_WATERMARK, 0u);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
  if ((ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_STATUS) & 1u) != 0u) {
    ShengGeniCancelAbort (Ctx);
    if ((ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_STATUS) & 1u) != 0u) {
      Ctx->FailStage  = ShengWn8030StageBus;
      Ctx->FailDetail = 0x301;
      return 0;
    }
  }

  /* Discover 19.2 MHz DFS performance level on GCC_QUPV3_WRAP2_S1_CLK_SRC (0x1E148). */
  wn8030_u32 Level = 0xFFu;
  for (wn8030_u32 l = 0u; l < SHENG_WN8030_DFS_LEVELS; l++) {
    wn8030_u32 Cfg  = ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_SE1_RCG + 0x1Cu + 4u * l);
    wn8030_u32 MReg = ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_SE1_RCG + 0x5Cu + 4u * l);
    wn8030_u32 NReg = ShengWn8030Rd32 (Ctx, SHENG_WN8030_PA_GCC + SHENG_WN8030_GCC_SE1_RCG + 0x9Cu + 4u * l);
    if (ShengWn8030DfsLevelHz (Cfg, MReg, NReg) == 19200000ULL) {
      Level = l;
      break;
    }
  }

  if (Level != 0xFFu) {
    wn8030_u32 Div;
    wn8030_u32 Counters;
    if (Ctx->Khz == 100u) {
      Div      = 7u;
      Counters = (10u << 20) | (12u << 10) | 26u;
    } else if (Ctx->Khz == 400u) {
      Div      = 2u;
      Counters = (5u << 20) | (11u << 10) | 22u;
    } else {
      Ctx->Khz = 1000u;
      Div      = 1u;
      Counters = (2u << 20) | (8u << 10) | 18u;
    }
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_CGC_CTRL,
                     ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_CGC_CTRL) | 0x7Fu);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_SE_DMA_GENERAL_CFG,
                     ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_SE_DMA_GENERAL_CFG) | 0x0Fu);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_OUTPUT_CTRL, 0x7Fu);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_FORCE_DEFAULT, 1u);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_SE_GSI_EVENT_EN, 0u);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_CLK_SEL, Level);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_SER_M_CLK_CFG, (Div << 4) | 1u);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_SCL_COUNTERS, Counters);
  } else if ((ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_SER_M_CLK_CFG) & 1u) == 0u ||
             ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_SCL_COUNTERS) == 0u) {
    Ctx->FailStage  = ShengWn8030StageBus;
    Ctx->FailDetail = 0x300;
    return 0;
  }

  /* Pure FIFO mode, 8-bit words, 4 bytes per FIFO word, little-endian on the wire. */
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_DMA_MODE, 0u);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_PACK0, 0x0007F8FEu);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_PACK1, 0x000FFEFEu);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_RX_PACK0, 0x0007F8FEu);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_RX_PACK1, 0x000FFEFEu);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_BYTE_GRAN, 0u);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_WATERMARK, 0u);

  wn8030_u32 TxW = (ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_HW_PARAM_0) >> 16) & 0x3Fu;
  wn8030_u32 RxW = (ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_HW_PARAM_1) >> 16) & 0x3Fu;
  Ctx->TxFifoWords = (TxW != 0u) ? TxW : 16u;
  Ctx->RxFifoWords = (RxW != 0u) ? RxW : 16u;

  ShengGeniDrainRxDiscard (Ctx);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
  return 1;
}

static inline int
ShengGeniWritePoll (
  SHENG_WN8030_CTX *Ctx,
  const wn8030_u8  *Bytes,
  wn8030_u32        Length,
  int               HoldStretch
  )
{
  if (Bytes == (const wn8030_u8 *)0 || Length == 0u) {
    return 0;
  }
  const wn8030_u64 Se = SHENG_WN8030_PA_QUP2_SE1;
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_LEN, Length);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_CMD0,
                   (SHENG_GENI_OP_WRITE << 27) |
                   ((wn8030_u32)(SHENG_WN8030_I2C_ADDR & 0x7Fu) << 9) |
                   (HoldStretch ? SHENG_GENI_STOP_STRETCH : 0u));
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_WATERMARK, 1u);

  wn8030_u32 TxDone   = 0u;
  wn8030_u32 BudgetUs = 25000u + Length * 100u; /* ~76 ms max for 513B, safe even at 100 kHz */
  wn8030_u32 Elapsed  = 0u;

  while (Elapsed < BudgetUs) {
    wn8030_u32 St = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_M_IRQ_STATUS);
    if (St != 0u) {
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, St);
    }
    if ((St & SHENG_GENI_M_ERRORS) != 0u) {
      Ctx->I2cErrors++;
      Ctx->LastIrqStatus = St;
      ShengGeniCancelAbort (Ctx);
      return 0;
    }
    if (TxDone < Length) {
      wn8030_u32 Used = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_TX_FIFO_STATUS) & 0x0FFFFFFFu;
      wn8030_u32 Room = (Used < Ctx->TxFifoWords) ? (Ctx->TxFifoWords - Used) : 0u;
      while (Room > 0u && TxDone < Length) {
        wn8030_u32 Word = 0u;
        for (wn8030_u32 k = 0u; k < 4u && TxDone < Length; k++) {
          Word |= ((wn8030_u32)Bytes[TxDone++]) << (8u * k);
        }
        ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_FIFO, Word);
        Room--;
      }
      if (TxDone == Length) {
        ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_WATERMARK, 0u);
      }
    }
    if ((St & SHENG_GENI_M_CMD_DONE) != 0u) {
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_WATERMARK, 0u);
      if (TxDone == Length) {
        return 1;
      }
      Ctx->I2cErrors++;
      Ctx->LastIrqStatus = St;
      return 0;
    }
    ShengWn8030StallUs (Ctx, 10u);
    Elapsed += 10u;
  }

  Ctx->I2cErrors++;
  Ctx->LastIrqStatus = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_M_IRQ_STATUS);
  ShengGeniCancelAbort (Ctx);
  return 0;
}

static inline int
ShengGeniReadAfterWritePoll (
  SHENG_WN8030_CTX *Ctx,
  const wn8030_u8  *CmdBytes,
  wn8030_u32        CmdLen,
  wn8030_u8        *RxBuf,
  wn8030_u32        RxLen
  )
{
  if (CmdBytes == (const wn8030_u8 *)0 || CmdLen == 0u || RxBuf == (wn8030_u8 *)0 || RxLen == 0u) {
    return 0;
  }
  if (!ShengGeniWritePoll (Ctx, CmdBytes, CmdLen, 1)) {
    return 0;
  }

  const wn8030_u64 Se = SHENG_WN8030_PA_QUP2_SE1;
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
  if (RxLen > 4u) {
    wn8030_u32 Mark = (Ctx->RxFifoWords > 1u) ? (Ctx->RxFifoWords - 1u) : 1u;
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_RX_WATERMARK, Mark);
    ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_RX_RFR_WATERMARK, Ctx->RxFifoWords);
  }
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_RX_LEN, RxLen);
  ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_CMD0,
                   (SHENG_GENI_OP_READ << 27) | ((wn8030_u32)(SHENG_WN8030_I2C_ADDR & 0x7Fu) << 9));

  wn8030_u32 RxDone   = 0u;
  wn8030_u32 BudgetUs = 25000u + RxLen * 100u;
  wn8030_u32 Elapsed  = 0u;

  while (Elapsed < BudgetUs) {
    wn8030_u32 St = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_M_IRQ_STATUS);
    if (St != 0u) {
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, St);
    }
    if ((St & SHENG_GENI_M_ERRORS) != 0u) {
      Ctx->I2cErrors++;
      Ctx->LastIrqStatus = St;
      ShengGeniCancelAbort (Ctx);
      return 0;
    }

    wn8030_u32 Words = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_RX_FIFO_STATUS) & 0x01FFFFFFu;
    while (Words > 0u) {
      wn8030_u32 Word = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_RX_FIFO);
      for (wn8030_u32 k = 0u; k < 4u && RxDone < RxLen; k++) {
        RxBuf[RxDone++] = (wn8030_u8)((Word >> (8u * k)) & 0xFFu);
      }
      Words--;
    }

    if ((St & SHENG_GENI_M_CMD_DONE) != 0u) {
      /* Final drain in case last words landed concurrently with CMD_DONE. */
      Words = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_RX_FIFO_STATUS) & 0x01FFFFFFu;
      while (Words > 0u) {
        wn8030_u32 Word = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_RX_FIFO);
        for (wn8030_u32 k = 0u; k < 4u && RxDone < RxLen; k++) {
          RxBuf[RxDone++] = (wn8030_u8)((Word >> (8u * k)) & 0xFFu);
        }
        Words--;
      }
      if (RxDone == RxLen) {
        return 1;
      }
      Ctx->I2cErrors++;
      Ctx->LastIrqStatus = St;
      return 0;
    }

    ShengWn8030StallUs (Ctx, 10u);
    Elapsed += 10u;
  }

  Ctx->I2cErrors++;
  Ctx->LastIrqStatus = ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_M_IRQ_STATUS);
  ShengGeniCancelAbort (Ctx);
  return 0;
}

/* ---------- WN8030 High-Level Controller Transactions ---------- */

static inline int
ShengWn8030RomWrite (SHENG_WN8030_CTX *Ctx, wn8030_u8 Cmd)
{
  wn8030_u8 Pair[2];
  Pair[0] = SHENG_WN8030_REG_WRITE;
  Pair[1] = Cmd;
  return ShengGeniWritePoll (Ctx, Pair, 2u, 0);
}

static inline wn8030_i32
ShengWn8030RomRead (SHENG_WN8030_CTX *Ctx)
{
  wn8030_u8 Reg = SHENG_WN8030_REG_WRITE;
  wn8030_u8 Val = 0u;
  if (!ShengGeniReadAfterWritePoll (Ctx, &Reg, 1u, &Val, 1u)) {
    return -1;
  }
  return (wn8030_i32)Val;
}

static inline wn8030_i32
ShengWn8030RomState (SHENG_WN8030_CTX *Ctx)
{
  if (!ShengWn8030RomWrite (Ctx, SHENG_WN8030_ROM_STATE)) {
    return -1;
  }
  return ShengWn8030RomRead (Ctx);
}

static inline int
ShengWn8030SendControl (SHENG_WN8030_CTX *Ctx, wn8030_u8 Command, wn8030_u8 Value)
{
  wn8030_u32 Len = ShengWn8030BuildControlCmd (Ctx->TxBuf, Command, &Value, 1u);
  if (Len == 0u) {
    return 0;
  }
  return ShengGeniWritePoll (Ctx, Ctx->TxBuf, Len, 0);
}

static inline int
ShengWn8030ReadAndHandleFrame (SHENG_WN8030_CTX *Ctx)
{
  wn8030_u8 Reg = SHENG_WN8030_REG_READ;
  if (!ShengGeniReadAfterWritePoll (Ctx, &Reg, 1u, Ctx->RxFrame, SHENG_WN8030_FRAME_BYTES)) {
    return 0;
  }
  Ctx->FramesRead++;
  SHENG_WN8030_FRAME F;
  SHENG_WN8030_FRAME_KIND Kind = ShengWn8030ParseFrame (Ctx->RxFrame, &F);
  if (Kind == ShengWn8030FrameKeyboard) {
    Ctx->CoverAttached = 1u;
    if (!Ctx->HallGated) {
      (void)ShengWn8030ProcessKeyboardReport (Ctx, F.Report);
    }
  } else if (Kind == ShengWn8030FrameAttach) {
    if (F.Attached == 1) {
      int WasAttached = (int)Ctx->CoverAttached;
      Ctx->CoverAttached = 1u;
      if (!WasAttached) {
        (void)ShengWn8030SendControl (Ctx, SHENG_WN8030_CMD_KEYBOARD_POWER, 1u);
      }
    } else {
      if (F.Attached == 0) {
        Ctx->CoverAttached = 0u;
      }
      ShengWn8030Zero (Ctx->PrevKeys, sizeof (Ctx->PrevKeys));
    }
  }
  return 1;
}

/* ---------- Clean Cold-Reset Teardown (MANDATORY BEFORE EVERY OS HANDOFF!) ---------- */

static inline void
ShengWn8030Shutdown (SHENG_WN8030_CTX *Ctx)
{
  if (Ctx == (SHENG_WN8030_CTX *)0) {
    return;
  }
  if (Ctx->HwTouched && Ctx->Ops.Read32 != 0 && Ctx->Ops.Write32 != 0 && Ctx->Ops.StallUs != 0) {
    if (Ctx->FirmwareBooted && Ctx->ClocksEnabled && Ctx->I2cErrors == 0u) {
      /* Best-effort cover power-down notification before board MCU cold reset
       * (skipped if I2C errors already tripped so teardown never stalls on a wedged bus). */
      (void)ShengWn8030SendControl (Ctx, SHENG_WN8030_CMD_KEYBOARD_POWER, 0u);
    }

    /* Guarantee RSC_DRV_IRQ_ENABLE bit 2 (TCS 2) is cleared before OS handoff so macOS
     * AdspProbe (SPI 5 -> TCS 1 only) + CpuFreqProbe (TCS 2) never hit a level-IRQ storm. */
    if (Ctx->RscTouched) {
      const wn8030_u64 TcsBlock = SHENG_WN8030_PA_APPS_RSC + (wn8030_u64)SHENG_WN8030_RSC_TCS_OFFSET;
      const wn8030_u32 TcsBit   = 1u << SHENG_WN8030_RSC_TCS_INDEX;
      wn8030_u32 IrqEn = ShengWn8030Rd32 (Ctx, TcsBlock);
      if ((IrqEn & TcsBit) != 0u) {
        ShengWn8030Wr32 (Ctx, TcsBlock, IrqEn & ~TcsBit);
      }
      ShengWn8030Wr32 (Ctx, TcsBlock + 0x08u, TcsBit);
    }

    /* Hold WN8030 in cold reset + sleep low so macOS KeyboardProbe & Windows NANO8030
     * always start from an identical cold-reset Boot ROM state. */
    ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_SLEEP, 0);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_SLEEP, SHENG_WN8030_TLMM_CTL), (1u << 9) | 1u);
    ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_RESET, 0);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_RESET, SHENG_WN8030_TLMM_CTL), (1u << 9));
    ShengWn8030StallMs (Ctx, 2u);

    /* Disarm and clear TLMM interrupt latches on GPIO 62 / 171 / 172 (no stale SPI 208). */
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_CFG), 0u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_STATUS), 0u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_LID, SHENG_WN8030_TLMM_INTR_CFG),
                     ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_LID, SHENG_WN8030_TLMM_INTR_CFG)) & ~1u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_LID, SHENG_WN8030_TLMM_INTR_STATUS), 0u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_TABLET, SHENG_WN8030_TLMM_INTR_CFG),
                     ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_TABLET, SHENG_WN8030_TLMM_INTR_CFG)) & ~1u);
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_HALL_TABLET, SHENG_WN8030_TLMM_INTR_STATUS), 0u);

    /* Quiesce QUP2 SE1 GENI master cleanly (DMA stays 0, apps_smmu untouched). */
    if (Ctx->ClocksEnabled) {
      const wn8030_u64 Se = SHENG_WN8030_PA_QUP2_SE1;
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_EN, 0u);
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_SE_IRQ_EN,
                       ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_SE_IRQ_EN) & ~SHENG_GENI_SE_M_IRQ_EN);
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_TX_WATERMARK, 0u);
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_RX_WATERMARK, 0u);
      if ((ShengWn8030Rd32 (Ctx, Se + SHENG_GENI_STATUS) & 1u) != 0u) {
        ShengGeniCancelAbort (Ctx);
      } else {
        ShengGeniDrainRxDiscard (Ctx);
        ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
      }
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_DMA_MODE, 0u);
      ShengWn8030Wr32 (Ctx, Se + SHENG_GENI_SE_GSI_EVENT_EN, 0u);
    }
  }

  Ctx->Active         = 0u;
  Ctx->FirmwareBooted = 0u;
  Ctx->HwTouched      = 0u;
  Ctx->RscTouched     = 0u;
  Ctx->ClocksEnabled  = 0u;
  Ctx->CoverAttached  = 0u;
  Ctx->QueueHead      = 0u;
  Ctx->QueueCount     = 0u;
  ShengWn8030Zero (Ctx->PrevKeys, sizeof (Ctx->PrevKeys));
}

/* ---------- Full Bring-Up Entrypoint & Non-Blocking Menu Poll Service ---------- */

static inline int
ShengWn8030Init (
  SHENG_WN8030_CTX       *Ctx,
  const SHENG_WN8030_OPS *Ops,
  const wn8030_u8        *FwImage,
  wn8030_u32              FwSize,
  wn8030_u32              Khz
  )
{
  if (Ctx == (SHENG_WN8030_CTX *)0 || Ops == (const SHENG_WN8030_OPS *)0 ||
      Ops->Read32 == 0 || Ops->Write32 == 0 || Ops->StallUs == 0) {
    return 0;
  }
  ShengWn8030Zero (Ctx, (wn8030_u32)sizeof (*Ctx));
  Ctx->Ops.Read32  = Ops->Read32;
  Ctx->Ops.Write32 = Ops->Write32;
  Ctx->Ops.StallUs = Ops->StallUs;
  Ctx->Ops.Ctx     = Ops->Ctx;
  Ctx->Khz = (Khz == 100u || Khz == 400u || Khz == 1000u) ? Khz : SHENG_WN8030_DEFAULT_KHZ;

  /* 1. Validate "NANO IC" firmware header + byte-sum checksum BEFORE touching ANY hardware! */
  wn8030_u32 CodeSize = 0u;
  wn8030_i32 ImgRc = ShengWn8030ImageCheck (FwImage, FwSize, &CodeSize);
  if (ImgRc != 0) {
    Ctx->FailStage  = ShengWn8030StageImage;
    Ctx->FailDetail = ImgRc;
    return 0;
  }

  /* 2. Check lid (GPIO 171) and tablet-mode (GPIO 172) hall sensors BEFORE rails/clocks.
   *    If the cover is closed over the screen or folded behind the tablet, skip with 0 delay! */
  if (!ShengWn8030CheckHall (Ctx, 1)) {
    Ctx->FailStage  = ShengWn8030StageHallGated;
    Ctx->FailDetail = 1;
    return 0;
  }

  /* 3. Configure WN8030 control & I2C9 pins (matching KeyboardProbe.cpp:287-294). */
  Ctx->HwTouched = 1u;
  ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_RESET, 0);
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_RESET, SHENG_WN8030_TLMM_CTL), (1u << 9));
  ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_SLEEP, 0);
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_SLEEP, SHENG_WN8030_TLMM_CTL), (1u << 9) | 1u);
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_STATUS, SHENG_WN8030_TLMM_CTL), 0u);
  Ctx->StatusPinLevel = (wn8030_u8)ShengWn8030PinLevel (Ctx, SHENG_WN8030_GPIO_STATUS);
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_SDA, SHENG_WN8030_TLMM_CTL), (1u << 2));
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_SCL, SHENG_WN8030_TLMM_CTL), (1u << 2));

  /* GPIO 62: input (preserve pull), latch rising edges in INTR_STATUS via RAW_STATUS_EN
   * while leaving INTR_ENABLE (bit 0) = 0 so GIC SPI 208 never fires in UEFI! */
  wn8030_u32 IrqCtl = ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_CTL)) & 3u;
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_CTL), IrqCtl);
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_CFG),
                   (3u << 5) | (1u << 4) | (1u << 2) | (1u << 1));
  ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_STATUS), 0u);

  /* 4. Power up vreg_l12b_1p8 (1800 mV) + vreg_l13b_3p3 (3296 mV) via CmdDb + RPMh TCS 2. */
  if (!ShengWn8030SetupRails (Ctx)) {
    ShengWn8030Shutdown (Ctx);
    return 0;
  }

  /* 5. Vote GCC GPLL0 + QUP2 clocks and prepare QUP2 SE1 GENI I2C FIFO polling engine. */
  if (!ShengWn8030SetupClocks (Ctx) || !ShengWn8030SetupBus (Ctx)) {
    ShengWn8030Shutdown (Ctx);
    return 0;
  }

  /* 6. Release reset/sleep, probe Boot ROM ID 0xC8 + Idle state 0, upload RAM firmware
   *    (up to 2 attempts to recover any stale warm-reboot chip state cleanly). */
  int Booted = 0;
  for (wn8030_u32 Attempt = 0u; Attempt < 2u && !Booted; Attempt++) {
    if (Attempt > 0u) {
      ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_SLEEP, 0);
      ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_RESET, 0);
      ShengWn8030StallMs (Ctx, 30u);
      if (!ShengWn8030SetupBus (Ctx)) {
        break;
      }
    }

    ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_SLEEP, 0);
    ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_RESET, 0);
    ShengWn8030StallMs (Ctx, (Attempt == 0u) ? 10u : 25u);
    ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_RESET, 1);
    ShengWn8030StallMs (Ctx, 20u);
    ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_SLEEP, 1);
    ShengWn8030StallMs (Ctx, 5u);

    if (!ShengWn8030RomWrite (Ctx, SHENG_WN8030_ROM_ID)) {
      Ctx->FailStage  = ShengWn8030StageBootRom;
      Ctx->FailDetail = 1;
      continue;
    }
    wn8030_i32 Id = ShengWn8030RomRead (Ctx);
    Ctx->RomId    = (wn8030_u8)(Id & 0xFF);
    if (Id != (wn8030_i32)SHENG_WN8030_BOOT_ID) {
      Ctx->FailStage  = ShengWn8030StageBootRom;
      Ctx->FailDetail = Id;
      continue;
    }
    wn8030_i32 St = ShengWn8030RomState (Ctx);
    if (St != (wn8030_i32)SHENG_WN8030_ROM_STATE_IDLE) {
      Ctx->FailStage  = ShengWn8030StageBootRom;
      Ctx->FailDetail = 0x100 | (St & 0xFF);
      continue;
    }

    /* Header command -> verify state == Wn8030RomHeader (1) */
    wn8030_u32 HdrLen = ShengWn8030BuildHeaderCmd (Ctx->TxBuf, FwImage, CodeSize);
    if (!ShengGeniWritePoll (Ctx, Ctx->TxBuf, HdrLen, 0)) {
      Ctx->FailStage  = ShengWn8030StageUpload;
      Ctx->FailDetail = -10;
      continue;
    }
    wn8030_i32 HdrSt = ShengWn8030RomState (Ctx);
    if (HdrSt != (wn8030_i32)SHENG_WN8030_ROM_STATE_HEADER) {
      Ctx->FailStage  = ShengWn8030StageUpload;
      Ctx->FailDetail = 0x100 | (HdrSt & 0xFF);
      continue;
    }

    /* Data chunks (503 bytes each, 99 blocks for 49,756-byte image) */
    int ChunksOk = 1;
    for (wn8030_u32 Off = 0u, Next = 0u; Off < CodeSize; Off = Next) {
      wn8030_u32 N = ShengWn8030BuildDataCmd (Ctx->TxBuf, FwImage, CodeSize, Off, &Next);
      if (N == 0u || !ShengGeniWritePoll (Ctx, Ctx->TxBuf, N, 0)) {
        Ctx->FailStage  = ShengWn8030StageUpload;
        Ctx->FailDetail = (wn8030_i32)(0x10000u | (Off & 0xFFFFu));
        ChunksOk = 0;
        break;
      }
    }
    if (!ChunksOk) {
      continue;
    }

    /* Verify -> stall 10 ms -> state == Wn8030RomVerified (3) */
    if (!ShengWn8030RomWrite (Ctx, SHENG_WN8030_ROM_VERIFY)) {
      Ctx->FailStage  = ShengWn8030StageUpload;
      Ctx->FailDetail = -11;
      continue;
    }
    ShengWn8030StallMs (Ctx, 10u);
    wn8030_i32 VerSt = ShengWn8030RomState (Ctx);
    if (VerSt != (wn8030_i32)SHENG_WN8030_ROM_STATE_VERIFIED) {
      Ctx->FailStage  = ShengWn8030StageUpload;
      Ctx->FailDetail = 0x200 | (VerSt & 0xFF);
      continue;
    }

    /* Discard pre-boot IRQ edges, issue BOOT, and let runtime firmware start. */
    ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_STATUS), 0u);
    if (!ShengWn8030RomWrite (Ctx, SHENG_WN8030_ROM_BOOT)) {
      Ctx->FailStage  = ShengWn8030StageUpload;
      Ctx->FailDetail = -12;
      continue;
    }
    ShengWn8030StallMs (Ctx, 50u);
    Booted = 1;
  }

  if (!Booted) {
    ShengWn8030Shutdown (Ctx);
    return 0;
  }

  Ctx->FirmwareBooted = 1u;
  Ctx->Active         = 1u;
  Ctx->FailStage      = ShengWn8030StageReady;
  Ctx->FailDetail     = 0;

  /* 7. Wake cover controller (WN8030_CMD_KEYBOARD_POWER = 1) and drain initial attach/response frames. */
  (void)ShengWn8030SendControl (Ctx, SHENG_WN8030_CMD_KEYBOARD_POWER, 1u);
  for (wn8030_u32 i = 0u; i < 4u; i++) {
    wn8030_u32 IrqSt = ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_STATUS));
    int IrqHi = ShengWn8030PinLevel (Ctx, SHENG_WN8030_GPIO_IRQ);
    if ((IrqSt & 1u) == 0u && !IrqHi) {
      break;
    }
    if ((IrqSt & 1u) != 0u) {
      ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_STATUS), 0u);
    }
    if (!ShengWn8030ReadAndHandleFrame (Ctx)) {
      break;
    }
  }
  return 1;
}

/* Non-blocking service tick called from the boot menu loop (ElapsedMs since last tick).
 * Checks hall sensors, drains latched GPIO 62 frames (bounded), and maintains 12 s keepalive. */
static inline void
ShengWn8030Service (SHENG_WN8030_CTX *Ctx, wn8030_u32 ElapsedMs)
{
  if (Ctx == (SHENG_WN8030_CTX *)0 || !Ctx->Active) {
    return;
  }

  wn8030_u8 WasGated = Ctx->HallGated;
  (void)ShengWn8030CheckHall (Ctx, 0);
  if (Ctx->HallGated && !WasGated) {
    ShengWn8030Zero (Ctx->PrevKeys, sizeof (Ctx->PrevKeys));
  }

  for (wn8030_u32 n = 0u; n < SHENG_WN8030_DRAIN_BUDGET; n++) {
    wn8030_u32 IrqSt = ShengWn8030Rd32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_STATUS));
    int IrqHi = ShengWn8030PinLevel (Ctx, SHENG_WN8030_GPIO_IRQ);
    if ((IrqSt & 1u) == 0u && !IrqHi) {
      break;
    }
    /* Clear latch BEFORE I2C read so a rising edge arriving mid-transfer is never lost. */
    if ((IrqSt & 1u) != 0u) {
      ShengWn8030Wr32 (Ctx, ShengWn8030PinAddr (SHENG_WN8030_GPIO_IRQ, SHENG_WN8030_TLMM_INTR_STATUS), 0u);
    }
    if (!ShengWn8030ReadAndHandleFrame (Ctx)) {
      break;
    }
    /* If only level was high (no fresh edge latch), read once per tick to avoid spinning on a stuck-high pin. */
    if ((IrqSt & 1u) == 0u) {
      break;
    }
  }

  Ctx->KeepaliveAccumMs += ElapsedMs;
  if (Ctx->KeepaliveAccumMs >= SHENG_WN8030_KEEPALIVE_MS) {
    Ctx->KeepaliveAccumMs = 0u;
    if (!Ctx->HallGated) {
      ShengWn8030PinSetOut (Ctx, SHENG_WN8030_GPIO_SLEEP, 1);
      (void)ShengWn8030SendControl (Ctx, SHENG_WN8030_CMD_KEYBOARD_POWER, 1u);
      /* One opportunistic frame read in case an edge was missed across long idle. */
      (void)ShengWn8030ReadAndHandleFrame (Ctx);
    }
  }
}

#endif /* SHENG_WN8030_KBD_H */
