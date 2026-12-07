import json,sys,collections,bisect,re
S=json.load(open(sys.argv[1])); mods=[]
for l in open(sys.argv[2]):
    a,p=l.split(' ',1); a=int(a,16)
    if a<0x100000000: mods.append((a,re.split(r'[\\/]',p.strip())[-1]))
mods.sort(); bases=[m[0] for m in mods]
def m32(pc):
    i=bisect.bisect_right(bases,pc)-1
    return mods[i][1] if i>=0 and pc-mods[i][0]<0x4000000 else '32-bit ?%#x'%pc
cnt=collections.Counter(); per=collections.defaultdict(collections.Counter); names={}
for t,snap in S:
    for tid,name,pc,mod,fn in snap:
        names[tid]=name
        if pc<0x100000000: k=m32(pc)
        else: k=(mod or '?')+('`'+fn if fn else '')
        per[tid][k]+=1
WAIT=re.compile(r'mach_msg|read$|semaphore|psynch|workq|kevent|select|ulock|wait')
def busy(tid): return sum(v for k,v in per[tid].items() if not WAIT.search(k))
for tid in sorted(per,key=busy,reverse=True)[:5]:
    n=sum(per[tid].values()); b=busy(tid)
    print("\nthread %d %s: busy in %d/%d samples"%(tid,names[tid],b,n))
    for k,v in per[tid].most_common(12): print("   %4d  %s"%(v,k[:110]))
