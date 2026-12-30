# ladder and in-place timing of the enclave-split2 image. usage: split2.py <serial log>
import re,sys
from statistics import mean,stdev
arm=None; d={}; tm=None; ht={}; g=[]
L=open(sys.argv[1],errors="replace").read().replace("\r","\n").split("\n")
for l in L:
    m=re.search(r"--- TABLE round=(\d) arm=(\w+) (?:size=)?(\w+)",l)
    if m: arm=(m[2],m[3],int(m[1])); tm=None
    m=re.search(r"--- TIMING arm=(\w+) size=(\w+)",l)
    if m: tm=(m[1],m[2]); arm=None
    m=re.search(r"TLSBENCH path.*done=(\d+) bad=(\d+).*p50 ([\d.]+) us, p99 ([\d.]+)",l)
    if m:
        if arm: d[arm]=(float(m[3]),float(m[4]),int(m[2])); arm=None
        elif tm: print("timed run",tm,"p50",m[3],"bad",m[2])
    m=re.search(r"HTIME n (\d+) inside (\d+)",l)
    if m and tm: ht.setdefault(tm[1],[]).append((int(m[1]),int(m[2])))
    if "ENCTIME" in l or "ENCNULL" in l: print(l.strip()[:200])
arms="stock noavx settings opts optso2 musl check copy helper host enclave".split()
for s in ("4k","64k","handshakes"):
    print(s); prev=None
    for a in arms:
        r=[k for k in (1,2,3,4) if (a,s,k) in d]
        if not r: continue
        v=[d[(a,s,k)] for k in r]; x=mean(t[0] for t in v)
        st=[d[(a,s,k)][0]-d[(prev,s,k)][0] for k in r if prev and (prev,s,k) in d]
        print("  %-9s %s  mean %8.2f  step %+6.2f [%s]  p99 %s bad %d"%(a," ".join("%8.1f"%t[0] for t in v),x,mean(st) if st else 0," ".join("%+.1f"%q for q in st)," ".join("%.1f"%t[1] for t in v),sum(t[2] for t in v)))
        prev=a
for s,v in ht.items(): print("host inside, cycles per call,",s,[round(c/n) for n,c in v])
print("FILECHECK pass",sum("FILECHECK" in l and "PASS" in l for l in L),"fail",sum("FILECHECK" in l and "FAIL" in l for l in L),"| UP",sum(l.startswith("UP:") and "FAILED" not in l for l in L))
