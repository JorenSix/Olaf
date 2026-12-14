"""Export only aggregate scaling measurements. Keep inputs and manifests local."""
import argparse
import csv
import json
from pathlib import Path


def collect(root):
    state = json.loads((root / "state.json").read_text())
    complete = state["completed"]
    stages = []
    for n in complete:
        row = json.loads((root / f"stage-{n}.json").read_text())
        if row["n"] != n or row["all"]["count"] != 114:
            raise ValueError(f"incomplete stage {n}")
        row["pressure"] = {}
        for mode in ("broad", "window", "exact-geometry", "ratio-window", "adaptive"):
            path = root / f"pressure-{mode}-{n}.json"
            if path.exists():
                row["pressure"][mode] = json.loads(path.read_text())["totals"]
        stages.append(row)
    comparisons = []
    for pattern, cohort, count in (("comparison-*/summary.json", "replay", 114),
                                   ("holdout/*/summary.json", "holdout", 404)):
        for path in sorted(root.glob(pattern)):
            summary = json.loads(path.read_text())
            if summary["n"] not in complete or summary["all"]["count"] != count:
                raise ValueError(f"incomplete comparison {path.parent.name}")
            comparisons.append(dict(summary, cohort=cohort))
    return dict(comparisons=comparisons, binary=state["identity"]["binary"], ffmpeg=state["identity"]["ffmpeg"],
                stages=stages, rejected=state["rejected"], indexed=len(state["items"]))


def export(data, dest):
    if "comparisons" in data:
        data["comparisons"].sort(key=lambda d: (d["n"], d["cohort"] == "holdout", d["lookup"], d["binary"]))
    dest.mkdir(exist_ok=True, parents=True)
    (dest / "aggregate.json").write_text(json.dumps(data, indent=2))
    with (dest / "performance.csv").open("w", newline="") as out:
        writer = None
        baseline = (dict(d, cohort="scaling", lookup="broad", binary=data["binary"])
                    for d in data["stages"])
        for stage in [*baseline, *data.get("comparisons", [])]:
            for key in ("all", "duration", "kind", "indexed"):
                groups = {"all": stage[key]} if key == "all" else stage[key]
                for label, stats in groups.items():
                    row = dict(recordings=stage["n"], cohort=stage["cohort"], lookup=stage["lookup"],
                               binary=stage["binary"], category=key, label=label, **stats)
                    if writer is None:
                        writer = csv.DictWriter(out, list(row))
                        writer.writeheader()
                    writer.writerow(row)
    (dest / "report.html").write_text(HTML.replace("DATA_HERE", json.dumps(data).replace("<", "\\u003c")))


