// SPDX-License-Identifier: MIT
// SharkyBootMenu.h — Portable, zero-float, zero-heap full-screen 32-bit GOP
// framebuffer renderer for Xiaomi Pad 6S Pro 12.4 (sheng / SM8550, 3048x2032).
//
// Features:
//   - Deep matte obsidian canvas (#0A0D13), zero gradients, zero color banding.
//   - Analytical Q24.8 fixed-point Signed Distance Field (SDF) rounded cards,
//     badges, utility pills, and crisp vector OS emblems (Windows 11 4-pane,
//     HyperOS squircle, Linux terminal, Fastboot bolt, Default star, Power).
//   - Dual native optical-size UTF-8 RLE font atlases (SharkyBootMenuFont.h):
//       * gSharkyFontLg (64px Semibold): Title + Hero OS card titles
//       * gSharkyFontSm (34px Medium):   Live RAM/Storage pill, partition
//         subtitles, default badges, utility pills, countdown & keycap legend
//   - Adaptive 2-column / 3-column Hero OS Card layout in landscape (3048x2032)
//     and clean vertical stack in portrait (2032x3048) or 4..6 primary OSes.
//   - Zero-flicker dirty-rect updates for 10Hz countdown bar + status strip.
//   - 100% pure-black framebuffer clear (0x00000000) before OS handoff.
#ifndef SHARKY_BOOT_MENU_H
#define SHARKY_BOOT_MENU_H

#include "SharkyBootMenuFont.h"
#include "SharkyBootMenuBrand.h"

#define SHARKY_MENU_ITEM_COUNT  2u  /* Legacy default count */
#define SHARKY_MENU_MAX_ITEMS   8u  /* Up to 5 primary OSes + 3 utility pills */
#define SHARKY_MENU_LABEL_MAX   64u /* Null-terminated UTF-8 display label */
#define SHARKY_MENU_SUB_MAX     80u /* Null-terminated UTF-8 subtitle */
#define SHARKY_MENU_TEXT_MAX    128u
#define SHARKY_MENU_REF_HEIGHT  2032u

/* Solid matte obsidian palette (0x00RRGGBB) */
#define SHARKY_COL_CANVAS       0x0A0D13u
#define SHARKY_COL_TITLE        0xF5F7FAu
#define SHARKY_COL_HW_BG        0x121824u
#define SHARKY_COL_HW_BD        0x243044u
#define SHARKY_COL_HW_TX        0x9AA8BEu
#define SHARKY_COL_CARD_SEL_BG  0x151C2Bu
#define SHARKY_COL_CARD_SEL_BD  0x4D9BFFu
#define SHARKY_COL_CARD_SEL_TX  0xF5F7FAu
#define SHARKY_COL_CARD_SEL_SUB 0x9BB0CEu
#define SHARKY_COL_CARD_UNS_BG  0x10141Eu
#define SHARKY_COL_CARD_UNS_BD  0x212938u
#define SHARKY_COL_CARD_UNS_TX  0x8C98AEu
#define SHARKY_COL_CARD_UNS_SUB 0x5D697Eu
#define SHARKY_COL_ACCENT       0x4D9BFFu
#define SHARKY_COL_ACCENT_WIN   0x4D9BFFu
#define SHARKY_COL_ACCENT_HYP   0xFF6E24u
#define SHARKY_COL_ACCENT_LNX   0x38C985u
#define SHARKY_COL_ACCENT_FB    0xA78BFAu
#define SHARKY_COL_ACCENT_DEF   0xFBBF24u
#define SHARKY_COL_ACCENT_PWR   0xF87171u
#define SHARKY_COL_TRACK_BG     0x20293Bu
#define SHARKY_COL_DIVIDER      0x1B2230u
#define SHARKY_COL_HINT_TX      0x6E7C94u
#define SHARKY_COL_STATUS_TX    0xCFDCEFu
#define SHARKY_COL_STATUS_MUTED 0x808EA6u
#define SHARKY_COL_STATUS_OK    0x6EE7B7u
#define SHARKY_COL_STATUS_WARN  0xFCA5A5u

typedef enum {
  SharkyPixelBgrx = 0, /* EFI PixelBlueGreenRedReserved8BitPerColor: LE 0x00RRGGBB */
  SharkyPixelRgbx = 1  /* EFI PixelRedGreenBlueReserved8BitPerColor: LE 0x00BBGGRR */
} SHARKY_PIXEL_FORMAT;

typedef enum {
  SharkyIconGeneric  = 0,
  SharkyIconWindows  = 1,
  SharkyIconHyperOs  = 2,
  SharkyIconLinux    = 3,
  SharkyIconFastboot = 4,
  SharkyIconDefault  = 5,
  SharkyIconPower    = 6
} SHARKY_ICON_KIND;

typedef enum {
  SharkyRolePrimary = 0, /* Hero OS card (Windows 11, HyperOS, Linux) */
  SharkyRoleUtility = 1  /* Secondary action pill (Toggle Default, Fastboot, Power Off) */
} SHARKY_ITEM_ROLE;

typedef struct {
  sharky_u32         *Pixels;
  sharky_u32          Width;
  sharky_u32          Height;
  sharky_u32          Stride; /* PixelsPerScanLine (>= Width) */
  SHARKY_PIXEL_FORMAT Format;
} SHARKY_FB;

typedef struct {
  sharky_i32 X;
  sharky_i32 Y;
  sharky_i32 W;
  sharky_i32 H;
} SHARKY_RECT;

typedef struct {
  char             Label[SHARKY_MENU_LABEL_MAX];
  char             Subtitle[SHARKY_MENU_SUB_MAX];
  SHARKY_ICON_KIND Icon;
  SHARKY_ITEM_ROLE Role;
  sharky_u32       AccentHex;  /* 0 = auto from Icon */
  sharky_u8        Shortcut;   /* '1'..'6' or 0 for none */
} SHARKY_MENU_ENTRY_DESC;

typedef struct {
  sharky_u32             LangEn; /* 0 = zh-CN, 1 = en-US */
  char                   Title[SHARKY_MENU_TEXT_MAX];
  char                   HwInfo[SHARKY_MENU_TEXT_MAX];
  char                   FooterHint[SHARKY_MENU_TEXT_MAX];
  sharky_u32             ItemCount;
  SHARKY_MENU_ENTRY_DESC Items[SHARKY_MENU_MAX_ITEMS];
} SHARKY_MENU_SPEC;

typedef struct {
  sharky_u32  ScaleNum;
  sharky_u32  ScaleDen;
  sharky_u32  ItemCount;
  sharky_u32  PrimaryCount;
  sharky_u32  UtilityCount;
  sharky_u32  HeroMode;      /* 1 = side-by-side 2/3-col Hero cards, 0 = vertical stack */
  sharky_u32  LangEn;
  SHARKY_MENU_SPEC Spec;     /* Saved copy so legacy wrappers work seamlessly */
  SHARKY_RECT AvatarRect;
  SHARKY_RECT TitleRect;
  SHARKY_RECT HwPillRect;
  SHARKY_RECT CardRect[SHARKY_MENU_MAX_ITEMS];
  SHARKY_RECT CardsBounds;
  SHARKY_RECT StatusBounds;
  SHARKY_RECT DividerRect;
  sharky_i32  FooterCenterY;
  sharky_i32  CardRadius256;
  sharky_i32  PillRadius256;
  sharky_i32  BorderWidth256;
  sharky_i32  BorderSelWidth256;
  sharky_i32  HairlineHeight;
  sharky_i32  PillInsetX;
  sharky_i32  PillWidth;
  sharky_i32  PillHeight;
  sharky_i32  TextInsetX;
  sharky_i32  TextRightPad;
} SHARKY_MENU_LAYOUT;

/* ---------- String & UTF-8 helpers ---------- */

static inline void
SharkyCopyUtf8 (char *Dst, sharky_u32 DstCap, const char *Src)
{
  if (Dst == NULL || DstCap == 0u) {
    return;
  }
  sharky_u32 i = 0u;
  if (Src != NULL) {
    while (Src[i] != '\0' && i + 1u < DstCap) {
      sharky_u8 Ch = (sharky_u8)Src[i];
      Dst[i] = (Ch >= 0x20u && Ch != 0x7Fu) ? (char)Ch : ' ';
      i++;
    }
    /* Avoid slicing a multi-byte UTF-8 sequence in half at buffer boundary */
    while (i > 0u && (((sharky_u8)Dst[i - 1u] & 0xC0u) == 0x80u || ((sharky_u8)Dst[i - 1u] >= 0xC0u))) {
      sharky_u8 Prev = (sharky_u8)Dst[i - 1u];
      if (Prev >= 0xC0u) {
        i--;
        break;
      }
      /* Walk back over continuation bytes; check if sequence was complete */
      sharky_u32 SeqStart = i - 1u;
      while (SeqStart > 0u && ((sharky_u8)Dst[SeqStart] & 0xC0u) == 0x80u) {
        SeqStart--;
      }
      sharky_u8 Lead = (sharky_u8)Dst[SeqStart];
      sharky_u32 Need = 1u;
      if ((Lead & 0xE0u) == 0xC0u)      { Need = 2u; }
      else if ((Lead & 0xF0u) == 0xE0u) { Need = 3u; }
      else if ((Lead & 0xF8u) == 0xF0u) { Need = 4u; }
      if (i - SeqStart < Need) {
        i = SeqStart;
      }
      break;
    }
  }
  Dst[i] = '\0';
}

static inline void
SharkyCopyLabel (char *Dst, sharky_u32 DstCap, const char *Src)
{
  SharkyCopyUtf8 (Dst, DstCap, Src);
}

/* Decode one UTF-8 codepoint from S[*Pos..], advancing *Pos safely. */
static inline sharky_u32
SharkyNextUtf8 (const char *S, sharky_u32 *Pos)
{
  sharky_u32 i = *Pos;
  sharky_u8 B0 = (sharky_u8)S[i];
  if (B0 == 0u) {
    return 0u;
  }
  if (B0 < 0x80u) {
    *Pos = i + 1u;
    return (sharky_u32)B0;
  }
  if ((B0 & 0xE0u) == 0xC0u && S[i + 1u] != '\0') {
    sharky_u8 B1 = (sharky_u8)S[i + 1u];
    if ((B1 & 0xC0u) == 0x80u) {
      *Pos = i + 2u;
      return (((sharky_u32)(B0 & 0x1Fu)) << 6) | (sharky_u32)(B1 & 0x3Fu);
    }
  } else if ((B0 & 0xF0u) == 0xE0u && S[i + 1u] != '\0' && S[i + 2u] != '\0') {
    sharky_u8 B1 = (sharky_u8)S[i + 1u];
    sharky_u8 B2 = (sharky_u8)S[i + 2u];
    if ((B1 & 0xC0u) == 0x80u && (B2 & 0xC0u) == 0x80u) {
      *Pos = i + 3u;
      return (((sharky_u32)(B0 & 0x0Fu)) << 12) | (((sharky_u32)(B1 & 0x3Fu)) << 6) | (sharky_u32)(B2 & 0x3Fu);
    }
  } else if ((B0 & 0xF8u) == 0xF0u && S[i + 1u] != '\0' && S[i + 2u] != '\0' && S[i + 3u] != '\0') {
    sharky_u8 B1 = (sharky_u8)S[i + 1u];
    sharky_u8 B2 = (sharky_u8)S[i + 2u];
    sharky_u8 B3 = (sharky_u8)S[i + 3u];
    if ((B1 & 0xC0u) == 0x80u && (B2 & 0xC0u) == 0x80u && (B3 & 0xC0u) == 0x80u) {
      *Pos = i + 4u;
      return (((sharky_u32)(B0 & 0x07u)) << 18) | (((sharky_u32)(B1 & 0x3Fu)) << 12) |
             (((sharky_u32)(B2 & 0x3Fu)) << 6) | (sharky_u32)(B3 & 0x3Fu);
    }
  }
  *Pos = i + 1u;
  return (sharky_u32)'?';
}

/* ---------- Pixel / Math / SDF primitives ---------- */

static inline sharky_u32
SharkyPackRgb (SHARKY_PIXEL_FORMAT Fmt, sharky_u8 R, sharky_u8 G, sharky_u8 B)
{
  if (Fmt == SharkyPixelRgbx) {
    return ((sharky_u32)B << 16) | ((sharky_u32)G << 8) | (sharky_u32)R;
  }
  return ((sharky_u32)R << 16) | ((sharky_u32)G << 8) | (sharky_u32)B;
}

static inline sharky_u32
SharkyPackHex (SHARKY_PIXEL_FORMAT Fmt, sharky_u32 RgbHex)
{
  sharky_u8 R = (sharky_u8)((RgbHex >> 16) & 0xFFu);
  sharky_u8 G = (sharky_u8)((RgbHex >> 8) & 0xFFu);
  sharky_u8 B = (sharky_u8)(RgbHex & 0xFFu);
  return SharkyPackRgb (Fmt, R, G, B);
}

