# speed.py LOG.. : the hero's speed (distance a second) and steps a second, from the where: lines after 45 s
import sys,re,math
for f in sys.argv[1:]:
    rows=[(float(m[0]),int(m[1]),float(m[2]),float(m[3]),float(m[4])) for m in re.findall(r'where: ([\d.]+) steps (\d+) obj \w+ pos (\S+) (\S+) (\S+)',open(f,errors='replace').read())]
    rows=[r for r in rows if r[0]>46]
    d=sum(math.dist(a[2:],b[2:]) for a,b in zip(rows,rows[1:]))
    t=rows[-1][0]-rows[0][0]; n=rows[-1][1]-rows[0][1]
    print(f'{f}: {d/t:.3f} units/s, {n/t:.1f} steps/s over {t:.0f} s, end {rows[-1][2:]}')
