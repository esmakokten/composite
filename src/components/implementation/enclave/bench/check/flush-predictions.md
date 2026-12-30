# w13 predictions, written 2026-12-29 before any boot

R740, Xeon 8160, cycles, p50.
- P1 native getpid with the guest VERW on = about 782 (w9). With it off: 200 to 400. getppid within 40 of getpid.
- P2 vDSO time/getcpu/clock_gettime: under 100 each; no getpid symbol in the vDSO.
- P3 empty errand without a flush: 860 to 900 (w9 864).
- P4 bare L1D flush about 2,076 (vault figure); the errand with it: 2,900 to 3,300, more than the bare cost because of the misses after it.
- P5 bare IBPB: no figure of ours; guess 1,000 to 5,000.
- P6 the added cost of a flush mode is the same for null, getpid and getppid bounces within 300, larger for the 10 KB read.
- P7 safebox SEAL: the added cost is about the same cycles at every record size, so the percentage falls with size.
Refuted if outside the band.