static inline void
SharkyUnpackPixel (SHARKY_PIXEL_FORMAT Fmt, sharky_u32 Px, sharky_u8 *R, sharky_u8 *G, sharky_u8 *B)
{
  if (Fmt == SharkyPixelRgbx) {
    *R = (sharky_u8)(Px & 0xFFu);
    *G = (sharky_u8)((Px >> 8) & 0xFFu);
    *B = (sharky_u8)((Px >> 16) & 0xFFu);
  } else {
    *R = (sharky_u8)((Px >> 16) & 0xFFu);
    *G = (sharky_u8)((Px >> 8) & 0xFFu);
    *B = (sharky_u8)(Px & 0xFFu);
  }
}

static inline sharky_u32
SharkyBlendRgb (SHARKY_PIXEL_FORMAT Fmt, sharky_u32 BgPx, sharky_u32 FgHex, sharky_u32 Alpha255)
{
  if (Alpha255 == 0u) {
    return BgPx;
  }
  if (Alpha255 >= 255u) {
    return SharkyPackHex (Fmt, FgHex);
  }
  sharky_u8 Br, Bg, Bb;
  SharkyUnpackPixel (Fmt, BgPx, &Br, &Bg, &Bb);
  sharky_u32 Fr = (FgHex >> 16) & 0xFFu;
  sharky_u32 Fg = (FgHex >> 8) & 0xFFu;
  sharky_u32 Fb = FgHex & 0xFFu;
  sharky_u32 Inv = 255u - Alpha255;
  sharky_u8 Or = (sharky_u8)((Fr * Alpha255 + (sharky_u32)Br * Inv + 127u) / 255u);
  sharky_u8 Og = (sharky_u8)((Fg * Alpha255 + (sharky_u32)Bg * Inv + 127u) / 255u);
  sharky_u8 Ob = (sharky_u8)((Fb * Alpha255 + (sharky_u32)Bb * Inv + 127u) / 255u);
  return SharkyPackRgb (Fmt, Or, Og, Ob);
}

static inline sharky_u32
SharkyMixHex (sharky_u32 BaseHex, sharky_u32 TintHex, sharky_u32 TintAlpha255)
{
  sharky_u32 Br = (BaseHex >> 16) & 0xFFu;
  sharky_u32 Bg = (BaseHex >> 8) & 0xFFu;
  sharky_u32 Bb = BaseHex & 0xFFu;
  sharky_u32 Tr = (TintHex >> 16) & 0xFFu;
  sharky_u32 Tg = (TintHex >> 8) & 0xFFu;
  sharky_u32 Tb = TintHex & 0xFFu;
  sharky_u32 Inv = 255u - TintAlpha255;
  sharky_u32 Or = (Tr * TintAlpha255 + Br * Inv + 127u) / 255u;
  sharky_u32 Og = (Tg * TintAlpha255 + Bg * Inv + 127u) / 255u;
  sharky_u32 Ob = (Tb * TintAlpha255 + Bb * Inv + 127u) / 255u;
  return (Or << 16) | (Og << 8) | Ob;
}

static inline sharky_u64
SharkyISqrt64 (sharky_u64 N)
{
  sharky_u64 Res = 0u;
  sharky_u64 Bit = 1ULL << 62;
  while (Bit > N) {
    Bit >>= 2;
  }
  while (Bit != 0u) {
    if (N >= Res + Bit) {
      N -= Res + Bit;
      Res = (Res >> 1) + Bit;
    } else {
      Res >>= 1;
    }
    Bit >>= 2;
  }
  return Res;
}

static inline sharky_i32
SharkyScaleI32 (sharky_i32 Val, sharky_u32 Num, sharky_u32 Den)
{
  if (Num == Den) {
    return Val;
  }
  sharky_i64 Prod = (sharky_i64)Val * (sharky_i64)Num;
  if (Prod >= 0) {
    return (sharky_i32)((Prod + (sharky_i64)(Den / 2u)) / (sharky_i64)Den);
  }
  return (sharky_i32)((Prod - (sharky_i64)(Den / 2u)) / (sharky_i64)Den);
}

static inline sharky_i32
SharkyClampCov255 (sharky_i64 Dist256)
{
  sharky_i64 Cov = 128 - Dist256;
  if (Cov <= 0) {
    return 0;
  }
  if (Cov >= 256) {
    return 255;
  }
  return (sharky_i32)((Cov * 255 + 128) >> 8);
}

static inline sharky_i64
SharkyRoundedRectSdf256 (
  sharky_i32 Px,
  sharky_i32 Py,
  sharky_i64 Cx256,
  sharky_i64 Cy256,
  sharky_i64 Hx256,
  sharky_i64 Hy256,
  sharky_i64 R256
  )
{
  sharky_i64 X256 = ((sharky_i64)Px << 8) + 128;
  sharky_i64 Y256 = ((sharky_i64)Py << 8) + 128;
  sharky_i64 Dx = X256 - Cx256;
  sharky_i64 Dy = Y256 - Cy256;
  if (Dx < 0) { Dx = -Dx; }
  if (Dy < 0) { Dy = -Dy; }
  if (R256 > Hx256) { R256 = Hx256; }
  if (R256 > Hy256) { R256 = Hy256; }
  sharky_i64 Qx = Dx - (Hx256 - R256);
  sharky_i64 Qy = Dy - (Hy256 - R256);
  if (Qx > 0 && Qy > 0) {
    sharky_u64 Sq = (sharky_u64)Qx * (sharky_u64)Qx + (sharky_u64)Qy * (sharky_u64)Qy;
    return (sharky_i64)SharkyISqrt64 (Sq) - R256;
  }
  return ((Qx > Qy) ? Qx : Qy) - R256;
}

static inline sharky_i64
SharkySegmentSdf256 (
  sharky_i64 Px256,
  sharky_i64 Py256,
  sharky_i64 Ax256,
  sharky_i64 Ay256,
  sharky_i64 Bx256,
  sharky_i64 By256
  )
{
  sharky_i64 Pax = Px256 - Ax256;
  sharky_i64 Pay = Py256 - Ay256;
  sharky_i64 Bax = Bx256 - Ax256;
  sharky_i64 Bay = By256 - Ay256;
  sharky_i64 Den = Bax * Bax + Bay * Bay;
  sharky_i64 H1024 = 0;
  if (Den > 0) {
    sharky_i64 Dot = Pax * Bax + Pay * Bay;
    if (Dot <= 0) {
      H1024 = 0;
    } else if (Dot >= Den) {
      H1024 = 1024;
    } else {
      H1024 = (Dot * 1024) / Den;
    }
  }
  sharky_i64 Dx = Pax - ((Bax * H1024) >> 10);
  sharky_i64 Dy = Pay - ((Bay * H1024) >> 10);
  sharky_u64 Sq = (sharky_u64)(Dx * Dx) + (sharky_u64)(Dy * Dy);
  return (sharky_i64)SharkyISqrt64 (Sq);
}

static inline void
SharkyFillRectSolid (const SHARKY_FB *Fb, sharky_i32 X, sharky_i32 Y, sharky_i32 W, sharky_i32 H, sharky_u32 RgbHex)
{
  if (Fb == NULL || Fb->Pixels == NULL || W <= 0 || H <= 0) {
    return;
  }
  sharky_i32 X0 = (X < 0) ? 0 : X;
  sharky_i32 Y0 = (Y < 0) ? 0 : Y;
  sharky_i32 X1 = X + W;
  sharky_i32 Y1 = Y + H;
  if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
  if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }
  if (X0 >= X1 || Y0 >= Y1) {
    return;
  }
  sharky_u32 Px = SharkyPackHex (Fb->Format, RgbHex);
  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    for (sharky_i32 P = X0; P < X1; P++) {
      Row[P] = Px;
    }
  }
}

/* Composite an anti-aliased SDF rounded box over existing framebuffer pixels. */
static inline void
SharkyDrawRoundedBox (
  const SHARKY_FB *Fb,
  sharky_i32       X,
  sharky_i32       Y,
  sharky_i32       W,
  sharky_i32       H,
  sharky_i32       Rad256,
  sharky_i32       Border256,
  sharky_u32       FillHex,
  sharky_u32       BorderHex,
  sharky_u32       HasBorder
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || W <= 0 || H <= 0) {
    return;
  }
  sharky_i64 Cx256 = ((sharky_i64)X * 2 + (sharky_i64)W) << 7;
  sharky_i64 Cy256 = ((sharky_i64)Y * 2 + (sharky_i64)H) << 7;
  sharky_i64 Hx256 = (sharky_i64)W << 7;
  sharky_i64 Hy256 = (sharky_i64)H << 7;
  sharky_i32 X0 = X - 2;
  sharky_i32 Y0 = Y - 2;
  sharky_i32 X1 = X + W + 2;
  sharky_i32 Y1 = Y + H + 2;
  if (X0 < 0) { X0 = 0; }
  if (Y0 < 0) { Y0 = 0; }
  if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
  if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }

  sharky_i32 RadCeil = (sharky_i32)((Rad256 + Border256 + 511) >> 8);
  sharky_i32 Fx0 = X + RadCeil;
  sharky_i32 Fx1 = X + W - RadCeil;
  sharky_i32 Fy0 = Y + RadCeil;
  sharky_i32 Fy1 = Y + H - RadCeil;
  sharky_u32 FillPx = SharkyPackHex (Fb->Format, FillHex);

  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    sharky_u32 FastY = (Py >= Fy0 && Py < Fy1) ? 1u : 0u;
    for (sharky_i32 Px = X0; Px < X1; Px++) {
      if (FastY && Px >= Fx0 && Px < Fx1) {
        Row[Px] = FillPx;
        continue;
      }
      sharky_i64 D = SharkyRoundedRectSdf256 (Px, Py, Cx256, Cy256, Hx256, Hy256, Rad256);
      sharky_i32 OuterCov = SharkyClampCov255 (D);
      if (OuterCov == 0) {
        continue;
      }
      if (!HasBorder || Border256 <= 0) {
        Row[Px] = SharkyBlendRgb (Fb->Format, Row[Px], FillHex, (sharky_u32)OuterCov);
      } else {
        sharky_u32 Col = SharkyBlendRgb (Fb->Format, Row[Px], BorderHex, (sharky_u32)OuterCov);
        sharky_i32 InnerCov = SharkyClampCov255 (D + Border256);
        if (InnerCov > 0) {
          Col = SharkyBlendRgb (Fb->Format, Col, FillHex, (sharky_u32)InnerCov);
        }
        Row[Px] = Col;
      }
    }
  }
}

/* ---------- RLE UTF-8 Font Rendering ---------- */

static inline void
SharkyDecodeRleStream (
  const sharky_u8 *Data,
  sharky_u32       DataSize,
  sharky_u32       RowOffset,
  sharky_u32       Width,
  sharky_u8       *OutRow
  )
{
  for (sharky_u32 i = 0u; i < Width; i++) {
    OutRow[i] = 0u;
  }
  sharky_u32 Pos = RowOffset;
  sharky_u32 X = 0u;
  while (X < Width && Pos < DataSize) {
    sharky_u8 Ctrl = Data[Pos++];
    if ((Ctrl & 0x80u) != 0u) {
      sharky_u32 Cnt = (sharky_u32)(Ctrl & 0x7Fu) + 1u;
      if (Pos >= DataSize) { break; }
      sharky_u8 Val = Data[Pos++];
      if (X + Cnt > Width) { Cnt = Width - X; }
      for (sharky_u32 k = 0u; k < Cnt; k++) { OutRow[X++] = Val; }
    } else {
      sharky_u32 Cnt = (sharky_u32)Ctrl + 1u;
      if (Pos + Cnt > DataSize) { Cnt = DataSize - Pos; }
      if (X + Cnt > Width) { Cnt = Width - X; }
      for (sharky_u32 k = 0u; k < Cnt; k++) { OutRow[X++] = Data[Pos++]; }
    }
  }
}

static inline sharky_i32
SharkyLookupKern256 (const SHARKY_FONT_ATLAS *Atlas, sharky_u32 LeftCp, sharky_u32 RightCp)
{
  if (Atlas == NULL || Atlas->KernCount == 0u || LeftCp > 0x7Eu || RightCp > 0x7Eu) {
    return 0;
  }
  sharky_u16 Key = (sharky_u16)(((sharky_u16)LeftCp << 8) | (sharky_u16)RightCp);
  sharky_u32 Lo = 0u;
  sharky_u32 Hi = Atlas->KernCount;
  while (Lo < Hi) {
    sharky_u32 Mid = Lo + ((Hi - Lo) >> 1);
    sharky_u16 Val = Atlas->Kerns[Mid].Pair;
    if (Val == Key) { return (sharky_i32)Atlas->Kerns[Mid].Kern256; }
    if (Val < Key)  { Lo = Mid + 1u; }
    else            { Hi = Mid; }
  }
  return 0;
}

