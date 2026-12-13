"""Rebuild standalone reports from checkpointed measurements."""

import csv
import json
from itertools import groupby
from .corpus import save
from .metrics import summarize, bootstrap


def write_csv(path, rows, fields):
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fields.split(), extrasaction="ignore")
        writer.writeheader()
        writer.writerows(rows)


def report(root, db):
    def records(order="key"):
        for (payload,) in db.execute("select payload from results order by " + order):
            yield json.loads(payload)

    profile = root / "profiles.json"
    window = json.loads(profile.read_text()).get("localization_ms", 100) if profile.exists() else 64
    keys = "strategy query_id id indexed kind strength duration a p"
    write_csv(
        root / "results.csv", records(), keys + " outcome score localized top5 failure"
    )
    write_csv(
        root / "failures.csv",
        (r for r in records() if "failure" in r),
        keys + " failure",
    )
    write_csv(
        root / "performance.csv",
        records(),
        keys + " latency_ms query_seconds fingerprints",
    )

    def queries():
        for _, records_group in groupby(records(), lambda r: r["query_id"]):
            yield next(records_group)

    write_csv(
        root / "queries.csv",
        queries(),
        "query_id id indexed kind strength duration a p start guard sha256 query_seconds",
    )
    write_csv(
        root / "candidates.csv",
        (
            dict(hit, strategy=r["strategy"], query_id=r["query_id"], rank=i)
            for r in records()
            for i, hit in enumerate(r.get("candidates", []), 1)
        ),
        "strategy query_id rank path score match_count query_start reference_start time_factor pitch_factor offset_error time_error_pct pitch_error_cents",
    )
    summary = []
    curves = []
    fields = ["strategy", "duration", "kind", "strength"]
    order = ",".join(f"json_extract(payload,'$.{field}')" for field in fields)
    for values, group in groupby(records(order), lambda row: [row[f] for f in fields]):
        settings = dict(zip(fields, values))
        rows = list(group)
        stats, points = summarize(rows)
        valid = [r for r in rows if "failure" not in r]
        stats["audio_seconds"] = sum(r.get("query_seconds") or 0 for r in valid)
        stats["wall_ms"] = sum(r["latency_ms"] for r in valid)
        summary.append(dict(settings, **stats))
        curves.extend(dict(settings, **p) for p in points)
    write_csv(
        root / "roc.csv",
        curves,
        "strategy duration kind strength threshold fpr tpr dir",
    )
    overall = {}
    for name, group in groupby(
        records("json_extract(payload,'$.strategy')"), lambda r: r["strategy"]
    ):
        rows = [
            {
                k: v
                for k, v in r.items()
                if k in ("group", "indexed", "outcome", "failure")
            }
            for r in group
        ]
        overall[name] = dict(
            dir_ci=bootstrap(rows, True), fpir_ci=bootstrap(rows, False),
            negative_groups=len({r["group"] for r in rows if "failure" not in r and not r["indexed"]}),
        )
    save(root / "summary.json", dict(groups=summary, pooled_intervals=overall, localization_ms=window))
    index_path = root / "indexing.json"
    indexes = {}
    if index_path.exists():
        for name, info in json.loads(index_path.read_text()).items():
            indexes[name] = {k: info.get(k) for k in ("bytes", "audio_seconds", "cpu_seconds", "fingerprints")}
    payload = json.dumps([summary, curves, overall, indexes], allow_nan=False).replace("<", "\\u003c")
    (root / "report.html").write_text(HTML.replace("LOCALIZATION_WINDOW", str(window)).replace("DATA_HERE", payload), encoding="utf-8")
    print(root / "report.html")


