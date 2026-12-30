# Historical official UniXNU RAMdisk test fixture

Exact unmodified files from UniXNU/UniXNU commit `1ded1891385ff0417e654117a848ea19c556c5da`.
See provenance.json for individual Git blob IDs, retrieval URLs and SHA256 values.
Copyright/license retained in LICENSE and the original C header.

Used ONLY by the opt-in synthetic ARM64 FDT model. This directory is not in the
production firmware package search path. It is not the latest upstream driver,
not an accepted upstream PBAM00 port and not a phone-qualified replacement.
Mailbox page is PROT_NONE in the model to expose unintended mailbox accesses.
