/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit RAM experiment: omit three redundant early marker metadata rows.
 * Keep marker write intent/result, SMMU samples, guard/error/handoff and loader
 * outcomes. Filtering still runs only after full existing-slot validation.
 */
#pragma once
#define PhoneJournalRecordSelected PhoneBaseJournalRecordSelected
#include "PhoneJournalBudget.h"
#undef PhoneJournalRecordSelected
static inline int PhoneJournalRecordSelected(const volatile unsigned char *trace) {
 if(!PhoneBaseJournalRecordSelected(trace))return 0;
 unsigned tag=(unsigned)trace[20] | (unsigned)trace[21]<<8 |
              (unsigned)trace[22]<<16 | (unsigned)trace[23]<<24;
 return tag!=0x41354d60u && tag!=0x41354d61u && tag!=0x41354d50u;
}
