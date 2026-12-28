"""Summarize synchronous show work separately from frame gaps and later draws."""
from pathlib import Path
import collections, json, re, statistics, sys

def measure(log):
    spans = collections.defaultdict(list)
    for name,a,b in re.findall(r'PROBE ([\w-]+) (\d+) (\d+)',log.read_text(errors='replace')):
        spans[name].append((int(a),int(b)))
    (_,warm),(start,end) = spans['show']
    begin = spans['worker'][0][0] if spans['worker'] else start
    frames = [a for a,_ in spans['HEADLESS-1']]
    gaps = [(b-a,a,b) for a,b in zip(frames,frames[1:]) if b>=begin and a<end+1000000]
    base = [b-a for a,b in zip(frames,frames[1:]) if a>warm+200000 and b<begin]
    assert len(base)>5 and frames[-1]>end+950000
    out = {'base':statistics.median(base),'control':max(base),'gap':max(gaps)[0],'show':end-start}
    def times(label):
        return [(a,b) for a,b in spans[label] if start<=a<=b<=end]
    def total(label):
        return sum(b-a for a,b in times(label))
    for label in ['read','unpack','shader','upload','mpv','web','decode']:
        out[label]=total(label)
    # Container::readString encloses Container::read. Decoder file reads are inside load.
    reads = set(times('read'))
    out['read']=sum(b-a for a,b in reads if not any(c<=a and b<=d and (c,d)!=(a,b) for c,d in reads))
    nested=sum(b-a for a,b in reads if any(c<=a and b<=d for c,d in times('decode')))
    out['decode']-=nested
    out['codec']=total('codec')-nested
    out['probe']=total('sniff') if not total('decode') else 0
    out['repeat']=sum(b-a for a,b in times('sniff')[1:])
    out['resume']=next(a-end for a,b in spans['HEADLESS-1'] if a>=end)
    out['rest']=out['show']-sum(out[k] for k in ['read','unpack','shader','upload','mpv','web','decode','probe'])
    out['first']=next(b-a for a,b in spans['target'] if a>=end)
    out['drawMax']=max((b-a for a,b in spans['draw'] if end<=a<end+1000000),default=0)
    out['texMax']=max((b-a for a,b in times('texture')),default=0)
    out['texSum']=total('texture')
    out['videoMax']=max((b-a for a,b in spans['videoRender'] if end<=a<end+1000000),default=0)
    out['lastGap']=max((d for d,a,b in gaps if a>=end),default=0)
    out['noTex']=out['show']-out['texSum']
    out['worker']=sum(b-a for a,b in spans['worker'])
    out['workerGap']=max((d for d,a,b in gaps if b<=start),default=0)
    data=json.loads(log.with_suffix('.json').read_text())
    for k,field in [('ready','VmRSS'),('end','VmHWM')]:
        def kb(key,what):
            return int(next(x.split()[1] for x in data[key] if x.startswith(what)))
        out[k]=(kb(k,field)-kb('base','VmRSS'))*1000/1024
    return {k:round(v/1000,2) for k,v in out.items()}

groups = collections.defaultdict(list)
for path in sorted(Path(sys.argv[1]).glob('*.log')):
    row = measure(path)
    groups[path.stem.rsplit('-',1)[0]].append(row)
    if '--all' in sys.argv: print(path.stem,row)
for name,rows in groups.items():
    print(name,len(rows),{k:round((max if k in ('gap','control','texMax','workerGap') else statistics.median)(r[k] for r in rows),2) for k in rows[0]})
