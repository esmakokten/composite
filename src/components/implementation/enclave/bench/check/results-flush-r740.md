# flush-bench, R740 (Xeon 8160), one boot, 2026-12-29, 10,000 samples per cell, cycles

composite fe7657e5, cos-vmimg 7a67f38, cos.iso sha256 cb7ec1ee20441448, guest image b3f6c32f0f42d687. Modes: verw/l1d on return to the guest, ibpb (with a return-stack fill) on entry to the component. Made by flush_table.py from log_w13-flush-1.txt.

PROBLEMS:
  none
VULN itlb_multihit: Processor vulnerable
VULN l1tf: Mitigation: PTE Inversion
VULN mds: Mitigation: Clear CPU buffers; SMT Host state unknown
VULN meltdown: Vulnerable
VULN mmio_stale_data: Mitigation: Clear CPU buffers; SMT Host state unknown
VULN retbleed: Vulnerable
VULN spec_store_bypass: Mitigation: Speculative Store Bypass disabled via prctl
VULN spectre_v1: Mitigation: usercopy/swapgs barriers and __user pointer sanitization
VULN spectre_v2: Vulnerable, STIBP: disabled, PBRSB-eIBRS: Not affected
VULN srbds: Not affected
VULN tsx_async_abort: Mitigation: Clear CPU buffers; SMT Host state unknown
CLOCKSOURCE tsc-early
FLUSHCOST supported bits 7 | bare operation, mean of 1,000: ibpb+rsb 4722, l1d 1564, verw 502
FLUSHCHECK none  cycles per load after an errand: p50 4.2 | that flush ran 0 times
FLUSHCHECK verw  cycles per load after an errand: p50 4.2 | that flush ran 1000 times
FLUSHCHECK ibpb  cycles per load after an errand: p50 4.2 | that flush ran 1000 times
FLUSHCHECK l1d   cycles per load after an errand: p50 14.3 | that flush ran 1000 times
VDSO symbols: clock_gettime __vdso_gettimeofday clock_getres __vdso_clock_getres gettimeofday __vdso_time time __vdso_clock_gettime LINUX_2.6 __vdso_getcpu getcpu
anchor again, guest verw 1 mode none: 872
VDSO symbols: clock_gettime __vdso_gettimeofday clock_getres __vdso_clock_getres gettimeofday __vdso_time time __vdso_clock_gettime LINUX_2.6 __vdso_getcpu getcpu
anchor again, guest verw 0 mode none: 868

## guest VERW on return to user: on   (cycles, p50)
| empty window | 32 | p99 34 |
| vdso time | 38 | p99 40 |
| vdso getcpu | 60 | p99 62 |
| vdso clock_gettime | 82 | p99 84 |
| syscall clock_gettime | 828 | p99 830 |
| libc getpid | 768 | p99 778 |
| syscall getpid | 774 | p99 778 |
| syscall getppid | 806 | p99 814 |