static inline const SHARKY_FONT_GLYPH *
SharkyFindGlyph (const SHARKY_FONT_ATLAS *Atlas, sharky_u32 Cp)
{
  if (Atlas == NULL || Atlas->GlyphCount == 0u) {
    return NULL;
  }
  if (Cp >= SHARKY_FONT_ASCII_FIRST && Cp <= SHARKY_FONT_ASCII_LAST) {
    sharky_u32 Idx = Cp - SHARKY_FONT_ASCII_FIRST;
    if (Idx < Atlas->GlyphCount) {
      return &Atlas->Glyphs[Idx];
    }
  }
  /* Binary search Unicode/CJK suffix [SHARKY_FONT_ASCII_COUNT .. GlyphCount) */
  sharky_u32 Lo = SHARKY_FONT_ASCII_COUNT;
  sharky_u32 Hi = Atlas->GlyphCount;
  while (Lo < Hi) {
    sharky_u32 Mid = Lo + ((Hi - Lo) >> 1);
    sharky_u32 Val = Atlas->Glyphs[Mid].Codepoint;
    if (Val == Cp) { return &Atlas->Glyphs[Mid]; }
    if (Val < Cp)  { Lo = Mid + 1u; }
    else           { Hi = Mid; }
  }
  /* Fallback to '?' */
  return &Atlas->Glyphs[(sharky_u32)'?' - SHARKY_FONT_ASCII_FIRST];
}

static inline void
SharkyDrawAtlasGlyph (
  const SHARKY_FB         *Fb,
  const SHARKY_FONT_ATLAS *Atlas,
  const SHARKY_FONT_GLYPH *G,
  sharky_i32               DstX,
  sharky_i32               DstY,
  sharky_u32               ScaleNum,
  sharky_u32               ScaleDen,
  sharky_u32               FgHex
  )
{
  if (G == NULL || G->Width == 0u || G->Height == 0u || G->Width > SHARKY_FONT_MAX_GLYPH_W) {
    return;
  }
  const sharky_u8  *Data    = Atlas->RleData + G->DataOffset;
  const sharky_u32 *RowOffs = Atlas->RowOffsets + G->RowOffIdx;

  if (ScaleNum == ScaleDen) {
    sharky_u8 RowBuf[SHARKY_FONT_MAX_GLYPH_W];
    sharky_i32 Sw = (sharky_i32)G->Width;
    sharky_i32 Sh = (sharky_i32)G->Height;
    sharky_i32 Y0 = (DstY < 0) ? -DstY : 0;
    sharky_i32 Y1 = Sh;
    if (DstY + Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height - DstY; }
    sharky_i32 X0 = (DstX < 0) ? -DstX : 0;
    sharky_i32 X1 = Sw;
    if (DstX + X1 > (sharky_i32)Fb->Width) { X1 = (sharky_i32)Fb->Width - DstX; }
    if (X0 >= X1 || Y0 >= Y1) { return; }
    for (sharky_i32 Sy = Y0; Sy < Y1; Sy++) {
      SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy], G->Width, RowBuf);
      sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Sy) * (sharky_usize)Fb->Stride + DstX;
      for (sharky_i32 Sx = X0; Sx < X1; Sx++) {
        sharky_u8 A = RowBuf[Sx];
        if (A != 0u) {
          DstRow[Sx] = SharkyBlendRgb (Fb->Format, DstRow[Sx], FgHex, (sharky_u32)A);
        }
      }
    }
    return;
  }

  sharky_i32 DstW = SharkyScaleI32 ((sharky_i32)G->Width,  ScaleNum, ScaleDen);
  sharky_i32 DstH = SharkyScaleI32 ((sharky_i32)G->Height, ScaleNum, ScaleDen);
  if (DstW <= 0 || DstH <= 0) { return; }
  sharky_u8 Row0[SHARKY_FONT_MAX_GLYPH_W];
  sharky_u8 Row1[SHARKY_FONT_MAX_GLYPH_W];
  sharky_u32 Cached0 = 0xFFFFFFFFu;
  sharky_u32 Cached1 = 0xFFFFFFFFu;

  sharky_i32 Dy0 = (DstY < 0) ? -DstY : 0;
  sharky_i32 Dy1 = DstH;
  if (DstY + Dy1 > (sharky_i32)Fb->Height) { Dy1 = (sharky_i32)Fb->Height - DstY; }
  sharky_i32 Dx0 = (DstX < 0) ? -DstX : 0;
  sharky_i32 Dx1 = DstW;
  if (DstX + Dx1 > (sharky_i32)Fb->Width) { Dx1 = (sharky_i32)Fb->Width - DstX; }
  if (Dx0 >= Dx1 || Dy0 >= Dy1) { return; }

  sharky_u32 SrcW = G->Width;
  sharky_u32 SrcH = G->Height;
  for (sharky_i32 Dy = Dy0; Dy < Dy1; Dy++) {
    sharky_i64 Sy256 = ((((sharky_i64)Dy * 2 + 1) * (sharky_i64)SrcH * 128) / (sharky_i64)DstH) - 128;
    if (Sy256 < 0) { Sy256 = 0; }
    sharky_u32 Sy0 = (sharky_u32)(Sy256 >> 8);
    if (Sy0 >= SrcH) { Sy0 = SrcH - 1u; }
    sharky_u32 Sy1 = (Sy0 + 1u < SrcH) ? (Sy0 + 1u) : (SrcH - 1u);
    sharky_u32 Fy = (sharky_u32)(Sy256 & 0xFF);

    if (Cached0 != Sy0) {
      SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy0], SrcW, Row0);
      Cached0 = Sy0;
    }
    if (Cached1 != Sy1) {
      if (Sy1 == Sy0) {
        for (sharky_u32 i = 0u; i < SrcW; i++) { Row1[i] = Row0[i]; }
      } else {
        SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy1], SrcW, Row1);
      }
      Cached1 = Sy1;
    }

    sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Dy) * (sharky_usize)Fb->Stride + DstX;
    for (sharky_i32 Dx = Dx0; Dx < Dx1; Dx++) {
      sharky_i64 Sx256 = ((((sharky_i64)Dx * 2 + 1) * (sharky_i64)SrcW * 128) / (sharky_i64)DstW) - 128;
      if (Sx256 < 0) { Sx256 = 0; }
      sharky_u32 Sx0 = (sharky_u32)(Sx256 >> 8);
      if (Sx0 >= SrcW) { Sx0 = SrcW - 1u; }
      sharky_u32 Sx1 = (Sx0 + 1u < SrcW) ? (Sx0 + 1u) : (SrcW - 1u);
      sharky_u32 Fx = (sharky_u32)(Sx256 & 0xFF);

      sharky_u32 A00 = Row0[Sx0];
      sharky_u32 A10 = Row0[Sx1];
      sharky_u32 A01 = Row1[Sx0];
      sharky_u32 A11 = Row1[Sx1];
      sharky_u32 Top = A00 * (256u - Fx) + A10 * Fx;
      sharky_u32 Bot = A01 * (256u - Fx) + A11 * Fx;
      sharky_u32 A   = (Top * (256u - Fy) + Bot * Fy + 32768u) >> 16;
      if (A != 0u) {
        if (A > 255u) { A = 255u; }
        DstRow[Dx] = SharkyBlendRgb (Fb->Format, DstRow[Dx], FgHex, A);
      }
    }
  }
}

static inline sharky_i32
SharkyMeasureUtf8256 (const SHARKY_FONT_ATLAS *Atlas, const char *Text, sharky_u32 MaxBytes)
{
  if (Atlas == NULL || Text == NULL) { return 0; }
  sharky_i32 Total256 = 0;
  sharky_u32 Pos = 0u;
  sharky_u32 Prev = 0u;
  while (Pos < MaxBytes && Text[Pos] != '\0') {
    sharky_u32 Cp = SharkyNextUtf8 (Text, &Pos);
    if (Cp == 0u) { break; }
    if (Prev != 0u) {
      Total256 += SharkyLookupKern256 (Atlas, Prev, Cp);
    }
    const SHARKY_FONT_GLYPH *G = SharkyFindGlyph (Atlas, Cp);
    if (G != NULL) {
      Total256 += (sharky_i32)G->Advance256;
    }
    Prev = Cp;
  }
  return Total256;
}

static inline sharky_i32
SharkyMeasureUtf8ScaledPx (const SHARKY_FONT_ATLAS *Atlas, const char *Text, sharky_u32 ScaleNum, sharky_u32 ScaleDen)
{
  sharky_i32 Raw256 = SharkyMeasureUtf8256 (Atlas, Text, SHARKY_MENU_TEXT_MAX);
  return (SharkyScaleI32 (Raw256, ScaleNum, ScaleDen) + 128) >> 8;
}

/* Draw UTF-8 text optically centered on CenterY; AlignCenter=1 centers within [DstX, DstX+MaxW). */
static inline void
SharkyDrawUtf8Text (
  const SHARKY_FB         *Fb,
  const SHARKY_FONT_ATLAS *Atlas,
  const char              *Text,
  sharky_i32               DstX,
  sharky_i32               CenterY,
  sharky_i32               MaxW,
  sharky_u32               AlignCenter,
  sharky_u32               ScaleNum,
  sharky_u32               ScaleDen,
  sharky_u32               FgHex
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Atlas == NULL || Text == NULL || Text[0] == '\0' || MaxW <= 0) {
    return;
  }
  char RenderBuf[SHARKY_MENU_TEXT_MAX + 8u];
  SharkyCopyUtf8 (RenderBuf, SHARKY_MENU_TEXT_MAX, Text);
  sharky_u32 Len = 0u;
  while (RenderBuf[Len] != '\0') { Len++; }

  sharky_i32 MaxSrc256 = (ScaleNum > 0u)
                           ? (sharky_i32)(((sharky_i64)MaxW * (sharky_i64)ScaleDen * 256) / (sharky_i64)ScaleNum)
                           : (MaxW * 256);
  sharky_i32 Text256 = SharkyMeasureUtf8256 (Atlas, RenderBuf, Len);
  if (Text256 > MaxSrc256) {
    sharky_i32 Ell256 = SharkyMeasureUtf8256 (Atlas, "...", 3u);
    /* Trim whole UTF-8 codepoints until it fits with "..." */
    sharky_u32 BestByteEnd = 0u;
    sharky_u32 Pos = 0u;
    sharky_i32 Acc256 = 0;
    sharky_u32 Prev = 0u;
    while (Pos < Len) {
      sharky_u32 NextPos = Pos;
      sharky_u32 Cp = SharkyNextUtf8 (RenderBuf, &NextPos);
      if (Cp == 0u) { break; }
      sharky_i32 Step = (Prev != 0u ? SharkyLookupKern256 (Atlas, Prev, Cp) : 0);
      const SHARKY_FONT_GLYPH *G = SharkyFindGlyph (Atlas, Cp);
      if (G != NULL) { Step += (sharky_i32)G->Advance256; }
      if (Acc256 + Step + Ell256 > MaxSrc256) {
        break;
      }
      Acc256 += Step;
      BestByteEnd = NextPos;
      Prev = Cp;
      Pos = NextPos;
    }
    while (BestByteEnd > 0u && RenderBuf[BestByteEnd - 1u] == ' ') {
      BestByteEnd--;
    }
    RenderBuf[BestByteEnd + 0u] = '.';
    RenderBuf[BestByteEnd + 1u] = '.';
    RenderBuf[BestByteEnd + 2u] = '.';
    RenderBuf[BestByteEnd + 3u] = '\0';
    Len = BestByteEnd + 3u;
    Text256 = SharkyMeasureUtf8256 (Atlas, RenderBuf, Len);
  }

  sharky_i32 StartX = DstX;
  if (AlignCenter) {
    sharky_i32 DrawnW = (SharkyScaleI32 (Text256, ScaleNum, ScaleDen) + 128) >> 8;
    StartX = DstX + (MaxW - DrawnW) / 2;
  }

  sharky_i32 Pen256 = 0;
  sharky_u32 Pos = 0u;
  sharky_u32 Prev = 0u;
  while (Pos < Len && RenderBuf[Pos] != '\0') {
    sharky_u32 Cp = SharkyNextUtf8 (RenderBuf, &Pos);
    if (Cp == 0u) { break; }
    if (Prev != 0u) {
      Pen256 += SharkyLookupKern256 (Atlas, Prev, Cp);
    }
    const SHARKY_FONT_GLYPH *G = SharkyFindGlyph (Atlas, Cp);
    if (G != NULL) {
      if (G->Width > 0u && G->Height > 0u) {
        sharky_i32 SrcX256 = Pen256 + ((sharky_i32)G->BearingX << 8);
        sharky_i32 Gx = StartX + ((SharkyScaleI32 (SrcX256, ScaleNum, ScaleDen) + 128) >> 8);
        sharky_i32 Gy = CenterY + SharkyScaleI32 ((sharky_i32)G->BearingY, ScaleNum, ScaleDen);
        SharkyDrawAtlasGlyph (Fb, Atlas, G, Gx, Gy, ScaleNum, ScaleDen, FgHex);
      }
      Pen256 += (sharky_i32)G->Advance256;
    }
    Prev = Cp;
  }
}

/* ---------- Crisp Vector SDF OS Icons ---------- */

static inline sharky_u32
SharkyDefaultAccentForIcon (SHARKY_ICON_KIND Icon)
{
  switch (Icon) {
    case SharkyIconWindows:  return SHARKY_COL_ACCENT_WIN;
    case SharkyIconHyperOs:  return SHARKY_COL_ACCENT_HYP;
    case SharkyIconLinux:    return SHARKY_COL_ACCENT_LNX;
    case SharkyIconFastboot: return SHARKY_COL_ACCENT_FB;
    case SharkyIconDefault:  return SHARKY_COL_ACCENT_DEF;
    case SharkyIconPower:    return SHARKY_COL_ACCENT_PWR;
    default:                 return SHARKY_COL_ACCENT;
  }
}

