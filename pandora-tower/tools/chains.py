# chains.py PROGRAM WATCHFILE : the last report's writers with function names, most frequent first
import subprocess, sys, bisect
syms=[]
for l in subprocess.run(['nm','-C','--defined-only',sys.argv[1]],capture_output=True,text=True).stdout.splitlines():
    p=l.split(' ',2)
    if len(p)==3 and p[1] in 'tT': syms.append((int(p[0],16),p[2].split('(')[0]))
syms.sort(); keys=[s[0] for s in syms]
def name(a):
    v=int(a,16); i=bisect.bisect_right(keys,v)-1
    n=syms[i][1]
    return '*' if n=='ppc_call_indirect' else n.replace('f_','')
rep=open(sys.argv[2]).read().split('watch ')[-1].splitlines()[1:]
rows=[]
for l in rep:
    p=l.split(); rows.append((int(p[0]),p[1],' '.join(name(a) for a in p[2:])))
for c,a,ch in sorted(rows,reverse=True): print(c,a,ch)
