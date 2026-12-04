# rates.py A.bin A2.bin B.bin : A and A2 are two runs at the same step rate, B one at another.
# Only words whose rate agrees between A and A2 (within 5%) are judged. Prints how many of those
# keep their rate in B and how many change it, then the changed ones grouped by address.
import struct, sys, collections
def load(p):
    d=open(p,'rb').read(); out={}
    for i in range(0,len(d),16):
        a,c,ir,fr=struct.unpack_from('<IIff',d,i); out[a]=(c,ir,fr)
    return out
A,A2,B=[load(p) for p in sys.argv[1:4]]
def rate(x): return ('real',x[2]) if 1e-6<x[2]<1e5 else ('whole',x[1])
hist=collections.Counter(); hits=[]
for a in A.keys()&A2.keys()&B.keys():
    k,va=rate(A[a]); k2,v2=rate(A2[a]); k3,vb=rate(B[a])
    if not(k==k2==k3) or va<=0 or v2<=0 or vb<=0 or abs(v2/va-1)>0.05: continue
    r=vb/va
    b='same' if 0.9<r<1.1 else 'double' if 1.8<r<2.2 else 'half' if 0.45<r<0.55 else 'other'
    hist[(k,b)]+=1
    if b=='double' and va<5e4: hits.append((a,k,va,r,b))
for k in sorted(hist): print(k,hist[k])
hits.sort(); runs=[]
for h in hits:
    if runs and h[0]-runs[-1][-1][0]<=256: runs[-1].append(h)
    else: runs.append([h])
print(len(hits),'changed words in',len(runs),'groups')
for r in sorted(runs,key=len,reverse=True)[:int(sys.argv[4]) if len(sys.argv)>4 else 30]:
    c=collections.Counter(h[4] for h in r)
    print(f'{r[0][0]:08X}..{r[-1][0]:08X} {len(r)} words {dict(c)}, e.g. {r[0][0]:08X} {r[0][1]} {r[0][2]:.4g}/s x{r[0][3]:.2f}')