/* Draw crisp vector SDF icon centered at (Cx, Cy) with nominal visual size Size px. */
static inline void
SharkyDrawVectorIcon (
  const SHARKY_FB *Fb,
  SHARKY_ICON_KIND Icon,
  sharky_i32       Cx,
  sharky_i32       Cy,
  sharky_i32       Size,
  sharky_u32       AccentHex,
  sharky_u32       IsSelected
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Size < 12) {
    return;
  }
  sharky_u32 MainCol = IsSelected ? AccentHex : SharkyMixHex (0x4C586Eu, AccentHex, 110u);
  sharky_u32 SubCol  = IsSelected ? SharkyMixHex (AccentHex, 0x1D4ED8u, 70u) : SharkyMixHex (0x3F4B60u, AccentHex, 85u);

  if (Icon == SharkyIconWindows) {
    /* Modern Windows 11 4-pane rounded square grid */
    sharky_i32 Gap  = Size / 10;
    if (Gap < 2) { Gap = 2; }
    sharky_i32 Pane = (Size - Gap) / 2;
    sharky_i32 Rad  = (Pane * 256) / 6;
    sharky_i32 X0   = Cx - (Pane + Gap / 2);
    sharky_i32 Y0   = Cy - (Pane + Gap / 2);
    sharky_i32 X1   = X0 + Pane + Gap;
    sharky_i32 Y1   = Y0 + Pane + Gap;
    sharky_u32 TopCol = IsSelected ? 0x60AFFF : MainCol;
    sharky_u32 BotCol = IsSelected ? 0x357CEB : SubCol;
    SharkyDrawRoundedBox (Fb, X0, Y0, Pane, Pane, Rad, 0, TopCol, 0, 0u);
    SharkyDrawRoundedBox (Fb, X1, Y0, Pane, Pane, Rad, 0, TopCol, 0, 0u);
    SharkyDrawRoundedBox (Fb, X0, Y1, Pane, Pane, Rad, 0, BotCol, 0, 0u);
    SharkyDrawRoundedBox (Fb, X1, Y1, Pane, Pane, Rad, 0, BotCol, 0, 0u);
    return;
  }

  if (Icon == SharkyIconHyperOs) {
    /* Xiaomi HyperOS warm-orange squircle badge with crisp white geometric emblem */
    sharky_i32 SqW = Size;
    sharky_i32 SqX = Cx - SqW / 2;
    sharky_i32 SqY = Cy - SqW / 2;
    sharky_i32 SqRad = (SqW * 256 * 29) / 100;
    SharkyDrawRoundedBox (Fb, SqX, SqY, SqW, SqW, SqRad, 0, MainCol, 0, 0u);

    /* Crisp white inner geometric Mi/HyperOS monogram: arch + inner pillar + right pillar */
    sharky_u32 Fg = IsSelected ? 0xFFFFFFu : 0xD2DAE6u;
    sharky_i32 St = Size / 10;
    if (St < 2) { St = 2; }
    sharky_i32 InW = (Size * 56) / 100;
    sharky_i32 InH = (Size * 46) / 100;
    sharky_i32 Ix0 = Cx - InW / 2;
    sharky_i32 Iy0 = Cy - InH / 2;
    sharky_i32 BarR = (St * 128);
    /* Left + middle-right arch: outer left vertical, top horizontal, middle-right vertical */
    sharky_i32 LeftSpan = (InW * 68) / 100;
    SharkyDrawRoundedBox (Fb, Ix0, Iy0, St, InH, BarR, 0, Fg, 0, 0u);
    SharkyDrawRoundedBox (Fb, Ix0, Iy0, LeftSpan, St, BarR, 0, Fg, 0, 0u);
    SharkyDrawRoundedBox (Fb, Ix0 + LeftSpan - St, Iy0, St, InH, BarR, 0, Fg, 0, 0u);
    /* Inner short leg */
    sharky_i32 MidX = Ix0 + (LeftSpan - St) / 2;
    SharkyDrawRoundedBox (Fb, MidX, Iy0 + (InH * 36) / 100, St, InH - (InH * 36) / 100, BarR, 0, Fg, 0, 0u);
    /* Right standalone 'I' pillar */
    SharkyDrawRoundedBox (Fb, Ix0 + InW - St, Iy0, St, InH, BarR, 0, Fg, 0, 0u);
    return;
  }

  /* Analytical SDF stroke icons (Linux >_, Fastboot bolt, Default star, Power) */
  sharky_i32 Half = Size / 2 + 4;
  sharky_i32 X0 = Cx - Half;
  sharky_i32 Y0 = Cy - Half;
  sharky_i32 X1 = Cx + Half;
  sharky_i32 Y1 = Cy + Half;
  if (X0 < 0) { X0 = 0; }
  if (Y0 < 0) { Y0 = 0; }
  if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
  if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }

  sharky_i64 Cx256 = ((sharky_i64)Cx << 8) + 128;
  sharky_i64 Cy256 = ((sharky_i64)Cy << 8) + 128;
  sharky_i64 R256  = ((sharky_i64)Size * 256) / 2;
  sharky_i64 Sw256 = ((sharky_i64)Size * 256) / 11;
  if (Sw256 < 384) { Sw256 = 384; }

  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    sharky_i64 Py256 = ((sharky_i64)Py << 8) + 128;
    for (sharky_i32 Px = X0; Px < X1; Px++) {
      sharky_i64 Px256 = ((sharky_i64)Px << 8) + 128;
      sharky_i64 Dist = 1000000;

      if (Icon == SharkyIconPower) {
        /* IEC Power symbol: open ring (gap at top) + vertical center stem */
        sharky_i64 Dx = Px256 - Cx256;
        sharky_i64 Dy = Py256 - Cy256;
        sharky_i64 RadRing = (R256 * 76) / 100;
        sharky_i64 Len = (sharky_i64)SharkyISqrt64 ((sharky_u64)(Dx * Dx) + (sharky_u64)(Dy * Dy));
        sharky_i64 RingD = Len - RadRing;
        if (RingD < 0) { RingD = -RingD; }
        /* Open gap at top 56 degrees: Dy < 0 && |Dx| < (-Dy * 56) / 100 */
        sharky_i64 AbsDx = (Dx < 0) ? -Dx : Dx;
        if (!(Dy < 0 && AbsDx * 100 < (-Dy) * 58)) {
          Dist = RingD - (Sw256 / 2);
        } else {
          /* Round caps at the gap endpoints */
          sharky_i64 CapX = (RadRing * 50) / 100;
          sharky_i64 CapY = -(RadRing * 86) / 100;
          sharky_i64 D1 = (sharky_i64)SharkyISqrt64 ((sharky_u64)((AbsDx - CapX) * (AbsDx - CapX)) + (sharky_u64)((Dy - CapY) * (Dy - CapY))) - (Sw256 / 2);
          if (D1 < Dist) { Dist = D1; }
        }
        sharky_i64 StemD = SharkySegmentSdf256 (Px256, Py256, Cx256, Cy256 - (R256 * 92) / 100, Cx256, Cy256 - (R256 * 8) / 100) - (Sw256 / 2);
        if (StemD < Dist) { Dist = StemD; }
      } else if (Icon == SharkyIconFastboot) {
        /* Crisp Lightning Bolt (2 diagonal strokes + horizontal bridge) */
        sharky_i64 Ax = Cx256 + (R256 * 12) / 100;
        sharky_i64 Ay = Cy256 - (R256 * 86) / 100;
        sharky_i64 Bx = Cx256 - (R256 * 42) / 100;
        sharky_i64 By = Cy256 + (R256 * 4) / 100;
        sharky_i64 Ex = Cx256 + (R256 * 36) / 100;
        sharky_i64 Ey = Cy256 - (R256 * 4) / 100;
        sharky_i64 Fx = Cx256 - (R256 * 16) / 100;
        sharky_i64 Fy = Cy256 + (R256 * 86) / 100;
        sharky_i64 D1 = SharkySegmentSdf256 (Px256, Py256, Ax, Ay, Bx, By) - (Sw256 * 55) / 100;
        sharky_i64 D2 = SharkySegmentSdf256 (Px256, Py256, Bx, By, Ex, Ey) - (Sw256 * 55) / 100;
        sharky_i64 D3 = SharkySegmentSdf256 (Px256, Py256, Ex, Ey, Fx, Fy) - (Sw256 * 55) / 100;
        Dist = D1;
        if (D2 < Dist) { Dist = D2; }
        if (D3 < Dist) { Dist = D3; }
      } else if (Icon == SharkyIconDefault) {
        /* Crisp Check-Badge / Default Swap Arrows (2 opposite horizontal arrows) */
        sharky_i64 TopY = Cy256 - (R256 * 34) / 100;
        sharky_i64 BotY = Cy256 + (R256 * 34) / 100;
        sharky_i64 Lx   = Cx256 - (R256 * 64) / 100;
        sharky_i64 Rx   = Cx256 + (R256 * 64) / 100;
        sharky_i64 Head = (R256 * 28) / 100;
        sharky_i64 D1 = SharkySegmentSdf256 (Px256, Py256, Lx, TopY, Rx, TopY) - (Sw256 / 2);
        sharky_i64 D2 = SharkySegmentSdf256 (Px256, Py256, Rx - Head, TopY - Head, Rx, TopY) - (Sw256 / 2);
        sharky_i64 D3 = SharkySegmentSdf256 (Px256, Py256, Rx - Head, TopY + Head, Rx, TopY) - (Sw256 / 2);
        sharky_i64 D4 = SharkySegmentSdf256 (Px256, Py256, Rx, BotY, Lx, BotY) - (Sw256 / 2);
        sharky_i64 D5 = SharkySegmentSdf256 (Px256, Py256, Lx + Head, BotY - Head, Lx, BotY) - (Sw256 / 2);
        sharky_i64 D6 = SharkySegmentSdf256 (Px256, Py256, Lx + Head, BotY + Head, Lx, BotY) - (Sw256 / 2);
        Dist = D1;
        if (D2 < Dist) { Dist = D2; }
        if (D3 < Dist) { Dist = D3; }
        if (D4 < Dist) { Dist = D4; }
        if (D5 < Dist) { Dist = D5; }
        if (D6 < Dist) { Dist = D6; }
      } else {
        /* Linux / Generic Terminal ">_" emblem */
        sharky_i64 D1 = SharkySegmentSdf256 (Px256, Py256, Cx256 - (R256 * 62) / 100, Cy256 - (R256 * 46) / 100,
                                             Cx256 - (R256 * 6) / 100, Cy256) - (Sw256 * 58) / 100;
        sharky_i64 D2 = SharkySegmentSdf256 (Px256, Py256, Cx256 - (R256 * 62) / 100, Cy256 + (R256 * 46) / 100,
                                             Cx256 - (R256 * 6) / 100, Cy256) - (Sw256 * 58) / 100;
        sharky_i64 D3 = SharkySegmentSdf256 (Px256, Py256, Cx256 + (R256 * 6) / 100, Cy256 + (R256 * 46) / 100,
                                             Cx256 + (R256 * 68) / 100, Cy256 + (R256 * 46) / 100) - (Sw256 * 58) / 100;
        Dist = D1;
        if (D2 < Dist) { Dist = D2; }
        if (D3 < Dist) { Dist = D3; }
      }

      sharky_i32 Cov = SharkyClampCov255 (Dist);
      if (Cov > 0) {
        Row[Px] = SharkyBlendRgb (Fb->Format, Row[Px], MainCol, (sharky_u32)Cov);
      }
    }
  }
}

/* ---------- Brand Avatar (RGB565 + Analytical Circular SDF) & Snow Atmosphere ---------- */

static inline sharky_u32
SharkyUnpackRgb565 (sharky_u16 P)
{
  sharky_u32 R = (sharky_u32)((P >> 11) & 0x1Fu);
  sharky_u32 G = (sharky_u32)((P >> 5)  & 0x3Fu);
  sharky_u32 B = (sharky_u32)(P         & 0x1Fu);
  R = (R << 3) | (R >> 2);
  G = (G << 2) | (G >> 4);
  B = (B << 3) | (B >> 2);
  return (R << 16) | (G << 8) | B;
}