| path | none | verw | l1d | ibpb | ibpb+l1d |
|---|---|---|---|---|---|
| errand | 868 | 1,380 | 2,576 | 5,744 | 7,612 |
| bounce null | 1,140 | 1,644 | 2,930 | 6,192 | 8,226 |
| native null | 38 | 38 | 38 | 38 | 38 |
| bounce getpid | 1,950 | 2,454 | 3,832 | 7,576 | 9,482 |
| native getpid | 766 | 774 | 770 | 778 | 768 |
| bounce getppid | 1,972 | 2,496 | 3,890 | 7,620 | 9,500 |
| native getppid | 808 | 808 | 806 | 806 | 806 |
| bounce read1 | 2,224 | 2,714 | 4,152 | 8,812 | 10,630 |
| native read1 | 1,024 | 1,012 | 1,032 | 1,030 | 1,030 |
| bounce read1k | 2,296 | 2,788 | 4,248 | 8,818 | 10,638 |
| native read1k | 1,094 | 1,082 | 1,094 | 1,100 | 1,104 |
| bounce read4k | 2,390 | 2,876 | 4,476 | 8,948 | 10,730 |
| native read4k | 1,144 | 1,132 | 1,146 | 1,152 | 1,152 |
| bounce read10k | 3,024 | 3,526 | 5,326 | 9,570 | 11,904 |
| native read10k | 1,692 | 1,662 | 1,654 | 1,780 | 1,736 |
| SEAL 256 in-guest | 1,120 | 1,126 | 1,120 | 1,120 | 1,118 |
| SEAL 256 errand | 2,212 | 2,720 | 4,030 | 10,538 | 12,628 |
| OPEN 256 in-guest | 1,126 | 1,124 | 1,124 | 1,124 | 1,124 |
| OPEN 256 errand | 2,252 | 2,750 | 4,098 | 11,044 | 13,108 |
| SEAL 1024 in-guest | 1,646 | 1,652 | 1,644 | 1,644 | 1,644 |
| SEAL 1024 errand | 2,760 | 3,242 | 4,572 | 11,258 | 13,336 |
| OPEN 1024 in-guest | 1,628 | 1,624 | 1,624 | 1,624 | 1,626 |
| OPEN 1024 errand | 2,746 | 3,272 | 4,604 | 11,578 | 13,630 |
| SEAL 4096 in-guest | 3,570 | 3,576 | 3,570 | 3,570 | 3,570 |
| SEAL 4096 errand | 4,740 | 5,230 | 6,654 | 13,238 | 15,370 |
| OPEN 4096 in-guest | 3,548 | 3,546 | 3,548 | 3,546 | 3,548 |
| OPEN 4096 errand | 4,710 | 5,212 | 6,660 | 13,524 | 15,598 |
| SEAL 16384 in-guest | 11,412 | 11,408 | 11,410 | 11,420 | 11,410 |
| SEAL 16384 errand | 12,582 | 13,150 | 15,080 | 21,114 | 23,750 |
| OPEN 16384 in-guest | 11,364 | 11,330 | 11,328 | 11,364 | 11,332 |
| OPEN 16384 errand | 12,532 | 13,122 | 15,050 | 21,384 | 24,008 |

p99
| path | none | verw | l1d | ibpb | ibpb+l1d |
|---|---|---|---|---|---|
| errand | 874 | 1,384 | 2,586 | 5,770 | 7,658 |
| bounce null | 1,152 | 1,664 | 2,948 | 6,202 | 8,246 |
| native null | 40 | 40 | 40 | 40 | 40 |
| bounce getpid | 1,972 | 2,506 | 3,854 | 7,590 | 9,502 |
| native getpid | 784 | 778 | 786 | 782 | 786 |
| bounce getppid | 1,982 | 2,510 | 3,932 | 7,648 | 9,522 |
| native getppid | 810 | 814 | 810 | 816 | 810 |
| bounce read1 | 2,258 | 2,738 | 4,220 | 8,844 | 10,654 |
| native read1 | 1,032 | 1,034 | 1,038 | 1,038 | 1,038 |
| bounce read1k | 2,320 | 2,858 | 4,296 | 8,852 | 10,660 |
| native read1k | 1,102 | 1,104 | 1,106 | 1,108 | 1,108 |
| bounce read4k | 2,422 | 2,910 | 4,526 | 8,978 | 10,764 |
| native read4k | 1,154 | 1,154 | 1,156 | 1,158 | 1,198 |
| bounce read10k | 3,104 | 3,596 | 5,396 | 9,648 | 11,958 |
| native read10k | 1,754 | 1,700 | 1,762 | 1,826 | 1,784 |
| SEAL 256 in-guest | 1,164 | 1,172 | 1,164 | 1,162 | 1,162 |
| SEAL 256 errand | 2,272 | 2,754 | 4,052 | 10,646 | 12,676 |
| OPEN 256 in-guest | 1,142 | 1,142 | 1,142 | 1,142 | 1,142 |
| OPEN 256 errand | 2,274 | 2,796 | 4,120 | 11,128 | 13,146 |
| SEAL 1024 in-guest | 1,700 | 1,700 | 1,696 | 1,694 | 1,692 |
| SEAL 1024 errand | 2,812 | 3,258 | 4,604 | 11,318 | 13,400 |
| OPEN 1024 in-guest | 1,690 | 1,664 | 1,662 | 1,664 | 1,664 |
| OPEN 1024 errand | 2,768 | 3,298 | 4,628 | 11,630 | 13,706 |
| SEAL 4096 in-guest | 3,744 | 3,752 | 3,744 | 3,744 | 3,744 |
| SEAL 4096 errand | 4,884 | 5,460 | 6,694 | 13,392 | 15,422 |
| OPEN 4096 in-guest | 3,746 | 3,746 | 3,746 | 3,746 | 3,746 |
| OPEN 4096 errand | 4,758 | 5,264 | 6,720 | 13,576 | 15,640 |
| SEAL 16384 in-guest | 11,796 | 11,794 | 11,788 | 11,798 | 11,792 |
| SEAL 16384 errand | 12,946 | 13,510 | 15,144 | 21,178 | 23,782 |
| OPEN 16384 in-guest | 11,776 | 11,738 | 11,734 | 11,768 | 11,738 |
| OPEN 16384 errand | 12,584 | 13,182 | 15,122 | 21,436 | 24,052 |

