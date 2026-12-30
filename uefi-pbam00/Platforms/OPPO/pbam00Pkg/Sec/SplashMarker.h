// Debug only. Caller must establish an active, identity-mapped, nonsecure
// scanout and supply a bounded mapping. Never cast an SSPP IOVA to a pointer.
#ifndef PBAM_SPLASH_MARKER_H
#define PBAM_SPLASH_MARKER_H
// SSPP register offsets from PBAM00 mdss_mdp_hwio.h; format bpp from
// mdss_mdp_pipe_handoff(). Snapshot data, NOT a volatile MMIO struct.
typedef struct {
  UINT32 SrcSize, SrcXY, OutSize, OutXY, Addr, Stride, Format, OpMode, Secure;
} PBAM_SCANOUT;

// Offsets for a bounded SSPP register snapshot, NOT a mapping authorization.
// qcom,mdss-pipe-*-off are relative to mdss_io.base, not mdp_base.
STATIC UINT32 PbamDecodeSspp (CONST UINT32 *Words, UINT32 Count, PBAM_SCANOUT *S) {
  if (!Words || !S || Count <= 0x70 / 4) return 0;
  S->SrcSize = Words[0x00 / 4];
  S->SrcXY   = Words[0x08 / 4];
  S->OutSize = Words[0x0c / 4];
  S->OutXY   = Words[0x10 / 4];
  S->Addr    = Words[0x14 / 4];
  S->Stride  = Words[0x24 / 4];
  S->Format  = Words[0x30 / 4];
  S->OpMode  = Words[0x38 / 4];
  S->Secure  = Words[0x70 / 4];
  return 1;
}

STATIC UINT32 PbamSplashBytes (CONST PBAM_SCANOUT *S) {
  CONST UINT32 Size = (1520U << 16) | 720U;
  if (!S || S->SrcSize != Size || S->OutSize != Size || S->SrcXY || S->OutXY ||
      S->Secure || S->OpMode || (S->Format >> 30) || (S->Addr & 3U)) return 0;
  UINT32 Bpp = ((S->Format >> 9) & 3U) + 1U;
  if (Bpp < 3 || (S->Stride != 720U * Bpp && S->Stride != 736U * Bpp)) return 0;
  UINT32 Bytes = S->Stride * 1520U;
  if (S->Addr < 0x90001000U || S->Addr > 0x91400000U - Bytes) return 0;
  return Bytes;
}

// One to four white blocks on black. Use grayscale for either RGB/BGR order.
STATIC UINT32 PbamDrawStage (CONST PBAM_SCANOUT *S, volatile UINT8 *Pixels,
                             UINT32 Capacity, UINT32 Stage) {
  UINT32 Bytes = PbamSplashBytes (S);
  if (!Bytes || !Pixels || Capacity < Bytes || Stage < 1 || Stage > 4) return 0;
  UINT32 Bpp = ((S->Format >> 9) & 3U) + 1U;
  for (UINT32 Y = 96; Y < 160; ++Y) {
    for (UINT32 X = 168; X < 552; ++X) {
      UINT32 Index = X - 168;
      UINT8 Value = Index / 96 < Stage && Index % 96 < 80 ? 255 : 0;
      volatile UINT8 *P = Pixels + Y * S->Stride + X * Bpp;
      P[0] = Value; P[1] = Value; P[2] = Value;
      if (Bpp == 4) P[3] = 255;
    }
  }
  return Stage;
}
#endif