static inline void
SharkyDrawBrandAvatar (
  const SHARKY_FB *Fb,
  sharky_i32       X,
  sharky_i32       Y,
  sharky_i32       Diam,
  sharky_u32       ScaleNum,
  sharky_u32       ScaleDen
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Diam < 16) {
    return;
  }
  sharky_i64 Cx256 = ((sharky_i64)X * 2 + (sharky_i64)Diam) << 7;
  sharky_i64 Cy256 = ((sharky_i64)Y * 2 + (sharky_i64)Diam) << 7;
  sharky_i64 Rad256 = (sharky_i64)Diam << 7;
  sharky_i64 RimW256 = SharkyScaleI32 (3 * 256, ScaleNum, ScaleDen);
  if (RimW256 < 384) { RimW256 = 384; }
  sharky_i64 HaloW256 = SharkyScaleI32 (7 * 256, ScaleNum, ScaleDen);
  sharky_i32 Pad = (sharky_i32)((HaloW256 >> 8) + 3);

  sharky_i32 X0 = X - Pad;
  sharky_i32 Y0 = Y - Pad;
  sharky_i32 X1 = X + Diam + Pad;
  sharky_i32 Y1 = Y + Diam + Pad;
  if (X0 < 0) { X0 = 0; }
  if (Y0 < 0) { Y0 = 0; }
  if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
  if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }

  const sharky_u32 SrcSz = SHARKY_BRAND_AVATAR_SIZE;
  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    sharky_i64 Dy = (((sharky_i64)Py << 8) + 128) - Cy256;
    sharky_u32 Sy = 0u;
    if (Py >= Y && Py < Y + Diam) {
      Sy = (sharky_u32)(((sharky_u64)(Py - Y) * SrcSz) / (sharky_u64)Diam);
      if (Sy >= SrcSz) { Sy = SrcSz - 1u; }
    }
    for (sharky_i32 Px = X0; Px < X1; Px++) {
      sharky_i64 Dx = (((sharky_i64)Px << 8) + 128) - Cx256;
      sharky_i64 Dist = (sharky_i64)SharkyISqrt64 ((sharky_u64)(Dx * Dx) + (sharky_u64)(Dy * Dy)) - Rad256;
      if (Dist > HaloW256 + 256) {
        continue;
      }
      sharky_u32 Col = Row[Px];
      /* Soft outer icy-slate halo ring */
      if (Dist > 0 && HaloW256 > 0) {
        sharky_i64 HaloCov = ((HaloW256 - Dist) * 72) / HaloW256;
        if (HaloCov > 0) {
          if (HaloCov > 72) { HaloCov = 72; }
          Col = SharkyBlendRgb (Fb->Format, Col, 0x6A84A8u, (sharky_u32)HaloCov);
        }
      }
      sharky_i32 OuterCov = SharkyClampCov255 (Dist);
      if (OuterCov > 0) {
        /* Crisp silver-ice border rim */
        Col = SharkyBlendRgb (Fb->Format, Col, 0xAEBFD8u, (sharky_u32)OuterCov);
        sharky_i32 InnerCov = SharkyClampCov255 (Dist + RimW256);
        if (InnerCov > 0 && Px >= X && Px < X + Diam && Py >= Y && Py < Y + Diam) {
          sharky_u32 Sx = (sharky_u32)(((sharky_u64)(Px - X) * SrcSz) / (sharky_u64)Diam);
          if (Sx >= SrcSz) { Sx = SrcSz - 1u; }
          sharky_u32 ImgHex = SharkyUnpackRgb565 (gSharkyBrandAvatar[Sy * SrcSz + Sx]);
          Col = SharkyBlendRgb (Fb->Format, Col, ImgHex, (sharky_u32)InnerCov);
        }
      }
      Row[Px] = Col;
    }
  }
}

/* Subtle winter snow-mote ambient accents echoing the creator avatar (strictly in empty upper margins). */
static inline void
SharkyDrawSnowAtmosphere (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || L == NULL || Fb->Width < 640u || Fb->Height < 480u) {
    return;
  }
  /* Normalized (X‰, Y‰, RadiusPx@ref, Alpha255) strictly in upper-left & upper-right sky corners */
  static const sharky_u16 kMotes[18][4] = {
    {  58u,  68u, 4u, 72u }, { 112u, 134u, 3u, 52u }, { 174u,  86u, 2u, 44u },
    { 238u, 152u, 3u, 60u }, {  84u, 212u, 2u, 38u }, { 154u, 246u, 4u, 56u },
    { 294u,  94u, 2u, 42u }, { 346u, 178u, 3u, 46u }, {  42u, 298u, 3u, 42u },
    { 942u,  74u, 4u, 70u }, { 886u, 138u, 3u, 54u }, { 824u,  84u, 2u, 44u },
    { 762u, 156u, 3u, 58u }, { 916u, 218u, 2u, 38u }, { 848u, 254u, 4u, 56u },
    { 708u,  98u, 2u, 40u }, { 656u, 184u, 3u, 46u }, { 958u, 306u, 3u, 42u },
  };
  for (sharky_u32 m = 0u; m < 18u; m++) {
    sharky_i32 Cx = (sharky_i32)(((sharky_u64)Fb->Width  * kMotes[m][0]) / 1000u);
    sharky_i32 Cy = (sharky_i32)(((sharky_u64)Fb->Height * kMotes[m][1]) / 1000u);
    sharky_i32 R  = SharkyScaleI32 ((sharky_i32)kMotes[m][2], L->ScaleNum, L->ScaleDen);
    if (R < 1) { R = 1; }
    /* Guarantee zero overlap with CardsBounds, StatusBounds, AvatarRect, TitleRect, or HwPillRect */
    sharky_i32 Margin = R + 6;
    if (Cy + Margin >= L->CardsBounds.Y && Cx + Margin >= L->CardsBounds.X &&
        Cx - Margin <= L->CardsBounds.X + L->CardsBounds.W) {
      continue;
    }
    if (Cx + Margin >= L->AvatarRect.X - 16 && Cx - Margin <= L->AvatarRect.X + L->AvatarRect.W + 16 &&
        Cy + Margin >= L->AvatarRect.Y - 16 && Cy - Margin <= L->HwPillRect.Y + L->HwPillRect.H + 16) {
      continue;
    }
    sharky_i64 Cx256 = ((sharky_i64)Cx << 8) + 128;
    sharky_i64 Cy256 = ((sharky_i64)Cy << 8) + 128;
    sharky_i64 R256  = (sharky_i64)R << 8;
    sharky_u32 Alpha = kMotes[m][3];
    for (sharky_i32 Py = Cy - R - 2; Py <= Cy + R + 2; Py++) {
      if (Py < 0 || Py >= (sharky_i32)Fb->Height) { continue; }
      sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
      sharky_i64 Dy = (((sharky_i64)Py << 8) + 128) - Cy256;
      for (sharky_i32 Px = Cx - R - 2; Px <= Cx + R + 2; Px++) {
        if (Px < 0 || Px >= (sharky_i32)Fb->Width) { continue; }
        sharky_i64 Dx = (((sharky_i64)Px << 8) + 128) - Cx256;
        sharky_i64 Dist = (sharky_i64)SharkyISqrt64 ((sharky_u64)(Dx * Dx) + (sharky_u64)(Dy * Dy)) - R256;
        sharky_i32 Cov = SharkyClampCov255 (Dist);
        if (Cov > 0) {
          sharky_u32 EffA = ((sharky_u32)Cov * Alpha + 127u) / 255u;
          Row[Px] = SharkyBlendRgb (Fb->Format, Row[Px], 0xD8E4F8u, EffA);
        }
      }
    }
  }
}

/* ---------- Layout Computation ---------- */

static inline void
SharkyInitMenuSpec (SHARKY_MENU_SPEC *Spec, sharky_u32 LangEn)
{
  if (Spec == NULL) { return; }
  Spec->LangEn = LangEn ? 1u : 0u;
  Spec->ItemCount = 0u;
  if (Spec->LangEn) {
    SharkyCopyUtf8 (Spec->Title, sizeof (Spec->Title), "幻梦OuO · Boot Manager");
    SharkyCopyUtf8 (Spec->HwInfo, sizeof (Spec->HwInfo), "Xiaomi Pad 6S Pro  ·  SM8550");
    SharkyCopyUtf8 (Spec->FooterHint, sizeof (Spec->FooterHint),
      "Vol / Arrows Navigate   ·   Power / Enter Boot   ·   1-2 Quick Select   ·   D Set Default");
  } else {
    SharkyCopyUtf8 (Spec->Title, sizeof (Spec->Title), "幻梦OuO · 系统启动引导");
    SharkyCopyUtf8 (Spec->HwInfo, sizeof (Spec->HwInfo), "小米平板 6S Pro  ·  SM8550");
    SharkyCopyUtf8 (Spec->FooterHint, sizeof (Spec->FooterHint),
      "音量键 / 方向键 切换   ·   电源键 / 回车 确认   ·   1-2 直选   ·   D 设为默认");
  }
  for (sharky_u32 i = 0u; i < SHARKY_MENU_MAX_ITEMS; i++) {
    Spec->Items[i].Label[0] = '\0';
    Spec->Items[i].Subtitle[0] = '\0';
    Spec->Items[i].Icon = SharkyIconGeneric;
    Spec->Items[i].Role = SharkyRolePrimary;
    Spec->Items[i].AccentHex = 0u;
    Spec->Items[i].Shortcut = 0u;
  }
}

static inline void
SharkyRectUnion (SHARKY_RECT *Acc, const SHARKY_RECT *Add)
{
  if (Add->W <= 0 || Add->H <= 0) { return; }
  if (Acc->W <= 0 || Acc->H <= 0) {
    *Acc = *Add;
    return;
  }
  sharky_i32 X0 = (Acc->X < Add->X) ? Acc->X : Add->X;
  sharky_i32 Y0 = (Acc->Y < Add->Y) ? Acc->Y : Add->Y;
  sharky_i32 X1 = ((Acc->X + Acc->W) > (Add->X + Add->W)) ? (Acc->X + Acc->W) : (Add->X + Add->W);
  sharky_i32 Y1 = ((Acc->Y + Acc->H) > (Add->Y + Add->H)) ? (Acc->Y + Acc->H) : (Add->Y + Add->H);
  Acc->X = X0;
  Acc->Y = Y0;
  Acc->W = X1 - X0;
  Acc->H = Y1 - Y0;
}