## guest VERW on return to user: off   (cycles, p50)
| empty window | 32 | p99 34 |
| vdso time | 38 | p99 40 |
| vdso getcpu | 60 | p99 62 |
| vdso clock_gettime | 82 | p99 84 |
| syscall clock_gettime | 324 | p99 328 |
| libc getpid | 274 | p99 276 |
| syscall getpid | 274 | p99 278 |
| syscall getppid | 304 | p99 306 |

| path | none | verw | l1d | ibpb | ibpb+l1d |
|---|---|---|---|---|---|
| errand | 872 | 1,378 | 2,570 | 5,744 | 7,610 |
| bounce null | 1,114 | 1,648 | 2,936 | 6,198 | 8,226 |
| native null | 38 | 38 | 38 | 38 | 38 |
| bounce getpid | 1,432 | 1,898 | 3,298 | 7,018 | 8,998 |
| native getpid | 264 | 264 | 266 | 264 | 264 |
| bounce getppid | 1,440 | 1,944 | 3,342 | 7,070 | 9,018 |
| native getppid | 288 | 274 | 290 | 274 | 288 |
| bounce read1 | 1,716 | 2,214 | 3,632 | 8,250 | 10,158 |
| native read1 | 504 | 504 | 504 | 510 | 506 |
| bounce read1k | 1,764 | 2,284 | 3,724 | 8,292 | 10,150 |
| native read1k | 578 | 576 | 574 | 574 | 576 |
| bounce read4k | 1,860 | 2,336 | 3,938 | 8,398 | 10,248 |
| native read4k | 672 | 674 | 672 | 670 | 674 |
| bounce read10k | 2,498 | 3,002 | 4,804 | 8,988 | 11,276 |
| native read10k | 1,228 | 1,228 | 1,228 | 1,230 | 1,230 |
| SEAL 256 in-guest | 1,120 | 1,130 | 1,128 | 1,120 | 1,130 |
| SEAL 256 errand | 2,228 | 2,712 | 4,036 | 10,572 | 12,630 |
| OPEN 256 in-guest | 1,124 | 1,128 | 1,136 | 1,126 | 1,128 |
| OPEN 256 errand | 2,250 | 2,768 | 4,104 | 11,078 | 13,088 |
| SEAL 1024 in-guest | 1,648 | 1,648 | 1,648 | 1,644 | 1,656 |
| SEAL 1024 errand | 2,738 | 3,246 | 4,578 | 11,290 | 13,328 |
| OPEN 1024 in-guest | 1,628 | 1,630 | 1,636 | 1,624 | 1,630 |
| OPEN 1024 errand | 2,744 | 3,264 | 4,604 | 11,628 | 13,622 |
| SEAL 4096 in-guest | 3,570 | 3,590 | 3,574 | 3,580 | 3,620 |
| SEAL 4096 errand | 4,728 | 5,242 | 6,664 | 13,266 | 15,352 |
| OPEN 4096 in-guest | 3,546 | 3,564 | 3,558 | 3,548 | 3,566 |
| OPEN 4096 errand | 4,706 | 5,212 | 6,662 | 13,558 | 15,600 |
| SEAL 16384 in-guest | 11,408 | 11,522 | 11,414 | 11,420 | 11,520 |
| SEAL 16384 errand | 12,578 | 13,142 | 15,056 | 21,102 | 23,750 |
| OPEN 16384 in-guest | 11,330 | 11,412 | 11,332 | 11,368 | 11,358 |
| OPEN 16384 errand | 12,592 | 13,120 | 15,044 | 21,400 | 24,000 |

