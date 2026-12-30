#pragma once
/* Local opt-in DEBUG serialization only; no stage, timer or guard writes.
 * Recognize the exact existing five-word semantic prefixes. Never convert an
 * arbitrary later-stage payload into a valid phase. The private copy replaces
 * only serialized data words; original commit/nonce/stage log is untouched. */
static inline unsigned PbamLateTimingPhase(const volatile unsigned w[8]) {
    if (w[0]!=0x41355331u || w[1]!=0x41355332u) return 0;
    if (w[5]==0x41354631u && !w[3] && !w[4]) {
        if (!w[2]) return 8; /* SEC MMU enabled, before DXE core load */
        if (w[2]==0x41354431u) return 9; /* handoff DXE entry */
        return 0;
    }
    if (w[2]!=0x41354431u || w[3]!=0x41354432u) return 0;
    if (w[5]==0x41354750u && !w[4]) return 10; /* GOP installed */
    if (w[4]!=0x41354131u) return 0;
    if (w[5]==0x41355458u) return 11; /* upstream UI calls returned */
    if (w[5]==0x41354c32u) return 12; /* loader protocol registered */
    return 0;
}