static inline void
SharkyComputeLayoutRich (
  sharky_u32              Width,
  sharky_u32              Height,
  const SHARKY_MENU_SPEC *Spec,
  SHARKY_MENU_LAYOUT     *Out
  )
{
  sharky_u32 ItemCount = (Spec != NULL) ? Spec->ItemCount : 0u;
  if (ItemCount == 0u) { ItemCount = 1u; }
  if (ItemCount > SHARKY_MENU_MAX_ITEMS) { ItemCount = SHARKY_MENU_MAX_ITEMS; }

  Out->ItemCount = ItemCount;
  Out->LangEn = (Spec != NULL) ? Spec->LangEn : 0u;
  if (Spec != NULL) {
    Out->Spec = *Spec;
    Out->Spec.ItemCount = ItemCount;
  } else {
    SharkyInitMenuSpec (&Out->Spec, 0u);
    Out->Spec.ItemCount = ItemCount;
  }

  sharky_u32 PrimaryCount = 0u;
  sharky_u32 UtilityCount = 0u;
  for (sharky_u32 i = 0u; i < SHARKY_MENU_MAX_ITEMS; i++) {
    Out->CardRect[i].X = 0; Out->CardRect[i].Y = 0;
    Out->CardRect[i].W = 0; Out->CardRect[i].H = 0;
    if (i < ItemCount) {
      if (Out->Spec.Items[i].Role == SharkyRoleUtility) {
        UtilityCount++;
      } else {
        PrimaryCount++;
      }
    }
  }
  Out->PrimaryCount = PrimaryCount;
  Out->UtilityCount = UtilityCount;

  /* Hero side-by-side layout when landscape & 2..3 primary OS cards */
  sharky_u32 HeroMode = (Width >= Height && PrimaryCount >= 2u && PrimaryCount <= 3u) ? 1u : 0u;
  Out->HeroMode = HeroMode;

  sharky_u32 MinDim = (Width < Height) ? Width : Height;
  sharky_u32 ScaleNum = MinDim;
  sharky_u32 ScaleDen = SHARKY_MENU_REF_HEIGHT;

  sharky_u32 RefStageW = 1632u;
  if (HeroMode && PrimaryCount == 3u) { RefStageW = 1740u; }
  else if (!HeroMode)                 { RefStageW = 1120u; }

  sharky_u32 RefHeroH = HeroMode ? ((PrimaryCount == 2u) ? 580u : 540u)
                                 : ((PrimaryCount >= 5u) ? 136u : ((PrimaryCount >= 4u) ? 152u : 172u));
  sharky_u32 RefStackGap = (PrimaryCount >= 5u) ? 22u : 28u;
  sharky_u32 RefPrimaryTotalH = HeroMode ? RefHeroH
                                         : (PrimaryCount > 0u ? (PrimaryCount * RefHeroH + (PrimaryCount - 1u) * RefStackGap) : 0u);
  sharky_u32 RefUtilH   = (UtilityCount > 0u) ? 92u : 0u;
  sharky_u32 RefUtilGap = (UtilityCount > 0u) ? 60u : 0u;

  /* Reference vertical composition (Avatar + Title + HwPill + Hero Cards + Util + Status + Footer) */
  sharky_u32 RefAvatarSz = 160u;
  sharky_u32 RefHeaderH  = RefAvatarSz + 34u + 74u + 28u + 60u; /* Avatar + Title + HwPill */
  sharky_u32 RefStatusH  = 72u;
  sharky_u32 RefFooterH  = 112u;
  sharky_u32 RefTotalH   = RefHeaderH + 68u + RefPrimaryTotalH + RefUtilGap + RefUtilH + 54u + RefStatusH + 58u + RefFooterH;

  if (Width > 0u && RefStageW > 0u) {
    sharky_u64 MaxScaleH = ((sharky_u64)Width * 88u * ScaleDen) / (100u * (sharky_u64)RefStageW);
    if (MaxScaleH < (sharky_u64)ScaleNum) { ScaleNum = (sharky_u32)MaxScaleH; }
  }
  if (Height > 0u && RefTotalH > 0u) {
    sharky_u64 MaxScaleV = ((sharky_u64)Height * 88u * ScaleDen) / (100u * (sharky_u64)RefTotalH);
    if (MaxScaleV < (sharky_u64)ScaleNum) { ScaleNum = (sharky_u32)MaxScaleV; }
  }
  if (ScaleNum < 256u) { ScaleNum = 256u; }

  Out->ScaleNum = ScaleNum;
  Out->ScaleDen = ScaleDen;

  sharky_i32 AvatarSz   = SharkyScaleI32 ((sharky_i32)RefAvatarSz, ScaleNum, ScaleDen);
  sharky_i32 AvatarGap  = SharkyScaleI32 (34, ScaleNum, ScaleDen);
  sharky_i32 TitleH     = SharkyScaleI32 (74, ScaleNum, ScaleDen);
  sharky_i32 HwPillH    = SharkyScaleI32 (60, ScaleNum, ScaleDen);
  sharky_i32 HwGap      = SharkyScaleI32 (28, ScaleNum, ScaleDen);
  sharky_i32 StageGap   = SharkyScaleI32 (68, ScaleNum, ScaleDen);
  sharky_i32 UtilGap    = (UtilityCount > 0u) ? SharkyScaleI32 (52, ScaleNum, ScaleDen) : 0;
  sharky_i32 UtilH      = (UtilityCount > 0u) ? SharkyScaleI32 (90, ScaleNum, ScaleDen) : 0;
  sharky_i32 StatusGap  = SharkyScaleI32 (54, ScaleNum, ScaleDen);
  sharky_i32 StatusH    = SharkyScaleI32 (68, ScaleNum, ScaleDen);
  sharky_i32 FooterGap  = SharkyScaleI32 (58, ScaleNum, ScaleDen);
  sharky_i32 FooterH    = SharkyScaleI32 (86, ScaleNum, ScaleDen);
  sharky_i32 PrimaryH   = SharkyScaleI32 ((sharky_i32)RefPrimaryTotalH, ScaleNum, ScaleDen);

  sharky_i32 ContentH = AvatarSz + AvatarGap + TitleH + HwGap + HwPillH + StageGap + PrimaryH + UtilGap + UtilH + StatusGap + StatusH + FooterGap + FooterH;
  sharky_i32 TopY = ((sharky_i32)Height - ContentH) / 2;
  if (TopY < SharkyScaleI32 (32, ScaleNum, ScaleDen)) {
    TopY = SharkyScaleI32 (32, ScaleNum, ScaleDen);
  }

  /* Brand Avatar rect */
  Out->AvatarRect.X = ((sharky_i32)Width - AvatarSz) / 2;
  Out->AvatarRect.Y = TopY;
  Out->AvatarRect.W = AvatarSz;
  Out->AvatarRect.H = AvatarSz;

  /* Header Title rect */
  sharky_i32 MaxTitleW = (sharky_i32)Width - SharkyScaleI32 (160, ScaleNum, ScaleDen);
  if (MaxTitleW < 64) { MaxTitleW = (sharky_i32)Width; }
  Out->TitleRect.X = ((sharky_i32)Width - MaxTitleW) / 2;
  Out->TitleRect.Y = Out->AvatarRect.Y + Out->AvatarRect.H + AvatarGap;
  Out->TitleRect.W = MaxTitleW;
  Out->TitleRect.H = TitleH;

  /* Hardware Info Pill rect */
  sharky_i32 HwTextW = SharkyMeasureUtf8ScaledPx (&gSharkyFontSm, Out->Spec.HwInfo, ScaleNum, ScaleDen);
  sharky_i32 HwPadX  = SharkyScaleI32 (84, ScaleNum, ScaleDen);
  sharky_i32 HwW     = HwTextW + HwPadX;
  sharky_i32 HwMaxW  = (sharky_i32)Width - SharkyScaleI32 (120, ScaleNum, ScaleDen);
  if (HwW > HwMaxW) { HwW = HwMaxW; }
  if (HwW < SharkyScaleI32 (260, ScaleNum, ScaleDen)) { HwW = SharkyScaleI32 (260, ScaleNum, ScaleDen); }
  Out->HwPillRect.X = ((sharky_i32)Width - HwW) / 2;
  Out->HwPillRect.Y = Out->TitleRect.Y + Out->TitleRect.H + HwGap;
  Out->HwPillRect.W = HwW;
  Out->HwPillRect.H = HwPillH;

  /* Primary OS Cards */
  sharky_i32 StageY = Out->HwPillRect.Y + Out->HwPillRect.H + StageGap;
  Out->CardsBounds.X = 0; Out->CardsBounds.Y = 0;
  Out->CardsBounds.W = 0; Out->CardsBounds.H = 0;

  if (HeroMode) {
    sharky_i32 CardW   = SharkyScaleI32 ((PrimaryCount == 2u) ? 780 : 548, ScaleNum, ScaleDen);
    sharky_i32 CardH   = PrimaryH;
    sharky_i32 CardGap = SharkyScaleI32 ((PrimaryCount == 2u) ? 72 : 48, ScaleNum, ScaleDen);
    sharky_i32 RowW    = (sharky_i32)PrimaryCount * CardW + (sharky_i32)(PrimaryCount - 1u) * CardGap;
    sharky_i32 StartX  = ((sharky_i32)Width - RowW) / 2;
    sharky_u32 PIdx    = 0u;
    for (sharky_u32 i = 0u; i < ItemCount; i++) {
      if (Out->Spec.Items[i].Role != SharkyRolePrimary) { continue; }
      Out->CardRect[i].X = StartX + (sharky_i32)PIdx * (CardW + CardGap);
      Out->CardRect[i].Y = StageY;
      Out->CardRect[i].W = CardW;
      Out->CardRect[i].H = CardH;
      PIdx++;
    }
  } else {
    sharky_i32 CardW   = SharkyScaleI32 (1080, ScaleNum, ScaleDen);
    sharky_i32 MaxCW   = (sharky_i32)Width - SharkyScaleI32 (120, ScaleNum, ScaleDen);
    if (CardW > MaxCW) { CardW = MaxCW; }
    sharky_i32 CardH   = SharkyScaleI32 ((sharky_i32)RefHeroH, ScaleNum, ScaleDen);
    sharky_i32 CardGap = SharkyScaleI32 ((sharky_i32)RefStackGap, ScaleNum, ScaleDen);
    sharky_i32 StartX  = ((sharky_i32)Width - CardW) / 2;
    sharky_u32 PIdx    = 0u;
    for (sharky_u32 i = 0u; i < ItemCount; i++) {
      if (Out->Spec.Items[i].Role != SharkyRolePrimary) { continue; }
      Out->CardRect[i].X = StartX;
      Out->CardRect[i].Y = StageY + (sharky_i32)PIdx * (CardH + CardGap);
      Out->CardRect[i].W = CardW;
      Out->CardRect[i].H = CardH;
      PIdx++;
    }
  }

  /* Utility Pill Row */
  sharky_i32 UtilY = StageY + PrimaryH + UtilGap;
  if (UtilityCount > 0u) {
    sharky_i32 PillGap = SharkyScaleI32 (32, ScaleNum, ScaleDen);
    sharky_i32 PillW   = SharkyScaleI32 (380, ScaleNum, ScaleDen);
    sharky_i32 MaxRowW = (sharky_i32)Width - SharkyScaleI32 (120, ScaleNum, ScaleDen);
    sharky_i32 MaxEach = (MaxRowW - (sharky_i32)(UtilityCount - 1u) * PillGap) / (sharky_i32)UtilityCount;
    if (PillW > MaxEach) { PillW = MaxEach; }
    if (PillW < 100) { PillW = 100; }
    sharky_i32 RowW   = (sharky_i32)UtilityCount * PillW + (sharky_i32)(UtilityCount - 1u) * PillGap;
    sharky_i32 StartX = ((sharky_i32)Width - RowW) / 2;
    sharky_u32 UIdx   = 0u;
    for (sharky_u32 i = 0u; i < ItemCount; i++) {
      if (Out->Spec.Items[i].Role != SharkyRoleUtility) { continue; }
      Out->CardRect[i].X = StartX + (sharky_i32)UIdx * (PillW + PillGap);
      Out->CardRect[i].Y = UtilY;
      Out->CardRect[i].W = PillW;
      Out->CardRect[i].H = UtilH;
      UIdx++;
    }
  }

  /* Compute CardsBounds covering all cards + pills with 4px AA safety margin */
  for (sharky_u32 i = 0u; i < ItemCount; i++) {
    SHARKY_RECT Padded = {
      Out->CardRect[i].X - 4, Out->CardRect[i].Y - 4,
      Out->CardRect[i].W + 8, Out->CardRect[i].H + 8
    };
    SharkyRectUnion (&Out->CardsBounds, &Padded);
  }

  /* Status / Countdown Strip */
  sharky_i32 StatusY = UtilY + UtilH + StatusGap;
  sharky_i32 StatusW = (sharky_i32)Width - SharkyScaleI32 (120, ScaleNum, ScaleDen);
  Out->StatusBounds.X = ((sharky_i32)Width - StatusW) / 2;
  Out->StatusBounds.Y = StatusY;
  Out->StatusBounds.W = StatusW;
  Out->StatusBounds.H = StatusH;

  /* Footer Divider + Keycap Legend */
  sharky_i32 DivW = SharkyScaleI32 ((sharky_i32)RefStageW, ScaleNum, ScaleDen);
  if (DivW > (sharky_i32)Width - 64) { DivW = (sharky_i32)Width - 64; }
  Out->DividerRect.X = ((sharky_i32)Width - DivW) / 2;
  Out->DividerRect.Y = StatusY + StatusH + FooterGap;
  Out->DividerRect.W = DivW;
  Out->DividerRect.H = SharkyScaleI32 (2, ScaleNum, ScaleDen);
  if (Out->DividerRect.H < 1) { Out->DividerRect.H = 1; }
  Out->FooterCenterY = Out->DividerRect.Y + SharkyScaleI32 (56, ScaleNum, ScaleDen);

  Out->CardRadius256     = SharkyScaleI32 (32 * 256, ScaleNum, ScaleDen);
  Out->PillRadius256     = SharkyScaleI32 (24 * 256, ScaleNum, ScaleDen);
  Out->BorderWidth256    = SharkyScaleI32 (2 * 256,  ScaleNum, ScaleDen);
  Out->BorderSelWidth256 = SharkyScaleI32 (3 * 256,  ScaleNum, ScaleDen);
  if (Out->BorderWidth256 < 320)    { Out->BorderWidth256 = 320; }
  if (Out->BorderSelWidth256 < 512) { Out->BorderSelWidth256 = 512; }

  Out->HairlineHeight = SharkyScaleI32 (8, ScaleNum, ScaleDen);
  if (Out->HairlineHeight < 4) { Out->HairlineHeight = 4; }
  Out->PillInsetX   = SharkyScaleI32 (36, ScaleNum, ScaleDen);
  Out->PillWidth    = SharkyScaleI32 (7,  ScaleNum, ScaleDen);
  Out->PillHeight   = SharkyScaleI32 (52, ScaleNum, ScaleDen);
  Out->TextInsetX   = SharkyScaleI32 (72, ScaleNum, ScaleDen);
  Out->TextRightPad = SharkyScaleI32 (44, ScaleNum, ScaleDen);
}

/* ---------- Card, Utility Pill, Progress Bar, and Status Drawing ---------- */

static inline void
SharkyGetCountdownTrackRect (
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Index,
  SHARKY_RECT              *OutTrack
  )
{
  const SHARKY_RECT *R = &L->CardRect[Index];
  sharky_i32 InsetX = L->HeroMode ? SharkyScaleI32 (64, L->ScaleNum, L->ScaleDen)
                                  : SharkyScaleI32 (48, L->ScaleNum, L->ScaleDen);
  sharky_i32 GapBot = L->HeroMode ? SharkyScaleI32 (34, L->ScaleNum, L->ScaleDen)
                                  : SharkyScaleI32 (12, L->ScaleNum, L->ScaleDen);
  if (GapBot < 6) { GapBot = 6; }
  OutTrack->X = R->X + InsetX;
  OutTrack->W = R->W - 2 * InsetX;
  if (OutTrack->W < 0) { OutTrack->W = 0; }
  OutTrack->H = L->HairlineHeight;
  OutTrack->Y = R->Y + R->H - GapBot - OutTrack->H;
}