HTML = """<!doctype html><html lang="en"><meta charset=utf-8>
<meta name=viewport content="width=device-width, initial-scale=1">
<title>Olaf recognition experiment</title>
<style>
*{box-sizing:border-box}body{margin:auto;padding:3vw;max-width:1450px;background:#f3f5f4;color:#142e38;font:15px/1.5 system-ui;font-variant-numeric:tabular-nums}
header{border-top:5px solid #097862}h1{font-size:clamp(28px,4vw,48px);letter-spacing:-.05em;margin:.4em 0}
h2{font-size:20px;margin:0 0 .4em}p{color:#46616a;margin:.5em 0 1em}section{background:white;border:1px solid #d5dfdf;border-radius:10px;padding:20px;margin:18px 0;overflow:auto}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(410px,100%),1fr));gap:22px}
.row{display:flex;flex-wrap:wrap;gap:12px;align-items:center}select,button{padding:.45em;border-radius:5px;background:white;border:1px solid #aebfc2;font:inherit;color:#123445;cursor:pointer}
select{max-width:100%;margin-left:.4em}button{color:#007361}input{accent-color:#007361;max-width:100%;width:320px}
table{width:100%;border-collapse:collapse;white-space:nowrap}td,th{text-align:right;padding:8px 11px;border-bottom:1px solid #e6ebeb}td:first-child,th:first-child{text-align:left}
th{font-size:13px;font-weight:600;background:#edf3f3;color:#42606a;position:sticky;top:0}svg{width:100%;display:block}
text{fill:#4a636b;font:13px system-ui}.scroll{overflow:auto;max-height:460px}#legend{margin-bottom:20px;font-weight:650}
#totals{font-weight:600;margin-top:12px}#stats{font-size:16px;margin:12px 0}#focus{scroll-margin:20px}
</style>
<header><h1>Olaf recognition experiment</h1>
<p>Identification (DIR) requires the correct recording and a reference offset within LOCALIZATION_WINDOW ms. The 8 ms column tests one hop.
False acceptance (FPIR) counts matches on unindexed audio. Processing failures are excluded from both rates.</p></header>
<section><h2>Full experiment</h2><div id="baseline"></div>
<p>Intervals use a 95% bootstrap grouped by recording. A dash indicates missing data or too few independent groups.
With zero false accepts, the upper limit uses the number of independent negative groups. Repeated distortions share a source.</p>
<h2>Index cost and query speed</h2><div id="cost"></div>
<p>Speed is audio seconds per CPU second for indexing and per elapsed second for queries. Each cell’s bar is relative to that column's maximum.</p></section>
<section><div class=row id="selectors"></div><div id="totals"></div></section>
<section><h2>Correct identification by condition</h2>
<p>Each point pools valid positive queries in the selection. Hover over points for exact rates. The horizontal axis lists recorded settings.</p>
<div class=row id="legend"></div><div class=grid id="plots"></div><div id="heat"></div></section>
<section id="focus"><h2>Detection and identification</h2>
<select id="group" aria-label="ROC condition"></select>
<p>Curves include only candidates returned by the binary. Earlier versions censor low scores. The slider explores a single condition without changing recorded results.</p>
<div class=grid><div id="roc"></div><div>
<label>Score cutoff <input id="cutoff" type=range min=0 step=1></label>
<div id="stats"></div><div id="residuals"></div></div></div></section>
<section><h2>Condition details</h2><p>Missed, wrong and misplaced count rejected positives, incorrect recordings and offset errors above the localization limit. Select a row’s curve to inspect its thresholds and residuals.</p><div class=scroll id="details"></div></section>
<script>
const [rows,points,intervals,indexes]=DATA_HERE;
const $=id=>document.getElementById(id);
const colors=['#006c60','#ba4c06','#2457b0','#86489a','#985527'];
const keys=['strategy','duration','kind','strength'];
const strategies=[...new Set(rows.map(r=>r.strategy))];
const color=s=>colors[strategies.indexOf(s)%colors.length];
const sum=(rs,f)=>rs.reduce((a,r)=>a+(f(r)||0),0);
const ratio=(a,b)=>b?a/b:null;
const pct=v=>v==null?'—':(100*v).toFixed(1)+'%';
const fmt=(n,d=1)=>n==null?'—':n.toFixed(d);
function el(parent,tag,text){
 const e=document.createElement(tag);if(text!=null)e.textContent=text;parent.append(e);return e
}
function table(container,headers,values,bars=false){
 const t=el(container,'table'),head=t.createTHead().insertRow();
 for(let title of headers)el(head,'th',title);
 const body=t.createTBody();
 const maxima=headers.map((_,i)=>values.reduce((a,row)=>Math.max(a,+row[i]||0),0));
 for(const row of values){
  const tr=body.insertRow();
  row.forEach((v,i)=>{
   const cell=tr.insertCell();
   if(v instanceof Node)cell.append(v);else cell.textContent=v??'—';
   if(i&&bars&&maxima[i]&&+v)cell.style.background='linear-gradient(to right,#cfeae4 '+100*v/maxima[i]+'%,transparent 0)';
  });
 }
}
const ci=a=>a?a.map(pct).join(' – '):'—';
const dir=rs=>ratio(sum(rs,r=>r.counts.tp),sum(rs,r=>r.positive));
const byStrategy=strategies.map(s=>rows.filter(r=>r.strategy===s));
table($('baseline'),['Preset','DIR','DIR interval','FPIR','FPIR interval','Negative groups','95% upper limit'],byStrategy.map(rs=>{
 const s=rs[0].strategy,i=intervals[s],fp=sum(rs,r=>r.counts.fp);
 return [s,pct(dir(rs)),ci(i.dir_ci),pct(ratio(fp,sum(rs,r=>r.negative))),ci(i.fpir_ci),i.negative_groups,
 pct(!fp&&i.negative_groups?1-Math.pow(.05,1/i.negative_groups):null)]
}));
table($('cost'),['Preset','Index MiB','Fingerprints/s','Index speed ×','Query speed ×'],byStrategy.map(rs=>{
 const s=rs[0].strategy,i=indexes[s]||{};
 return [s,fmt(i.bytes==null?null:i.bytes/1048576,2),fmt(ratio(i.fingerprints,i.audio_seconds)),
 fmt(ratio(i.audio_seconds,i.cpu_seconds)),fmt(ratio(1000*sum(rs,r=>r.audio_seconds),sum(rs,r=>r.wall_ms)))]
}),true);
function chart(parent,labels,series,marker){
 const svg=document.createElementNS('http://www.w3.org/2000/svg','svg');
 svg.setAttribute('viewBox','0 0 530 245');parent.append(svg);
 function draw(tag,attrs,label){
  const e=document.createElementNS(svg.namespaceURI,tag);
  for(const [k,v] of Object.entries(attrs))e.setAttribute(k,v);
  if(label!=null)e.textContent=label;svg.append(e);return e
 }
 const x=n=>55+442*n,y=n=>210-190*n;
 for(let i=0;i<=4;i++){
  const h=y(i/4);
  draw('line',{x1:55,x2:497,y1:h,y2:h,stroke:'#d7e3e3'});
  draw('text',{x:45,y:h+4,'text-anchor':'end'},25*i+'%');
 }
 labels.forEach((v,i)=>{
  if(i%Math.ceil(labels.length/8)===0)draw('text',{x:x(labels.length===1?.5:i/(labels.length-1)),y:232,'text-anchor':'middle'},v)
 });
 for(const [name,c,data] of series){
  draw('polyline',{points:data.map(([u,v])=>[x(u),y(v)].join(',')).join(' '),fill:'none',stroke:c,'stroke-width':2.5});
  data.forEach(([u,v,label],j)=>{
   if(marker==null||j===marker){
    const dot=draw('circle',{cx:x(u),cy:y(v),r:marker==null?3.5:6,fill:c});
    const title=document.createElementNS(svg.namespaceURI,'title');title.textContent=name+' · '+label+' · '+pct(v);dot.append(title);
   }
  });
 }
}
const controls=keys.map((k,i)=>{
 const select=el(el($('selectors'),'label',['Preset','Duration','Condition','Strength'][i]),'select');
 select.add(new Option('All',''));
 for(const v of [...new Set(rows.map(r=>String(r[k])))].sort((a,b)=>a.localeCompare(b,undefined,{numeric:true})))select.add(new Option(v,v));
 select.onchange=refresh;return select
});
let visible=[],curve=[];
function selectCurve(){
 const r=visible[$('group').selectedIndex];
 curve=r?points.filter(p=>keys.every(k=>String(p[k])===String(r[k]))):[];
 const slider=$('cutoff');slider.max=Math.max(0,curve.length-1);slider.disabled=curve.length<2;
 slider.value=Math.max(0,curve.findLastIndex(p=>p.fpr<=.01));
 $('residuals').replaceChildren();
 if(r){
  el($('residuals'),'p','Residuals for accepted correct identities at the recorded cutoff');
  table($('residuals'),['Absolute error','Median','p95'],[
   ['Tempo (%)',r.time_error_pct,1],['Pitch (cents)',r.pitch_error_cents,1],['Offset (ms)',r.offset_error,1000]
  ].map(([label,dist,m])=>[label,...['p50','p95'].map(k=>dist[k]==null?'—':fmt(m*dist[k],2))]));
 }
 plotCurve()
}
function plotCurve(){
 const i=+$('cutoff').value,p=curve[i],parent=$('roc');
 parent.replaceChildren();$('stats').textContent='';
 if(!p){el(parent,'p','A curve requires both positive and negative queries.');return}
 const series=[['Detection','#006c60','tpr'],['Identification','#ba4c06','dir']];
 for(const [title,c] of series)el(parent,'strong',title+'   ').style.color=c;
 chart(parent,['0%','25%','50%','75%','100%'],series.map(([name,c,key])=>[name,c,curve.map(u=>[u.fpr,u[key],u.threshold])]),i);
 el(parent,'p','Horizontal axis shows the false positive rate.');
 $('stats').textContent='Cutoff '+(i?Number(p.threshold).toPrecision(5):'above maximum')+' · Detection '+pct(p.tpr)+' · DIR '+pct(p.dir)+' · FPIR '+pct(p.fpr)
}
$('group').onchange=selectCurve;$('cutoff').oninput=plotCurve;
function refresh(){
 visible=rows.filter(r=>keys.every((k,i)=>!controls[i].value||controls[i].value===String(r[k])));
 for(const id of ['legend','plots','details','group','heat'])$(id).replaceChildren();
 const total=sum(visible,r=>r.queries),failed=sum(visible,r=>r.errors);
 $('totals').textContent=(total-failed)+' of '+total+' evaluations completed · '+failed+' errors · '+sum(visible,r=>r.positive)+' positives · '+sum(visible,r=>r.negative)+' negatives';
 const names=[...new Set(visible.map(r=>r.strategy))];
 for(const s of names)el($('legend'),'span','● '+s).style.color=color(s);
 function compare(title,rs,key){
  const labels=[...new Set(rs.map(r=>r[key]))].sort((a,b)=>a-b);
  if(!labels.length)return;
  const panel=el($('plots'),'div');el(panel,'strong',title);
  chart(panel,labels,names.map(s=>[s,color(s),labels.map((v,i)=>[labels.length===1?.5:i/(labels.length-1),
   dir(rs.filter(r=>r.strategy===s&&r[key]===v)),v]).filter(t=>t[1]!=null)]));
 }
 compare('Source duration (seconds)',visible,'duration');
 for(const kind of new Set(visible.map(r=>r.kind))){
  const subset=visible.filter(r=>r.kind===kind);
  if(subset.some(r=>Array.isArray(r.strength))){
   for(const s of names){
    const rs=subset.filter(r=>r.strategy===s&&Array.isArray(r.strength));
    if(!rs.length)continue;
    const axis=k=>[...new Set(rs.map(r=>r.strength[k]))].sort((a,b)=>a-b);
    el($('heat'),'h3',s+' · '+kind+' · pitch by tempo');
    const xs=axis(0);
    table($('heat'),['Pitch / tempo',...xs],axis(1).map(y=>[y,...xs.map(x=>{
     const v=dir(rs.filter(r=>r.strength[0]===x&&r.strength[1]===y)),tag=document.createElement('span');
     tag.textContent=pct(v);tag.style.padding='5px 12px';tag.style.background='rgba(0,145,111,'+(.45*v)+')';return tag
    })]));
   }
  }else if(kind!=='original')compare(kind+' · strength',subset,'strength');
 }
 table($('details'),['Preset','Sec','Condition','Strength','Valid','Errors','Missed','Wrong','Misplaced','DIR ≤8 ms','DIR ≤64 ms','DIR ≤100 ms','FPIR','AUC','p95 ms','ROC'],visible.map((r,i)=>{
  $('group').add(new Option([r.strategy,r.duration+' s',r.kind,r.strength].join(' · '),i));
  const b=document.createElement('button');b.textContent='Curve';
  b.onclick=()=>{$('group').selectedIndex=i;selectCurve();$('focus').scrollIntoView()};
  return [r.strategy,r.duration,r.kind,String(r.strength),r.queries-r.errors,r.errors,r.counts.fn||0,r.counts.wrong||0,r.counts.mislocalized||0,
   pct(r.dir_8ms),pct(r.dir_64ms),pct(r.dir_100ms),pct(r.fpir),fmt(r.auc,3),fmt(r.latency_ms.p95),b]
 }));
 const first=visible.findIndex(r=>r.strategy==='robust'&&r.kind==='speed'&&r.duration===20);
 if(first>=0)$('group').selectedIndex=first;
 selectCurve()
}
refresh();
</script></html>"""