p99
| path | none | verw | l1d | ibpb | ibpb+l1d |
|---|---|---|---|---|---|
| errand | 876 | 1,382 | 2,582 | 5,768 | 7,624 |
| bounce null | 1,130 | 1,658 | 2,952 | 6,230 | 8,246 |
| native null | 40 | 40 | 40 | 40 | 40 |
| bounce getpid | 1,478 | 1,944 | 3,322 | 7,050 | 9,018 |
| native getpid | 266 | 266 | 270 | 266 | 268 |
| bounce getppid | 1,504 | 2,018 | 3,364 | 7,084 | 9,036 |
| native getppid | 294 | 290 | 292 | 298 | 296 |
| bounce read1 | 1,768 | 2,250 | 3,670 | 8,304 | 10,184 |
| native read1 | 554 | 554 | 552 | 556 | 562 |
| bounce read1k | 1,842 | 2,312 | 3,766 | 8,324 | 10,170 |
| native read1k | 628 | 622 | 624 | 624 | 588 |
| bounce read4k | 1,962 | 2,370 | 3,990 | 8,424 | 10,344 |
| native read4k | 722 | 726 | 720 | 718 | 722 |
| bounce read10k | 2,606 | 3,046 | 4,888 | 9,064 | 11,310 |
| native read10k | 1,324 | 1,324 | 1,288 | 1,324 | 1,324 |
| SEAL 256 in-guest | 1,164 | 1,184 | 1,176 | 1,164 | 1,178 |
| SEAL 256 errand | 2,252 | 2,736 | 4,060 | 10,690 | 12,678 |
| OPEN 256 in-guest | 1,142 | 1,146 | 1,154 | 1,144 | 1,148 |
| OPEN 256 errand | 2,294 | 2,782 | 4,128 | 11,162 | 13,114 |
| SEAL 1024 in-guest | 1,696 | 1,702 | 1,696 | 1,692 | 1,704 |
| SEAL 1024 errand | 2,780 | 3,274 | 4,622 | 11,368 | 13,360 |
| OPEN 1024 in-guest | 1,688 | 1,666 | 1,676 | 1,666 | 1,666 |
| OPEN 1024 errand | 2,766 | 3,278 | 4,634 | 11,680 | 13,652 |
| SEAL 4096 in-guest | 3,744 | 3,748 | 3,750 | 3,756 | 3,754 |
| SEAL 4096 errand | 4,886 | 5,458 | 6,694 | 13,374 | 15,388 |
| OPEN 4096 in-guest | 3,746 | 3,748 | 3,758 | 3,748 | 3,750 |
| OPEN 4096 errand | 4,754 | 5,256 | 6,734 | 13,608 | 15,642 |
| SEAL 16384 in-guest | 11,790 | 11,884 | 11,798 | 11,798 | 11,840 |
| SEAL 16384 errand | 12,672 | 13,500 | 15,090 | 21,152 | 23,784 |
| OPEN 16384 in-guest | 11,738 | 11,800 | 11,738 | 11,772 | 11,752 |
| OPEN 16384 errand | 12,644 | 13,196 | 15,114 | 21,474 | 24,038 |