static inline void
SharkyDrawCountdownBar (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Index,
  sharky_u32                IsSelected,
  sharky_u32                ProgressPermille,
  sharky_u32                AccentHex
  )
{
  SHARKY_RECT Tr;
  SharkyGetCountdownTrackRect (L, Index, &Tr);
  if (Tr.W <= 0 || Tr.H <= 0) { return; }

  /* Clear track band cleanly to card fill color first (guarantees pixel-exact dirty updates) */
  sharky_u32 BgHex = IsSelected ? SHARKY_COL_CARD_SEL_BG : SHARKY_COL_CARD_UNS_BG;
  SharkyFillRectSolid (Fb, Tr.X - 2, Tr.Y - 2, Tr.W + 4, Tr.H + 4, BgHex);

  if (!IsSelected || ProgressPermille == 0u) {
    return;
  }
  if (ProgressPermille > 1000u) { ProgressPermille = 1000u; }
  sharky_i32 Rad256 = (Tr.H << 7);
  /* Subtle recessed track */
  SharkyDrawRoundedBox (Fb, Tr.X, Tr.Y, Tr.W, Tr.H, Rad256, 0, SHARKY_COL_TRACK_BG, 0, 0u);
  sharky_i32 FillW = (sharky_i32)(((sharky_i64)Tr.W * (sharky_i64)ProgressPermille + 500) / 1000);
  if (FillW >= Tr.H) {
    SharkyDrawRoundedBox (Fb, Tr.X, Tr.Y, FillW, Tr.H, Rad256, 0, AccentHex, 0, 0u);
  }
}

static inline void
SharkyDrawPrimaryCard (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Index,
  sharky_u32                IsSelected,
  sharky_u32                IsDefault,
  sharky_u32                ProgressPermille
  )
{
  const SHARKY_RECT            *R = &L->CardRect[Index];
  const SHARKY_MENU_ENTRY_DESC *E = &L->Spec.Items[Index];
  sharky_u32 AccentHex = (E->AccentHex != 0u) ? E->AccentHex : SharkyDefaultAccentForIcon (E->Icon);

  sharky_u32 BgHex  = IsSelected ? SHARKY_COL_CARD_SEL_BG : SHARKY_COL_CARD_UNS_BG;
  sharky_u32 BdHex  = IsSelected ? AccentHex : SHARKY_COL_CARD_UNS_BD;
  sharky_i32 BdW256 = IsSelected ? L->BorderSelWidth256 : L->BorderWidth256;
  sharky_u32 TxHex  = IsSelected ? SHARKY_COL_CARD_SEL_TX : SHARKY_COL_CARD_UNS_TX;
  sharky_u32 SubHex = IsSelected ? SHARKY_COL_CARD_SEL_SUB : SHARKY_COL_CARD_UNS_SUB;

  /* Clear card outer halo to canvas so AA edges remain exact on re-render */
  SharkyFillRectSolid (Fb, R->X - 3, R->Y - 3, R->W + 6, R->H + 6, SHARKY_COL_CANVAS);
  SharkyDrawRoundedBox (Fb, R->X, R->Y, R->W, R->H, L->CardRadius256, BdW256, BgHex, BdHex, 1u);

  if (L->HeroMode) {
    /* 1. Top center luminous accent indicator capsule when selected */
    if (IsSelected) {
      sharky_i32 BarW = SharkyScaleI32 (116, L->ScaleNum, L->ScaleDen);
      sharky_i32 BarH = SharkyScaleI32 (6, L->ScaleNum, L->ScaleDen);
      if (BarH < 3) { BarH = 3; }
      sharky_i32 BarX = R->X + (R->W - BarW) / 2;
      sharky_i32 BarY = R->Y + SharkyScaleI32 (18, L->ScaleNum, L->ScaleDen);
      SharkyDrawRoundedBox (Fb, BarX, BarY, BarW, BarH, BarH << 7, 0, AccentHex, 0, 0u);
    }

    /* 2. Top-left shortcut keycap badge ([1] / [2]) */
    sharky_i32 PadEdge = SharkyScaleI32 (30, L->ScaleNum, L->ScaleDen);
    if (E->Shortcut >= '1' && E->Shortcut <= '9') {
      sharky_i32 KeySz = SharkyScaleI32 (46, L->ScaleNum, L->ScaleDen);
      sharky_i32 KeyX  = R->X + PadEdge;
      sharky_i32 KeyY  = R->Y + PadEdge;
      sharky_u32 KeyBg = IsSelected ? SharkyMixHex (BgHex, AccentHex, 42u) : 0x161C28u;
      sharky_u32 KeyBd = IsSelected ? SharkyMixHex (BgHex, AccentHex, 120u) : 0x263044u;
      sharky_u32 KeyTx = IsSelected ? 0xE8F0FCu : 0x6F7E96u;
      SharkyDrawRoundedBox (Fb, KeyX, KeyY, KeySz, KeySz, SharkyScaleI32 (12 * 256, L->ScaleNum, L->ScaleDen),
                            L->BorderWidth256, KeyBg, KeyBd, 1u);
      char KeyStr[2] = { (char)E->Shortcut, '\0' };
      SharkyDrawUtf8Text (Fb, &gSharkyFontSm, KeyStr, KeyX, KeyY + KeySz / 2, KeySz, 1u, L->ScaleNum, L->ScaleDen, KeyTx);
    }

    /* 3. Top-right Default badge pill ("默认" / "DEFAULT") */
    if (IsDefault) {
      const char *DefText = L->LangEn ? "DEFAULT" : "默认";
      sharky_i32 DefH   = SharkyScaleI32 (48, L->ScaleNum, L->ScaleDen);
      sharky_i32 DefTxW = SharkyMeasureUtf8ScaledPx (&gSharkyFontSm, DefText, L->ScaleNum, L->ScaleDen);
      sharky_i32 DefW   = DefTxW + SharkyScaleI32 (48, L->ScaleNum, L->ScaleDen);
      sharky_i32 DefX   = R->X + R->W - PadEdge - DefW;
      sharky_i32 DefY   = R->Y + PadEdge;
      sharky_u32 DefBg  = SharkyMixHex (BgHex, AccentHex, IsSelected ? 54u : 34u);
      sharky_u32 DefBd  = SharkyMixHex (BgHex, AccentHex, IsSelected ? 155u : 95u);
      sharky_u32 DefTx  = SharkyMixHex (0xFFFFFFu, AccentHex, IsSelected ? 95u : 135u);
      SharkyDrawRoundedBox (Fb, DefX, DefY, DefW, DefH, DefH << 7, L->BorderWidth256, DefBg, DefBd, 1u);
      SharkyDrawUtf8Text (Fb, &gSharkyFontSm, DefText, DefX, DefY + DefH / 2, DefW, 1u, L->ScaleNum, L->ScaleDen, DefTx);
    }

    /* 4. Center Icon Tile + Vector SDF OS Emblem */
    sharky_i32 TileSz  = SharkyScaleI32 (156, L->ScaleNum, L->ScaleDen);
    sharky_i32 TileX   = R->X + (R->W - TileSz) / 2;
    sharky_i32 TileY   = R->Y + SharkyScaleI32 (116, L->ScaleNum, L->ScaleDen);
    sharky_u32 TileBg  = IsSelected ? SharkyMixHex (BgHex, AccentHex, 36u) : 0x151B27u;
    sharky_u32 TileBd  = IsSelected ? SharkyMixHex (BgHex, AccentHex, 92u) : 0x222A3Bu;
    SharkyDrawRoundedBox (Fb, TileX, TileY, TileSz, TileSz, SharkyScaleI32 (38 * 256, L->ScaleNum, L->ScaleDen),
                          L->BorderWidth256, TileBg, TileBd, 1u);
    sharky_i32 IconSz = SharkyScaleI32 (86, L->ScaleNum, L->ScaleDen);
    SharkyDrawVectorIcon (Fb, E->Icon, TileX + TileSz / 2, TileY + TileSz / 2, IconSz, AccentHex, IsSelected);

    /* 5. Centered OS Name (Large 64px Semibold) */
    sharky_i32 TextPad = SharkyScaleI32 (48, L->ScaleNum, L->ScaleDen);
    sharky_i32 NameY   = R->Y + SharkyScaleI32 (348, L->ScaleNum, L->ScaleDen);
    SharkyDrawUtf8Text (Fb, &gSharkyFontLg, E->Label, R->X + TextPad, NameY, R->W - 2 * TextPad, 1u,
                        L->ScaleNum, L->ScaleDen, TxHex);

    /* 6. Centered Subtitle / Live Partition Size (Small 34px Medium) */
    if (E->Subtitle[0] != '\0') {
      sharky_i32 SubY = R->Y + SharkyScaleI32 (430, L->ScaleNum, L->ScaleDen);
      SharkyDrawUtf8Text (Fb, &gSharkyFontSm, E->Subtitle, R->X + TextPad, SubY, R->W - 2 * TextPad, 1u,
                          L->ScaleNum, L->ScaleDen, SubHex);
    }

    /* 7. Bottom Countdown Progress Bar */
    SharkyDrawCountdownBar (Fb, L, Index, IsSelected, ProgressPermille, AccentHex);
    return;
  }

  /* Compact horizontal stack card (portrait mode or 4..6 primary OSes) */
  sharky_i32 PadL   = SharkyScaleI32 (28, L->ScaleNum, L->ScaleDen);
  sharky_i32 TileSz = R->H - SharkyScaleI32 (44, L->ScaleNum, L->ScaleDen);
  if (TileSz > SharkyScaleI32 (96, L->ScaleNum, L->ScaleDen)) {
    TileSz = SharkyScaleI32 (96, L->ScaleNum, L->ScaleDen);
  }
  if (TileSz < 24) { TileSz = 24; }
  sharky_i32 TileX = R->X + PadL;
  sharky_i32 TileY = R->Y + (R->H - TileSz) / 2;
  sharky_u32 TileBg = IsSelected ? SharkyMixHex (BgHex, AccentHex, 38u) : 0x151B27u;
  SharkyDrawRoundedBox (Fb, TileX, TileY, TileSz, TileSz, (TileSz * 256 * 26) / 100, 0, TileBg, 0, 0u);
  SharkyDrawVectorIcon (Fb, E->Icon, TileX + TileSz / 2, TileY + TileSz / 2, (TileSz * 58) / 100, AccentHex, IsSelected);

  sharky_i32 RightReserve = SharkyScaleI32 (36, L->ScaleNum, L->ScaleDen);
  if (IsDefault) {
    const char *DefText = L->LangEn ? "DEFAULT" : "默认";
    sharky_i32 DefH   = SharkyScaleI32 (42, L->ScaleNum, L->ScaleDen);
    sharky_i32 DefTxW = SharkyMeasureUtf8ScaledPx (&gSharkyFontSm, DefText, L->ScaleNum, L->ScaleDen);
    sharky_i32 DefW   = DefTxW + SharkyScaleI32 (36, L->ScaleNum, L->ScaleDen);
    sharky_i32 DefX   = R->X + R->W - PadL - DefW;
    sharky_i32 DefY   = R->Y + (R->H - DefH) / 2;
    sharky_u32 DefBg  = SharkyMixHex (BgHex, AccentHex, IsSelected ? 54u : 34u);
    sharky_u32 DefBd  = SharkyMixHex (BgHex, AccentHex, IsSelected ? 155u : 95u);
    sharky_u32 DefTx  = SharkyMixHex (0xFFFFFFu, AccentHex, IsSelected ? 95u : 135u);
    SharkyDrawRoundedBox (Fb, DefX, DefY, DefW, DefH, DefH << 7, L->BorderWidth256, DefBg, DefBd, 1u);
    SharkyDrawUtf8Text (Fb, &gSharkyFontSm, DefText, DefX, DefY + DefH / 2, DefW, 1u, L->ScaleNum, L->ScaleDen, DefTx);
    RightReserve = DefW + PadL + SharkyScaleI32 (20, L->ScaleNum, L->ScaleDen);
  }

  sharky_i32 TxX    = TileX + TileSz + SharkyScaleI32 (28, L->ScaleNum, L->ScaleDen);
  sharky_i32 MaxTxW = (R->X + R->W - RightReserve) - TxX;
  if (E->Subtitle[0] != '\0') {
    sharky_i32 NameY = R->Y + (R->H * 36) / 100;
    sharky_i32 SubY  = R->Y + (R->H * 72) / 100;
    SharkyDrawUtf8Text (Fb, &gSharkyFontLg, E->Label, TxX, NameY, MaxTxW, 0u, (L->ScaleNum * 82u) / 100u, L->ScaleDen, TxHex);
    SharkyDrawUtf8Text (Fb, &gSharkyFontSm, E->Subtitle, TxX, SubY, MaxTxW, 0u, L->ScaleNum, L->ScaleDen, SubHex);
  } else {
    SharkyDrawUtf8Text (Fb, &gSharkyFontLg, E->Label, TxX, R->Y + R->H / 2, MaxTxW, 0u, (L->ScaleNum * 86u) / 100u, L->ScaleDen, TxHex);
  }
  SharkyDrawCountdownBar (Fb, L, Index, IsSelected, ProgressPermille, AccentHex);
}