HTML = """<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Olaf v4 · index scaling</title>
<style>
body{margin:3em auto;max-width:1160px;padding:0 20px;font:16px/1.5 system-ui;color:#162d35;background:#fafbf9}
h1,h2{letter-spacing:-.03em;line-height:1.15}h1{font-size:2.5rem}h2{margin-top:2em}
p{max-width:82ch}small{color:#48616b;overflow-wrap:anywhere}
table{width:100%;border-collapse:collapse;font-variant-numeric:tabular-nums;font-size:14px}
td,th{text-align:right;padding:.55em .7em;border-bottom:1px solid #d5dddc;white-space:nowrap}
th{background:#e8f0ed}td:first-child,th:first-child{text-align:left;font-weight:bold}
.scroller{overflow:auto}select{font:inherit;padding:.45em;background:white;border:1px solid #899;border-radius:4px}
#charts{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,320px),1fr));gap:16px;margin:1.5em 0}
figure{margin:0;padding:16px;background:white;border:1px solid #d5dddc;border-radius:8px}
figcaption{font-weight:bold}svg{width:100%;display:block}text{font:12px system-ui;fill:#37525b}
</style>
<h1>Olaf v4 · index scaling</h1>
<p>Robust preset with broad lookup on x86 Linux. Every indexed source contributes four minutes.
Each stage reuses 114 cached excerpts from four indexed and four withheld sources.
The repeated queries are correlated. This trial measures scaling and does not establish a population error rate.</p>
<p id="holdout" hidden></p>
<h2>Broad lookup performance</h2>
<label>Compare <select id="group"></select></label>
<div id="charts"></div><div class="scroller" id="query"></div>
<p>Latency includes process startup and decode. Speed divides the resulting audio duration by wall time.
Correct matches require the exact source. Localization also requires an offset within 64 ms.
Dashes indicate missing denominators.</p>
<section id="replays" hidden>
<h2>Lookup comparisons</h2><div class="scroller" id="compare"></div>
<p>The filter above applies here too. Replays use the same cached queries on a verified index.
Holdout runs use one query per recording from 84 other indexed sources and 320 withheld sources.
The build column shows the executable digest prefix. Query timings include decoding and may vary with machine load.</p>
</section>
<h2>Index growth</h2><div class="scroller" id="index"></div>
<p>Times are cumulative. Build speed includes excerpt preparation and CLI storage. It excludes the source scan,
query tests and collision analysis. Size measures the LMDB data file in decimal megabytes.</p>
<h2>Collision counts</h2><div class="scroller" id="buckets"></div>
<p>Shared keys contain at least two occurrences. Pair counts include repeated material in one recording.
Geometry prefixes omit the anchor band and span. Their occupancy differs from the number of records
returned by a search across neighboring cells.</p>
<h2>Search pressure</h2><div class="scroller" id="pressure"></div>
<p>Separate replay of eight unmodified 20-second queries. Suppressed ranges exceed 1,024 occurrences.
Hits are counted before the local geometry check. Dropped votes are measured later during history compaction.
The narrow window uses more seeks. Its replay timing is excluded from the broad lookup benchmark.</p>
<small id="foot"></small>
<script>
const data=DATA_HERE, stages=data.stages, el=id=>document.getElementById(id);
const fmt=(x,n=0)=>x.toLocaleString('en-US',{maximumFractionDigits:n});
const rate=(x,n)=>n?x+'/'+n:'—';
const held=(data.comparisons||[]).find(d=>d.cohort==='holdout' && d.lookup==='adaptive');
if(held){
 const r=held.all, negatives=r.count-r.positive;
 el('holdout').hidden=false;
 el('holdout').textContent='Adaptive search on '+fmt(held.n)+' recordings localized '+rate(r.within_window,r.positive)
  +' indexed queries within 64 ms and accepted '+rate(r.false_accepts,negatives)+' withheld queries ('
  +fmt(100*r.false_accepts/negatives,2)+'%). Counts include potential source overlap. The false-accept target is 1%.'
}
function table(id,headers,rows){
 const t=document.createElement('table');
 for(const [i,row] of [headers,...rows].entries()){
  const tr=t.insertRow();
  for(const v of row){const cell=document.createElement(i?'td':'th');cell.textContent=v;tr.append(cell)}
 }
 el(id).replaceChildren(t)
}
function plot(title,values,color){
 const max=Math.max(...values,1e-10),points=values.map((v,i)=>[40+270*stages[i].n/5000,126-v/max*102]);
 let s='<svg viewBox="0 0 338 160" role="img" aria-label="'+title+'">';
 for(const f of [0,.5,1])s+='<path stroke="#dce4e4" d="M40 '+(126-102*f)+'h270"/><text x="36" y="'+(130-102*f)+'" text-anchor="end">'+fmt(max*f,1)+'</text>';
 for(const n of [0,1000,2000,3000,4000,5000])s+='<text x="'+(40+270*n/5000)+'" y="146" text-anchor="middle">'+n+'</text>';
 s+='<polyline fill="none" stroke="'+color+'" stroke-width="2.5" points="'+points.map(p=>p.join(',')).join(' ')+'"/>';
 points.forEach(([x,y],i)=>{s+='<circle fill="'+color+'" cx="'+x+'" cy="'+y+'" r="4"><title>'+stages[i].n+' recordings · '+fmt(values[i],3)+'</title></circle>'});
 const fig=document.createElement('figure');fig.innerHTML='<figcaption>'+title+'</figcaption>'+s+'</svg>';el('charts').append(fig)
}
function refresh(){
 const [category,label]=el('group').value.split(':');
 const q=stages.map(d=>category==='all'?d.all:d[category][label]);
 const comparisons=data.comparisons||[];
 el('replays').hidden=!comparisons.length;
 table('compare',['Files','Cohort','Policy','Build','≤64 ms','False accepts','Q/s','Speed','p50 ms','p95 ms','p99 ms'],
 comparisons.map(d=>{
  const r=category==='all'?d.all:d[category][label];
  return [fmt(d.n),d.cohort,d.lookup,d.binary.slice(0,8),rate(r.within_window,r.positive),
   rate(r.false_accepts,r.count-r.positive),fmt(r.qps,2),fmt(r.realtime,1)+'×',fmt(r.p50_ms),fmt(r.p95_ms),fmt(r.p99_ms)]
 }));
 el('charts').replaceChildren();
 plot('Median latency (ms)',q.map(r=>r.p50_ms),'#176b6a');
 plot('p95 latency (ms)',q.map(r=>r.p95_ms),'#b0522c');
 plot('Audio seconds per second',q.map(r=>r.realtime),'#48529a');
 table('query',['Files','Queries','Correct','≤64 ms','False accepts','Q/s','Speed','p50 ms','p95 ms','p99 ms','Mean search ms'],
 q.map((r,i)=>[fmt(stages[i].n),r.count,rate(r.correct,r.positive),rate(r.within_window,r.positive),rate(r.false_accepts,r.count-r.positive),fmt(r.qps,2),fmt(r.realtime,1)+'×',fmt(r.p50_ms),fmt(r.p95_ms),fmt(r.p99_ms),fmt(r.mean_search_ms)]))
}
el('group').add(new Option('All queries','all:all'));
for(const k of ['duration','kind','indexed'])for(const label of Object.keys(stages[0][k]))
 el('group').add(new Option(k+' · '+label,k+':'+label));
el('group').onchange=refresh;refresh();
table('index',['Files','Hours','Prepare s','Store s','Total s','Build speed','MB','FP/s','Occurrences'],stages.map(d=>
 [fmt(d.n),fmt(d.n/15,2),fmt(d.prep,1),fmt(d.store,1),fmt(d.prep+d.store,1),fmt(d.n*240/(d.prep+d.store),1)+'×',fmt(d.bytes/1e6,1),fmt(d.buckets.occurrences/(240*d.n),2),fmt(d.buckets.occurrences)]));
table('buckets',['Files','Key type','Distinct','Shared','Mean occupancy','Max','Pairs'],stages.flatMap(d=>['full','geometry'].map(k=>{
 const r=d.buckets[k];return [fmt(d.n),k,fmt(r.distinct),fmt(r.shared),fmt(d.buckets.occurrences/r.distinct,2),fmt(r.max),fmt(r.pairs)]
})));
table('pressure',['Files','Mode','Seeks','Suppressed','Hits','Hits/FP','Dropped votes','≤64 ms','False accepts'],stages.flatMap(d=>Object.entries(d.pressure).map(([m,r])=>
 [fmt(d.n),m,fmt(r.scans),fmt(100*r.suppressed/r.scans,2)+'%',fmt(r.hits),fmt(r.hits/r.fingerprints,1),fmt(r.dropped),rate(r.localized,4),rate(r.false_accept,4)])));
el('foot').textContent=data.ffmpeg+' · Binary SHA-256 '+data.binary
</script></html>"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("dest", type=Path)
    args = parser.parse_args()
    obj = (json.loads(args.work.read_text()) if args.work.is_file() else collect(args.work))
    if not obj["stages"]:
        parser.error("no complete stages")
    export(obj, args.dest)
