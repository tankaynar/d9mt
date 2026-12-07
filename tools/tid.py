import xml.etree.ElementTree as ET, sys, collections
root=ET.parse(sys.argv[1]).getroot(); ids={e.get('id'):e for e in root.iter() if e.get('id')}
R=lambda e: ids[e.get('ref')] if e is not None and e.get('ref') else e
c=collections.Counter(); names={}; ntd=collections.defaultdict(collections.Counter)
for row in root.iter('row'):
    t=R(row.find('thread')); tid=R(t.find('tid')).text; names[tid]=t.get('fmt').split(' (')[0]
    if R(row.find('thread-state')).get('fmt')!='Running': continue
    w=int(R(row.find('weight')).text)/1e6; c[tid]+=w
    tb=R(row.find('tagged-backtrace')); bt=R(tb.find('backtrace')) if tb is not None else None
    if bt is None: continue
    for f in bt.findall('frame'):
        n=R(f).get('name')
        if not n.startswith('0x') and n!='<Unknown Address>': ntd[tid][n]+=w; break
for tid,w in c.most_common(8):
    top=', '.join('%s %.0f%%'%(k,100*v/w) for k,v in ntd[tid].most_common(4))
    print("tid %s %-14s %5.0f%% of a core | %s"%(tid,names[tid],w/150,top))