static inline void
SharkyDrawUtilityPill (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Index,
  sharky_u32                IsSelected
  )
{
  const SHARKY_RECT            *R = &L->CardRect[Index];
  const SHARKY_MENU_ENTRY_DESC *E = &L->Spec.Items[Index];
  sharky_u32 AccentHex = (E->AccentHex != 0u) ? E->AccentHex : SharkyDefaultAccentForIcon (E->Icon);

  sharky_u32 BgHex  = IsSelected ? SharkyMixHex (SHARKY_COL_CARD_SEL_BG, AccentHex, 28u) : SHARKY_COL_CARD_UNS_BG;
  sharky_u32 BdHex  = IsSelected ? AccentHex : SHARKY_COL_CARD_UNS_BD;
  sharky_i32 BdW256 = IsSelected ? L->BorderSelWidth256 : L->BorderWidth256;
  sharky_u32 TxHex  = IsSelected ? SHARKY_COL_CARD_SEL_TX : SHARKY_COL_CARD_UNS_TX;

  SharkyFillRectSolid (Fb, R->X - 3, R->Y - 3, R->W + 6, R->H + 6, SHARKY_COL_CANVAS);
  SharkyDrawRoundedBox (Fb, R->X, R->Y, R->W, R->H, L->PillRadius256, BdW256, BgHex, BdHex, 1u);

  sharky_i32 IconSz = SharkyScaleI32 (34, L->ScaleNum, L->ScaleDen);
  sharky_i32 Gap    = SharkyScaleI32 (18, L->ScaleNum, L->ScaleDen);
  sharky_i32 TextW  = SharkyMeasureUtf8ScaledPx (&gSharkyFontSm, E->Label, L->ScaleNum, L->ScaleDen);
  sharky_i32 MaxW   = R->W - SharkyScaleI32 (40, L->ScaleNum, L->ScaleDen);
  if (TextW > MaxW - IconSz - Gap) { TextW = MaxW - IconSz - Gap; }
  if (TextW < 16) { TextW = 16; }

  sharky_i32 GroupW = IconSz + Gap + TextW;
  sharky_i32 StartX = R->X + (R->W - GroupW) / 2;
  sharky_i32 MidY   = R->Y + R->H / 2;
  SharkyDrawVectorIcon (Fb, E->Icon, StartX + IconSz / 2, MidY, IconSz, AccentHex, IsSelected);
  SharkyDrawUtf8Text (Fb, &gSharkyFontSm, E->Label, StartX + IconSz + Gap, MidY, TextW + 8, 0u,
                      L->ScaleNum, L->ScaleDen, TxHex);
}

static inline void
SharkyDrawStatusStrip (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  const char               *StatusText,
  sharky_u32                StatusColorHex
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || L == NULL) { return; }
  const SHARKY_RECT *S = &L->StatusBounds;
  SharkyFillRectSolid (Fb, S->X, S->Y, S->W, S->H, SHARKY_COL_CANVAS);
  if (StatusText != NULL && StatusText[0] != '\0') {
    sharky_u32 Col = (StatusColorHex != 0u) ? StatusColorHex : SHARKY_COL_STATUS_TX;
    SharkyDrawUtf8Text (Fb, &gSharkyFontSm, StatusText, S->X, S->Y + S->H / 2, S->W, 1u,
                        L->ScaleNum, L->ScaleDen, Col);
  }
}

/* ---------- Public Render & Dirty-Rect API ---------- */

static inline void
SharkyMenuClearFramebuffer (const SHARKY_FB *Fb)
{
  if (Fb == NULL || Fb->Pixels == NULL || Fb->Height == 0u || Fb->Stride == 0u) {
    return;
  }
  sharky_usize TotalPixels = (sharky_usize)Fb->Height * (sharky_usize)Fb->Stride;
  for (sharky_usize i = 0u; i < TotalPixels; i++) {
    Fb->Pixels[i] = 0x00000000u;
  }
}

/* Redraw interactive OS cards + utility pills + optional status strip. */
static inline void
SharkyMenuRenderInteractive (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Selected,
  sharky_u32                DefaultIndex,
  sharky_u32                ProgressPermille,
  const char               *StatusText,
  sharky_u32                StatusColorHex,
  SHARKY_RECT              *OutDirtyRect
  )
{
  if (OutDirtyRect != NULL) {
    OutDirtyRect->X = 0; OutDirtyRect->Y = 0; OutDirtyRect->W = 0; OutDirtyRect->H = 0;
  }
  if (Fb == NULL || Fb->Pixels == NULL || L == NULL) { return; }
  sharky_u32 Count = L->ItemCount;
  if (Count == 0u || Count > SHARKY_MENU_MAX_ITEMS) { Count = SHARKY_MENU_ITEM_COUNT; }
  if (Selected >= Count) { Selected = 0u; }

  for (sharky_u32 i = 0u; i < Count; i++) {
    sharky_u32 IsSel = (i == Selected) ? 1u : 0u;
    sharky_u32 IsDef = (i == DefaultIndex) ? 1u : 0u;
    if (L->Spec.Items[i].Role == SharkyRoleUtility) {
      SharkyDrawUtilityPill (Fb, L, i, IsSel);
    } else {
      SharkyDrawPrimaryCard (Fb, L, i, IsSel, IsDef, IsSel ? ProgressPermille : 0u);
    }
  }
  SharkyDrawStatusStrip (Fb, L, StatusText, StatusColorHex);

  if (OutDirtyRect != NULL) {
    *OutDirtyRect = L->CardsBounds;
    SharkyRectUnion (OutDirtyRect, &L->StatusBounds);
  }
}

/* Zero-flicker 10Hz countdown bar update (never redraws icons/titles/other cards). */
static inline void
SharkyMenuUpdateHairline (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Selected,
  sharky_u32                ProgressPermille,
  SHARKY_RECT              *OutDirtyRect
  )
{
  if (OutDirtyRect != NULL) {
    OutDirtyRect->X = 0; OutDirtyRect->Y = 0; OutDirtyRect->W = 0; OutDirtyRect->H = 0;
  }
  if (Fb == NULL || Fb->Pixels == NULL || L == NULL) { return; }
  sharky_u32 Count = L->ItemCount;
  if (Count == 0u || Count > SHARKY_MENU_MAX_ITEMS) { return; }
  if (Selected >= Count) { Selected = 0u; }
  if (L->Spec.Items[Selected].Role == SharkyRoleUtility) { return; }

  const SHARKY_MENU_ENTRY_DESC *E = &L->Spec.Items[Selected];
  sharky_u32 AccentHex = (E->AccentHex != 0u) ? E->AccentHex : SharkyDefaultAccentForIcon (E->Icon);
  SharkyDrawCountdownBar (Fb, L, Selected, 1u, ProgressPermille, AccentHex);

  SHARKY_RECT Tr;
  SharkyGetCountdownTrackRect (L, Selected, &Tr);
  if (OutDirtyRect != NULL && Tr.W > 0 && Tr.H > 0) {
    OutDirtyRect->X = (Tr.X - 2 < 0) ? 0 : (Tr.X - 2);
    OutDirtyRect->Y = (Tr.Y - 2 < 0) ? 0 : (Tr.Y - 2);
    sharky_i32 X1 = Tr.X + Tr.W + 2;
    sharky_i32 Y1 = Tr.Y + Tr.H + 2;
    if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
    if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }
    OutDirtyRect->W = (X1 > OutDirtyRect->X) ? (X1 - OutDirtyRect->X) : 0;
    OutDirtyRect->H = (Y1 > OutDirtyRect->Y) ? (Y1 - OutDirtyRect->Y) : 0;
  }
}

/* Full-screen render of the upgraded Hero + Hardware Pill + Utility + Legend boot menu. */
static inline void
SharkyMenuRenderRich (
  const SHARKY_FB        *Fb,
  const SHARKY_MENU_SPEC *Spec,
  sharky_u32              Selected,
  sharky_u32              DefaultIndex,
  sharky_u32              ProgressPermille,
  const char             *StatusText,
  sharky_u32              StatusColorHex,
  SHARKY_MENU_LAYOUT     *OutLayout
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Fb->Width == 0u || Fb->Height == 0u || Fb->Stride < Fb->Width) {
    return;
  }
  SHARKY_MENU_LAYOUT Local;
  SHARKY_MENU_LAYOUT *L = (OutLayout != NULL) ? OutLayout : &Local;
  SharkyComputeLayoutRich (Fb->Width, Fb->Height, Spec, L);

  /* 1. Fill canvas with solid matte obsidian + subtle upper-corner winter snow motes */
  SharkyFillRectSolid (Fb, 0, 0, (sharky_i32)Fb->Width, (sharky_i32)Fb->Height, SHARKY_COL_CANVAS);
  SharkyDrawSnowAtmosphere (Fb, L);

  /* 2. Render framed circular creator IP avatar (幻梦OuO) */
  SharkyDrawBrandAvatar (Fb, L->AvatarRect.X, L->AvatarRect.Y, L->AvatarRect.W, L->ScaleNum, L->ScaleDen);

  /* 3. Render bilingual Semibold main title */
  SharkyDrawUtf8Text (Fb, &gSharkyFontLg, L->Spec.Title, L->TitleRect.X,
                      L->TitleRect.Y + L->TitleRect.H / 2, L->TitleRect.W, 1u,
                      L->ScaleNum, L->ScaleDen, SHARKY_COL_TITLE);

  /* 3. Render live hardware telemetry pill (RAM + Storage + SoC) */
  if (L->Spec.HwInfo[0] != '\0') {
    SharkyDrawRoundedBox (Fb, L->HwPillRect.X, L->HwPillRect.Y, L->HwPillRect.W, L->HwPillRect.H,
                          L->HwPillRect.H << 7, L->BorderWidth256, SHARKY_COL_HW_BG, SHARKY_COL_HW_BD, 1u);
    SharkyDrawUtf8Text (Fb, &gSharkyFontSm, L->Spec.HwInfo, L->HwPillRect.X,
                        L->HwPillRect.Y + L->HwPillRect.H / 2, L->HwPillRect.W, 1u,
                        L->ScaleNum, L->ScaleDen, SHARKY_COL_HW_TX);
  }

  /* 4. Render interactive Hero OS cards, utility pills, and status/countdown strip */
  SharkyMenuRenderInteractive (Fb, L, Selected, DefaultIndex, ProgressPermille, StatusText, StatusColorHex, NULL);

  /* 5. Render bottom hairline divider & control legend */
  SharkyFillRectSolid (Fb, L->DividerRect.X, L->DividerRect.Y, L->DividerRect.W, L->DividerRect.H, SHARKY_COL_DIVIDER);
  if (L->Spec.FooterHint[0] != '\0') {
    SharkyDrawUtf8Text (Fb, &gSharkyFontSm, L->Spec.FooterHint, L->DividerRect.X, L->FooterCenterY,
                        L->DividerRect.W, 1u, L->ScaleNum, L->ScaleDen, SHARKY_COL_HINT_TX);
  }
}

/* ---------- Backward-Compatible Legacy Wrappers ---------- */

static inline SHARKY_ICON_KIND
SharkyInferIconFromLabel (const char *Lbl)
{
  if (Lbl == NULL) { return SharkyIconGeneric; }
  /* Case-insensitive quick prefix checks without external deps */
  char C0 = Lbl[0];
  if (C0 >= 'A' && C0 <= 'Z') { C0 = (char)(C0 + 32); }
  if (C0 == 'w') { return SharkyIconWindows; }
  if (C0 == 'h' || C0 == 'a') { return SharkyIconHyperOs; }
  if (C0 == 'f') { return SharkyIconFastboot; }
  if (C0 == 'p' || C0 == 's') { return SharkyIconPower; }
  return SharkyIconLinux;
}

static inline void
SharkyMenuRenderCards (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Selected,
  sharky_u32                ProgressPermille
  )
{
  SharkyMenuRenderInteractive (Fb, L, Selected, 0xFFFFFFFFu, ProgressPermille, NULL, 0u, NULL);
}

static inline void
SharkyMenuRenderDynamic (
  const SHARKY_FB    *Fb,
  sharky_u32          ItemCount,
  const char *const  *Labels,
  sharky_u32          Selected,
  sharky_u32          ProgressPermille,
  SHARKY_MENU_LAYOUT *OutLayout
  )
{
  SHARKY_MENU_SPEC Spec;
  SharkyInitMenuSpec (&Spec, 1u);
  if (ItemCount == 0u) { ItemCount = 1u; }
  if (ItemCount > SHARKY_MENU_MAX_ITEMS) { ItemCount = SHARKY_MENU_MAX_ITEMS; }
  Spec.ItemCount = ItemCount;
  for (sharky_u32 i = 0u; i < ItemCount; i++) {
    const char *Lbl = (Labels != NULL && Labels[i] != NULL) ? Labels[i] : "";
    SharkyCopyUtf8 (Spec.Items[i].Label, sizeof (Spec.Items[i].Label), Lbl);
    Spec.Items[i].Icon = SharkyInferIconFromLabel (Lbl);
    Spec.Items[i].Role = SharkyRolePrimary;
    Spec.Items[i].Shortcut = (i < 6u) ? (sharky_u8)('1' + i) : 0u;
  }
  SharkyMenuRenderRich (Fb, &Spec, Selected, 0xFFFFFFFFu, ProgressPermille, NULL, 0u, OutLayout);
}

static inline void
SharkyMenuRenderFull (
  const SHARKY_FB    *Fb,
  sharky_u32          Selected,
  sharky_u32          ProgressPermille,
  SHARKY_MENU_LAYOUT *OutLayout
  )
{
  static const char *const DefaultLabels[2] = { "Windows 11", "HyperOS" };
  SharkyMenuRenderDynamic (Fb, 2u, DefaultLabels, Selected, ProgressPermille, OutLayout);
}

#endif /* SHARKY_BOOT_MENU_H */
