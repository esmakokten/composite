#!/usr/bin/env python3
"""Tables from one or more flush-bench serial logs. usage: mktable.py log...  (median over logs, range in brackets)"""
import re, sys, statistics as st
from collections import defaultdict
MODES = ['none', 'verw', 'l1d', 'ibpb', 'ibpb+l1d']
D = defaultdict(list)      # (guestverw, mode, what) -> [p50 per log]
P99 = defaultdict(list)
bad = []; info = []
for f in sys.argv[1:]:
    gv = mode = None; done = False
    for l in open(f, errors='replace'):
        l = l.strip()
        if m := re.search(r'=== GUESTVERW (\d)', l): gv, mode = m[1], None
        elif m := re.search(r'FLUSHMODE (\S+) ', l):
            mode = m[1]
            if 'DROPPED' in l: bad.append(l)
        elif re.search(r'^(VULN|CLOCKSOURCE|FLUSHCOST|FLUSHCHECK|VDSO symbols)', l): info.append(l)
        elif m := re.search(r'VDSOROW (.+?)\s+n \d+ \| p50 (\d+) p99 (\d+)', l):
            k = (gv, 'none', m[1]); D[k].append(int(m[2])); P99[k].append(int(m[3]))
        elif m := re.search(r'ANCHOR pong_args n \d+ \| p50 (\d+) p99 (\d+)', l):
            k = (gv, mode, 'errand'); 
            if len(D[k]) < sys.argv[1:].index(f) + 1: D[k].append(int(m[1])); P99[k].append(int(m[2]))
            else: info.append(f'anchor again, guest verw {gv} mode {mode}: {m[1]}')
        elif m := re.search(r'ENCROW P3 (\S+)\s+n \d+ \| bounced p50 (\d+) p99 (\d+) .*?native p50 (\d+) p99 (\d+)', l):
            for arm, a, b in (('bounce', 2, 3), ('native', 4, 5)):
                k = (gv, mode, f'{arm} {m[1]}'); D[k].append(int(m[a])); P99[k].append(int(m[b]))
        elif m := re.search(r'SWEEP\s+(\d+) (SEAL|OPEN) (\S+)\s+(\d+)\s+(\d+)\s+(\d+)', l):
            k = (gv, mode, f'{m[2]} {m[1]} {m[3]}'); D[k].append(int(m[5])); P99[k].append(int(m[6]))
        if re.search(r"RESULT: FAIL|WRONG|insmod.*FAILED|rmmod FAILED|mdsctl: FAILED|faulted|no sinv|panic|failed checks [1-9]|mismatches [1-9]", l): bad.append(f'{f}: {l[:200]}')
        if 'FLUSHBENCH DONE' in l: done = True
    if not done: bad.append(f'{f}: no FLUSHBENCH DONE')
def c(k, d=D):
    v = d.get(k)
    if not v: return '-'
    m = st.median(v); return f'{m:,.0f}' + (f' [{min(v):,}-{max(v):,}]' if len(v) > 1 and min(v) != max(v) else '')
print('PROBLEMS:', *(bad or ['none']), sep='\n  '); print(*info, sep='\n')
for gv in '10':
    print(f'\n## guest VERW on return to user: {"on" if gv == "1" else "off"}   (cycles, p50)')
    for k in [k for k in D if k[0] == gv and k[1] == 'none' and re.match('vdso|syscall|libc|empty', k[2])]:
        print(f'| {k[2]} | {c(k)} | p99 {c(k, P99)} |')
    rows = []
    for k in D:
        if k[0] == gv and k[2] not in rows and not re.match('vdso|syscall|libc|empty', k[2]): rows.append(k[2])
    print('\n| path | ' + ' | '.join(MODES) + ' |\n|' + '---|' * (len(MODES) + 1))
    for r in rows: print(f'| {r} | ' + ' | '.join(c((gv, m, r)) for m in MODES) + ' |')
    print('\np99\n| path | ' + ' | '.join(MODES) + ' |\n|' + '---|' * (len(MODES) + 1))
    for r in rows: print(f'| {r} | ' + ' | '.join(c((gv, m, r), P99) for m in MODES) + ' |')
