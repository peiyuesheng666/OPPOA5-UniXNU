/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Phone-loader diagnostics only: reserve the existing 50-line slot for loader
 * events. Omit only display register snapshots and six carrier source samples.
 * Guard, status/error, handoff and all loader records remain selected.
 * This policy does not clear/rewrite a slot, enlarge it, or alter watchdogs.
 */
#pragma once
static inline int PhoneJournalRecordSelected(const volatile unsigned char *trace) {
 unsigned tag=(unsigned)trace[20] | (unsigned)trace[21]<<8 |
              (unsigned)trace[22]<<16 | (unsigned)trace[23]<<24;
 return !((tag>=0x41354460u && tag<=0x41354468u) ||
          (tag>=0x41354360u && tag<=0x41354362u) ||
          (tag>=0x41354e70u && tag<=0x41354e75u));
}
