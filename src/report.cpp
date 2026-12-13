// ReconX — reports: HTML (interactive link graph + findings), JSON, Maltego MTGX/CSV, GraphML.
#include "report.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace report {

// ── graph ────────────────────────────────────────────────────────────────────
// "SAS  · Sweden" → "SAS": the name before the first " · ", " — " or " (b."
static std::string head_of(const std::string& v) {
    size_t e = std::string::npos;
    for (const char* c : {" \xc2\xb7", " \xe2\x80\x94", " (b."}) e = std::min(e, v.find(c));
    return str::trim(v.substr(0, e));
}

static std::string kind_type(const std::string& kind, const std::string& target) {
    if (kind.size() > 1 && kind[0] == '@') return kind.substr(1);   // a node type given directly (case board pivots)
    static const std::map<std::string, std::string> M = {{"username", "username"}, {"email", "email"}, {"phone", "phone"},
                                                         {"domain", "domain"}, {"harvester", "domain"}, {"ip", "ip"},
                                                         {"url", "url"}, {"image", "file"}, {"geolocate", "file"},
                                                         {"crypto", "wallet"}, {"amass", "domain"}, {"reconng", "domain"}, {"satview", "phrase"}, {"dorks", "phrase"}, {"web", "phrase"}, {"discord", "discord"}, {"minecraft", "minecraft"}, {"mcserver", "server"}, {"breaches", "email"},
                                                         {"name", "person"}, {"wireshark", "file"}, {"company", "org"}, {"sanctions", "person"},
                                                         {"mailheader", "file"}, {"docmeta", "file"}, {"activity", "username"}, {"aircraft", "aircraft"},
                                                         {"ship", "vessel"}, {"plate", "vehicle"}, {"wigle", "wifi"},
                                                         {"typo", "domain"}, {"hash", "file"}, {"favicon", "domain"}};
    if (kind == "wayback") return target.find('/') == std::string::npos ? "domain" : "url";
    if (kind == "shodan" || kind == "censys" || kind == "nmap" || kind == "darkweb" || kind == "spiderfoot" || kind == "hibp" ||
        kind == "holehe" || kind == "eyes" || kind == "phunter" || kind == "ghosttrack" || kind == "osintgram" || kind == "threat" || kind == "asn" || kind == "pgp" || kind == "tor" || kind == "cve") {
        std::string d = mod::detect(target);
        if (d == "email" || d == "ip" || d == "domain" || d == "username" || d == "phone") return d;
        return d == "url" ? "url" : "phrase";
    }
    auto it = M.find(kind);
    return it == M.end() ? "phrase" : it->second;
}

struct Builder {
    Graph g;
    std::map<std::string, size_t> idx;
    std::set<std::string> edge_seen;
    std::string node(const std::string& type, const std::string& label, const std::string& url = "") {
        std::string l = str::trim(label);
        if (l.empty()) return "";
        std::string id = type + ":" + str::lower(l);
        if (!idx.count(id)) {
            idx[id] = g.nodes.size();
            g.nodes.push_back({id, type, l, url});
        } else if (!url.empty() && g.nodes[idx[id]].url.empty())
            g.nodes[idx[id]].url = url;
        return id;
    }
    void edge(const std::string& a, const std::string& b, const std::string& label) {
        if (a.empty() || b.empty() || a == b) return;
        std::string k = a + "\x1f" + b;
        if (edge_seen.count(k)) return;
        edge_seen.insert(k);
        g.edges.push_back({a, b, label});
    }
};

std::string type_of(const std::string& kind, const std::string& target) { return kind_type(kind, target); }

Graph build_graph(const std::vector<ResultPtr>& results, const std::vector<Link>& links) {
    Builder B;
    for (auto& r : results) {
        std::string root = B.node(kind_type(r->kind, r->target), r->target);
        int added = 0;
        for (auto& f : r->findings) {
            if (added > 160) break;
            const std::string &k = f.key, &v = f.value;
            std::string n, lbl = k;
            if ((k == "Email" || k == "GitHub email" || k == "Commit email") && mod::is_email(v)) n = B.node("email", str::lower(v));
            else if (r->kind == "username" && f.hit && !f.url.empty() && f.section == "Profile probes") n = B.node("account", k, f.url), lbl = "account";
            else if (k == "Website" || k == "Social") n = B.node("url", v, f.url);
            else if ((k == "A" || k == "AAAA") && mod::is_ip(v)) n = B.node("ip", v), lbl = k + " record";
            else if (k == "IP") n = B.node("ip", str::split(v, ' ')[0]), lbl = "resolves";
            else if (k == "sub") n = B.node("dns", str::split(v, ' ')[0]), lbl = "subdomain";
            else if (k == "MX") { auto p = str::split(v, ' '); n = B.node("dns", p.back()), lbl = "MX"; }
            else if (k == "NS") n = B.node("dns", v), lbl = "NS";
            else if (k == "Reverse DNS" && v != "none") n = B.node("dns", str::split(v, ',')[0]), lbl = "PTR";
            else if (k == "Hostname") n = B.node("dns", v), lbl = "hostname";
            else if (k == "Twitter / X" || k == "Linked username") n = B.node("username", v), lbl = k;
            else if (str::starts(k, "Proof: ")) n = B.node("username", v), lbl = k.substr(7) + " proof";
            else if (k == "GitHub name" || k == "Keybase name" || k == "Display name") n = B.node("person", v), lbl = "name";
            else if (k == "Phone") n = B.node("phone", v);
            else if (k == "Tracking ID") n = B.node("phrase", v), lbl = "tracking ID";
            else if (k == "CVE") n = B.node("cve", v), lbl = "vulnerable";
            else if (k == "Stealer infection" || k == "Victim post") n = B.node("exposure", v), lbl = k;
            else if ((k == "Coordinates" || k == "GPS") && f.hit) n = B.node("location", v, f.url), lbl = "located";
            else if ((k == "GitHub location" || k == "Keybase location" || k == "City" || k == "Country") && f.hit) n = B.node("location", v), lbl = "location";
            else if (k == "Organisation" || k == "ISP") n = B.node("org", v), lbl = k;
            else if (k == "ASN") n = B.node("org", v), lbl = "ASN";
            else if (k == "Domain" && r->kind == "wireshark") n = B.node("dns", str::split(v, ' ')[0]), lbl = "DNS query";
            else if (k == "SNI") n = B.node("dns", str::split(v, ' ')[0]), lbl = "TLS SNI";
            else if (k == "Server IP" && mod::is_ip(str::split(v, ' ')[0])) n = B.node("ip", str::split(v, ' ')[0]), lbl = "hosted on";
            else if (k == "Hosted by" || k == "Operator") n = B.node("org", v), lbl = k == "Operator" ? "operator" : "hosted by";
            else if ((k == "Server location" || k == "Region") && v.size() < 60) n = B.node("location", v), lbl = "location";
            else if (k == "Name" && f.hit && r->kind == "hitta") n = B.node("person", v), lbl = "person";
            else if (k == "Listed to" && f.hit) n = B.node("person", v), lbl = "listed to";
            else if ((k == "CEO" || k == "Founder" || k == "Chairperson" || k == "Director") && v.size() < 80) n = B.node("person", v, f.url), lbl = str::lower(k);
            else if (k == "Headquarters" && v.size() < 120) n = B.node("location", v), lbl = "headquarters";
            else if ((k == "Parent" || k == "Ultimate parent" || k == "Owned by") && v.size() < 120) n = B.node("org", v, f.url), lbl = "owned by";
            else if (k == "Subsidiary" && v.size() < 120) n = B.node("org", v, f.url), lbl = "subsidiary";
            else if ((k == "Registered owner" || k == "Airline") && v.size() < 120) n = B.node("org", head_of(v), f.url), lbl = "operated by";
            else if (k == "Sender IP" && mod::is_ip(v)) n = B.node("ip", v), lbl = "sent from";
            else if ((k == "Author" || k == "Last modified by" || k == "Edited by" || k == "Windows user") && v.size() < 80) n = B.node("person", v), lbl = str::lower(k);
            else if (k == "Company" && v.size() < 120) n = B.node("org", v), lbl = "company";
            else if ((k == "PEP" || k == "MATCH") && f.hit) n = B.node("exposure", head_of(v), f.url), lbl = k == "PEP" ? "public office" : "sanctioned";
            else if (k == "Malware families") n = B.node("exposure", v), lbl = "malware";
            else if (k == "Position" && (r->kind == "aircraft" || r->kind == "ship")) n = B.node("location", v, f.url), lbl = "seen at";
            else if (k == "Subdomain" && r->kind == "wayback") n = B.node("dns", str::split(v, ' ')[0]), lbl = "archived";
            if (!n.empty()) {
                B.edge(root, n, lbl);
                added++;
            }
        }
    }
    for (auto& l : links) {
        std::string a = B.node(kind_type(l.from_kind, l.from), l.from), b = B.node(kind_type(l.to_kind, l.to), l.to);
        B.edge(a, b, l.label);
    }
    return B.g;
}

// ── HTML ─────────────────────────────────────────────────────────────────────
static const char* HTML_HEAD = R"OMNI(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ReconX report</title>
<style>
:root{--bg:#0b0709;--panel:#140d11;--panel2:#1a1116;--line:#2e1c26;--teal:#ff79b0;--white:#fff2f7;--text:#e2d4dc;--dim:#967a8a;--ok:#8ce86e;--warn:#ffd278;--bad:#ff566e}
*{box-sizing:border-box}html,body{margin:0;background:var(--bg);color:var(--text);font:14px/1.45 "Segoe UI",Inter,system-ui,sans-serif}
a{color:var(--teal);text-decoration:none}a:hover{text-decoration:underline}
header{display:flex;align-items:center;gap:18px;padding:22px 32px;border-bottom:1px solid var(--line);background:linear-gradient(180deg,#1a0d14,#0b0709)}
header h1{margin:0;font-size:22px;letter-spacing:.18em;color:var(--white)}header h1 span{color:var(--teal)}
header .meta{color:var(--dim);font-size:12.5px}
.stats{display:flex;gap:10px;margin-left:auto;flex-wrap:wrap}
.stat{background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:8px 14px;min-width:92px}
.stat b{display:block;font-size:20px;color:var(--white)}.stat small{color:var(--dim);font-size:11px;text-transform:uppercase;letter-spacing:.08em}
nav{display:flex;gap:4px;padding:0 32px;border-bottom:1px solid var(--line);background:var(--panel)}
nav button{background:none;border:0;color:var(--dim);padding:12px 16px;font:inherit;cursor:pointer;border-bottom:2px solid transparent}
nav button.on{color:var(--white);border-color:var(--teal)}
main{padding:24px 32px}
.tab{display:none}.tab.on{display:block}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(320px,1fr));gap:14px}
.card{background:var(--panel);border:1px solid var(--line);border-radius:12px;padding:14px 16px}
.card h3{margin:0 0 8px;font-size:12px;letter-spacing:.12em;text-transform:uppercase;color:var(--teal)}
.card li{margin:3px 0;word-break:break-all}.card ul{margin:0;padding-left:18px}
#graphwrap{position:relative;height:calc(100vh - 230px);min-height:480px;background:radial-gradient(circle at 50% 40%,#0f1821,#090c10);border:1px solid var(--line);border-radius:12px;overflow:hidden}
#graph{width:100%;height:100%;display:block;cursor:grab}
#legend{position:absolute;left:12px;top:12px;background:#0b1016cc;border:1px solid var(--line);border-radius:10px;padding:8px 12px;font-size:12px}
#legend div{display:flex;align-items:center;gap:8px;margin:2px 0}#legend i{width:10px;height:10px;border-radius:50%;display:inline-block}
#tip{position:absolute;pointer-events:none;background:#0b1016f0;border:1px solid var(--teal);border-radius:8px;padding:6px 10px;font-size:12px;color:var(--white);display:none;max-width:420px;word-break:break-all}
#ghelp{position:absolute;right:12px;bottom:10px;color:var(--dim);font-size:11.5px}
.toolbar{display:flex;gap:10px;margin-bottom:14px;align-items:center}
.toolbar input{flex:1;background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:10px 14px;color:var(--white);font:inherit;outline:none}
.toolbar input:focus{border-color:var(--teal)}
.toolbar label{color:var(--dim);font-size:13px;white-space:nowrap}
details.res{background:var(--panel);border:1px solid var(--line);border-radius:12px;margin-bottom:10px;overflow:hidden}
details.res summary{cursor:pointer;padding:12px 16px;display:flex;gap:12px;align-items:center;list-style:none}
details.res summary::-webkit-details-marker{display:none}
.badge{font-size:11px;padding:2px 8px;border-radius:20px;background:#0c2a27;color:var(--teal);border:1px solid #11463f;text-transform:uppercase;letter-spacing:.06em}
.av{width:30px;height:30px;border-radius:50%;object-fit:cover;flex:0 0 auto;border:1px solid var(--line)}
.tgt{color:var(--white);font-weight:600;word-break:break-all}.hits{margin-left:auto;color:var(--ok);font-size:12.5px;white-space:nowrap}
table{width:100%;border-collapse:collapse;font-size:13px}
td{padding:6px 16px;border-top:1px solid var(--line);vertical-align:top;word-break:break-word}
td.k{color:var(--dim);width:220px}tr.sec td{color:var(--teal);font-size:11.5px;letter-spacing:.12em;text-transform:uppercase;background:var(--panel2)}
tr.hit td.v{color:var(--ok)}tr.hit td.v a{color:var(--ok)}
.bad{color:var(--bad)!important}
footer{color:var(--dim);font-size:12px;padding:20px 32px;border-top:1px solid var(--line)}
</style></head><body>
<header>
<svg width="48" height="48" viewBox="0 0 48 48"><defs><linearGradient id="g" x1="0" y1="1" x2="0" y2="0"><stop offset="0" stop-color="#d63478"/><stop offset=".55" stop-color="#ff8cbe"/><stop offset="1" stop-color="#ffd7e6"/></linearGradient><path id="p" d="M0 0C-9-5-10.5-16-4.5-21L0-17.5 4.5-21C10.5-16 9-5 0 0Z" fill="url(#g)"/></defs><g transform="translate(24 25)"><use href="#p"/><use href="#p" transform="rotate(72)"/><use href="#p" transform="rotate(144)"/><use href="#p" transform="rotate(216)"/><use href="#p" transform="rotate(288)"/><circle r="6.2" fill="#1a0b12" stroke="#ffd278" stroke-width="2"/><circle r="2.6" fill="#ff79b0"/><circle cx="1.6" cy="-1.8" r="1.1" fill="#fff"/></g></svg>
<div><h1>OMNI<span>SIGHT</span></h1><div class="meta" id="meta"></div></div>
<div class="stats" id="stats"></div>
</header>
<nav><button class="on" data-t="ov">Overview</button><button data-t="gr">Link graph</button><button data-t="rs">All findings</button></nav>
<main>
<section class="tab on" id="ov"><div class="grid" id="cards"></div></section>
<section class="tab" id="gr"><div id="graphwrap"><canvas id="graph"></canvas><div id="legend"></div><div id="tip"></div><div id="ghelp">drag nodes · scroll to zoom · drag background to pan · click a node to focus · double-click a node opens its link · double-click background re-fits</div></div></section>
<section class="tab" id="rs"><div class="toolbar"><input id="q" placeholder="Filter findings… (key, value, URL)"><label><input type="checkbox" id="onlyhits"> hits only</label></div><div id="results"></div></section>
</main>
<footer>Generated by ReconX · Sherlock (MIT) + Maigret (MIT) + Consensus-OSINT (GPL-3.0) checks · verify every finding · lawful, ethical use only.</footer>
<script>
const DATA = )OMNI";

static const char* HTML_TAIL = R"OMNI(;
const $=s=>document.querySelector(s),esc=s=>String(s??"").replace(/[&<>"']/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
const COL={email:"#ff79b0",username:"#f6f8fa",account:"#8fe3d4",domain:"#5aa9ff",dns:"#3d7fc4",ip:"#ffbe46",url:"#b8c2cf",phone:"#ff8fb1",person:"#ffffff",location:"#5adc78",org:"#c792ea",phrase:"#7c8696",cve:"#ff5f5f",exposure:"#ff5f5f",wallet:"#f7931a",file:"#9aa5b1"};
document.querySelectorAll("nav button").forEach(b=>b.onclick=()=>{document.querySelectorAll("nav button,.tab").forEach(x=>x.classList.remove("on"));b.classList.add("on");$("#"+b.dataset.t).classList.add("on");if(b.dataset.t=="gr")G.start()});
$("#meta").textContent="Report · "+DATA.generated+" · "+DATA.results.length+" searches";
const hits=DATA.results.reduce((a,r)=>a+r.hits,0);
$("#stats").innerHTML=[["Searches",DATA.results.length],["Hits",hits],["Nodes",DATA.graph.nodes.length],["Links",DATA.graph.edges.length]].map(([k,v])=>`<div class="stat"><b>${v}</b><small>${k}</small></div>`).join("");
// overview cards: group hit findings by key family
const fam={};const add=(k,v)=>{(fam[k]=fam[k]||new Set()).add(v)};
for(const r of DATA.results)for(const f of r.findings){if(!f.hit)continue;
 let k=r.type=="username"&&f.section=="Profile probes"?"Accounts":/email/i.test(f.key)?"Emails":/name/i.test(f.key)?"Names":/CVE/.test(f.key)?"Vulnerabilities":/Stealer|Victim|Infected|Employees/.test(f.key)?"Exposure":/GPS|Coordinates|City|Country|location/i.test(f.key)?"Locations":/port|\/tcp|\/udp/i.test(f.key)?"Services":"Other hits";
 add(k,f.url&&k=="Accounts"?`<a href="${esc(f.url)}" target="_blank">${esc(f.key)}</a>`:(f.url?`<a href="${esc(f.url)}" target="_blank">${esc(f.key)}: ${esc(f.value)}</a>`:`${esc(f.key)}: ${esc(f.value)}`))}
const order=["Names","Emails","Accounts","Locations","Services","Vulnerabilities","Exposure","Other hits"];
$("#cards").innerHTML=order.filter(k=>fam[k]).map(k=>`<div class="card"><h3>${k} · ${fam[k].size}</h3><ul>${[...fam[k]].slice(0,60).map(x=>`<li class="${k=="Exposure"||k=="Vulnerabilities"?"bad":""}">${x}</li>`).join("")}</ul></div>`).join("")||'<div class="card">No hits recorded.</div>';
// findings
function renderResults(){const q=$("#q").value.toLowerCase(),oh=$("#onlyhits").checked;
 $("#results").innerHTML=DATA.results.map((r,i)=>{let sec=null,rows="";for(const f of r.findings){if(oh&&!f.hit)continue;const hay=(f.key+" "+f.value+" "+f.url).toLowerCase();if(q&&!hay.includes(q))continue;
  if(f.section!==sec){sec=f.section;rows+=`<tr class="sec"><td colspan="2">${esc(sec||"—")}</td></tr>`}
  const v=f.url&&/^https?:/.test(f.url)?`<a href="${esc(f.url)}" target="_blank">${esc(f.value)}</a>`:esc(f.value);
  rows+=`<tr class="${f.hit?"hit":""}"><td class="k">${esc(f.key)}</td><td class="v ${/CVE|Stealer|Victim/.test(f.key)?"bad":""}">${v}</td></tr>`}
  if(!rows&&(q||oh))return"";return`<details class="res" ${i<3||q?"open":""}><summary>${r.avatar?`<img class="av" src="${r.avatar}" alt="" title="picture from ${esc(r.avatar_from||"")}">`:""}<span class="badge">${esc(r.type)}</span><span class="tgt">${esc(r.target)}</span><span class="hits">${r.hits} hits · ${esc(r.time.replace("T"," "))}</span></summary><table>${rows}</table></details>`}).join("")}
$("#q").oninput=renderResults;$("#onlyhits").onchange=renderResults;renderResults();
// legend
const used=[...new Set(DATA.graph.nodes.map(n=>n.type))];$("#legend").innerHTML=used.map(t=>`<div><i style="background:${COL[t]||"#888"}"></i>${t}</div>`).join("");
// force graph
const G=(()=>{const cv=$("#graph"),ctx=cv.getContext("2d"),tip=$("#tip");let W,H,started=false,scale=1,ox=0,oy=0,drag=null,pan=null,focus=null,alpha=1,user=false;
 const N=DATA.graph.nodes.map((n,i)=>({...n,x:Math.cos(i)*200*Math.random(),y:Math.sin(i)*200*Math.random(),vx:0,vy:0,deg:0})),id={};N.forEach(n=>id[n.id]=n);
 const E=DATA.graph.edges.map(e=>({a:id[e.from],b:id[e.to],label:e.label})).filter(e=>e.a&&e.b);E.forEach(e=>{e.a.deg++;e.b.deg++});
 const nb=n=>new Set(E.filter(e=>e.a==n||e.b==n).flatMap(e=>[e.a,e.b]));
 function size(){const r=cv.getBoundingClientRect();W=cv.width=r.width*devicePixelRatio;H=cv.height=r.height*devicePixelRatio}
 function step(){if(alpha<0.005)return;for(let i=0;i<N.length;i++){const a=N[i];for(let j=i+1;j<N.length;j++){const b=N[j];let dx=a.x-b.x,dy=a.y-b.y,d2=dx*dx+dy*dy+0.01;if(d2>250000)continue;const f=900/d2;a.vx+=dx*f;a.vy+=dy*f;b.vx-=dx*f;b.vy-=dy*f}}
  for(const e of E){const dx=e.b.x-e.a.x,dy=e.b.y-e.a.y,d=Math.sqrt(dx*dx+dy*dy)||1,f=(d-70)*0.02;e.a.vx+=dx/d*f;e.a.vy+=dy/d*f;e.b.vx-=dx/d*f;e.b.vy-=dy/d*f}
  for(const n of N){n.vx-=n.x*0.012;n.vy-=n.y*0.012;if(n!==drag){n.x+=n.vx*alpha;n.y+=n.vy*alpha}n.vx*=0.6;n.vy*=0.6}alpha*=0.992}
 function draw(){ctx.setTransform(1,0,0,1,0,0);ctx.clearRect(0,0,W,H);ctx.setTransform(scale*devicePixelRatio,0,0,scale*devicePixelRatio,W/2+ox,H/2+oy);
  const F=focus?nb(focus):null;ctx.lineWidth=1/scale;
  for(const e of E){const on=!F||(F.has(e.a)&&F.has(e.b)&&(e.a==focus||e.b==focus));ctx.strokeStyle=on?"rgba(255,121,176,.38)":"rgba(120,130,150,.06)";ctx.beginPath();ctx.moveTo(e.a.x,e.a.y);ctx.lineTo(e.b.x,e.b.y);ctx.stroke()}
  for(const n of N){const on=!F||F.has(n),r=4+Math.min(10,Math.sqrt(n.deg)*2);ctx.globalAlpha=on?1:.15;ctx.fillStyle=COL[n.type]||"#888";ctx.beginPath();ctx.arc(n.x,n.y,r,0,7);ctx.fill();
   if(n.deg>2||n==focus||(F&&F.has(n))||scale>1.6){ctx.fillStyle="#cdd4de";ctx.font=`${11/scale}px Segoe UI`;ctx.fillText(n.label.length>34?n.label.slice(0,33)+"…":n.label,n.x+r+3,n.y+3)}}ctx.globalAlpha=1}
 function fit(){if(user||!N.length||!W)return;let x0=1e9,y0=1e9,x1=-1e9,y1=-1e9;for(const n of N){x0=Math.min(x0,n.x);y0=Math.min(y0,n.y);x1=Math.max(x1,n.x);y1=Math.max(y1,n.y)}
  const pw=W/devicePixelRatio-120,ph=H/devicePixelRatio-80;scale=Math.max(.2,Math.min(2.2,pw/Math.max(1,x1-x0),ph/Math.max(1,y1-y0)));ox=-(x0+x1)/2*scale*devicePixelRatio;oy=-(y0+y1)/2*scale*devicePixelRatio}
 function loop(){step();fit();draw();requestAnimationFrame(loop)}
 const toW=(cx,cy)=>{const r=cv.getBoundingClientRect();return[((cx-r.left)*devicePixelRatio-W/2-ox)/(scale*devicePixelRatio),((cy-r.top)*devicePixelRatio-H/2-oy)/(scale*devicePixelRatio)]};
 const hit=(x,y)=>N.find(n=>{const r=4+Math.min(10,Math.sqrt(n.deg)*2)+3;return(n.x-x)**2+(n.y-y)**2<r*r});
 cv.onmousedown=e=>{const[x,y]=toW(e.clientX,e.clientY),n=hit(x,y);if(n){drag=n;alpha=Math.max(alpha,.3)}else pan=[e.clientX,e.clientY,ox,oy];user=true};
 window.onmouseup=e=>{if(drag&&!drag.moved){focus=focus==drag?null:drag}if(drag)drag.moved=false;drag=null;pan=null};
 cv.onmousemove=e=>{const[x,y]=toW(e.clientX,e.clientY);if(drag){drag.x=x;drag.y=y;drag.moved=true;return}if(pan){ox=pan[2]+(e.clientX-pan[0])*devicePixelRatio;oy=pan[3]+(e.clientY-pan[1])*devicePixelRatio;return}
  const n=hit(x,y);if(n){const r=cv.parentNode.getBoundingClientRect();tip.style.display="block";tip.style.left=(e.clientX-r.left+14)+"px";tip.style.top=(e.clientY-r.top+10)+"px";tip.innerHTML=`<b>${esc(n.type)}</b><br>${esc(n.label)}${n.url?"<br><span style='color:#7c8696'>"+esc(n.url)+"</span>":""}`}else tip.style.display="none"};
 cv.ondblclick=e=>{const[x,y]=toW(e.clientX,e.clientY),n=hit(x,y);if(n&&n.url&&/^https?:/.test(n.url))window.open(n.url,"_blank")};
 cv.onwheel=e=>{e.preventDefault();user=true;scale=Math.max(.2,Math.min(5,scale*(e.deltaY<0?1.12:.89)))};
 window.onresize=()=>{if(started)size()};cv.addEventListener('dblclick',e=>{if(!hit(...toW(e.clientX,e.clientY))){user=false}});
 return{start(){if(started)return;started=true;size();for(let i=0;i<300;i++)step();loop()}}})();
</script></body></html>
)OMNI";

static std::string safe_json(const json& j) {
    std::string s = j.dump(-1, ' ', false, json::error_handler_t::replace);
    return str::replace_all(s, "</", "<\\/");
}

static json graph_json(const Graph& g) {
    json n = json::array(), e = json::array();
    for (auto& x : g.nodes) n.push_back({{"id", x.id}, {"type", x.type}, {"label", x.label}, {"url", x.url}});
    for (auto& x : g.edges) e.push_back({{"from", x.from}, {"to", x.to}, {"label", x.label}});
    return {{"nodes", n}, {"edges", e}};
}

std::pair<std::string, std::string> save(const std::vector<ResultPtr>& results, const std::vector<Link>& links, const std::string& dir) {
    fsx::mkdirs(dir);
    std::string stamp = str::now_stamp();
    std::string base = fsx::join(dir, "reconx_" + stamp);
    json res = json::array();
    for (auto& r : results) res.push_back(r->to_json());
    json lk = json::array();
    for (auto& l : links) lk.push_back({{"from_type", l.from_kind}, {"from", l.from}, {"to_type", l.to_kind}, {"to", l.to}, {"via", l.label}});
    Graph g = build_graph(results, links);
    json data = {{"tool", "ReconX"}, {"generated", str::now_iso()}, {"results", res}, {"links", lk}, {"graph", graph_json(g)}};
    fsx::write(base + ".json", data.dump(2, ' ', false, json::error_handler_t::replace));
    fsx::write(base + ".html", std::string(HTML_HEAD) + safe_json(data) + HTML_TAIL);
    return {base + ".html", base + ".json"};
}

// ── Maltego / GraphML ────────────────────────────────────────────────────────
static std::string xesc(const std::string& s) {
    std::string o;
    for (unsigned char ch : s) {
        if (ch == '&') o += "&amp;";
        else if (ch == '<') o += "&lt;";
        else if (ch == '>') o += "&gt;";
        else if (ch == '"') o += "&quot;";
        else if (ch < 0x20 && ch != '\t') o += ' ';
        else o += (char)ch;
    }
    return o;
}

struct MType { const char* type; const char* prop; const char* display; };
static MType maltego_type(const std::string& t) {
    static const std::map<std::string, MType> M = {
        {"email", {"maltego.EmailAddress", "email", "Email Address"}},
        {"domain", {"maltego.Domain", "fqdn", "Domain Name"}},
        {"dns", {"maltego.DNSName", "fqdn", "DNS Name"}},
        {"ip", {"maltego.IPv4Address", "ipv4-address", "IP Address"}},
        {"username", {"maltego.Alias", "alias", "Alias"}},
        {"phone", {"maltego.PhoneNumber", "phonenumber", "Phone Number"}},
        {"url", {"maltego.URL", "url", "URL"}},
        {"account", {"maltego.URL", "url", "URL"}},
        {"person", {"maltego.Person", "person.fullname", "Full Name"}},
        {"location", {"maltego.Location", "location.name", "Name"}},
        {"org", {"maltego.Organization", "title", "Name"}},
    };
    auto it = M.find(t);
    return it == M.end() ? MType{"maltego.Phrase", "text", "Text"} : it->second;
}

static std::string node_value(const Node& n) {
    if (n.type == "account" && !n.url.empty()) return n.url;
    return n.label;
}

// minimal ZIP writer (stored, no compression) for the .mtgx container
static unsigned crc32(const std::string& d) {
    static unsigned T[256];
    static bool init = false;
    if (!init) {
        for (unsigned i = 0; i < 256; i++) {
            unsigned c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            T[i] = c;
        }
        init = true;
    }
    unsigned c = 0xFFFFFFFFu;
    for (unsigned char ch : d) c = T[(c ^ ch) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
static void le16(std::string& o, unsigned v) { o += (char)(v & 0xFF); o += (char)((v >> 8) & 0xFF); }
static void le32(std::string& o, unsigned v) { le16(o, v & 0xFFFF); le16(o, v >> 16); }
static std::string zip_store(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out, central;
    for (auto& f : files) {
        unsigned crc = crc32(f.second), off = (unsigned)out.size(), sz = (unsigned)f.second.size();
        le32(out, 0x04034b50); le16(out, 20); le16(out, 0x0800); le16(out, 0); le16(out, 0); le16(out, 0x21);
        le32(out, crc); le32(out, sz); le32(out, sz); le16(out, (unsigned)f.first.size()); le16(out, 0);
        out += f.first + f.second;
        le32(central, 0x02014b50); le16(central, 20); le16(central, 20); le16(central, 0x0800); le16(central, 0); le16(central, 0);
        le16(central, 0x21); le32(central, crc); le32(central, sz); le32(central, sz); le16(central, (unsigned)f.first.size());
        le16(central, 0); le16(central, 0); le16(central, 0); le16(central, 0); le32(central, 0); le32(central, off);
        central += f.first;
    }
    unsigned cd_off = (unsigned)out.size();
    out += central;
    le32(out, 0x06054b50); le16(out, 0); le16(out, 0); le16(out, (unsigned)files.size()); le16(out, (unsigned)files.size());
    le32(out, (unsigned)central.size()); le32(out, cd_off); le16(out, 0);
    return out;
}

std::vector<std::string> export_maltego(const std::vector<ResultPtr>& results, const std::vector<Link>& links, const std::string& dir) {
    Graph g = build_graph(results, links);
    std::string stamp = str::now_stamp();
    std::string folder = fsx::join(dir, "maltego_" + stamp);
    fsx::mkdirs(folder);
    std::map<std::string, size_t> pos;
    for (size_t i = 0; i < g.nodes.size(); i++) pos[g.nodes[i].id] = i;

    // 1. MTGX (Maltego graph file)
    std::string mg = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                     "<graphml xmlns=\"http://graphml.graphdrawing.org/xmlns\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
                     "xsi:schemaLocation=\"http://graphml.graphdrawing.org/xmlns http://graphml.graphdrawing.org/xmlns/1.0/graphml.xsd\">\n"
                     "  <key for=\"graphml\" id=\"d0\"><data key=\"d0\"/></key>\n"
                     "  <key attr.name=\"MaltegoEntity\" for=\"node\" id=\"d1\"/>\n"
                     "  <key attr.name=\"EntityRenderer\" for=\"node\" id=\"d2\"/>\n"
                     "  <key attr.name=\"MaltegoLink\" for=\"edge\" id=\"d3\"/>\n"
                     "  <key attr.name=\"LinkRenderer\" for=\"edge\" id=\"d4\"/>\n"
                     "  <graph edgedefault=\"directed\" id=\"G\">\n";
    for (size_t i = 0; i < g.nodes.size(); i++) {
        auto& n = g.nodes[i];
        MType t = maltego_type(n.type);
        mg += "    <node id=\"n" + std::to_string(i) + "\">\n      <data key=\"d1\">\n        <mtg:MaltegoEntity xmlns:mtg=\"http://maltego.paterva.com/xml/mtgx\" type=\"" +
              std::string(t.type) + "\">\n          <mtg:Properties>\n            <mtg:Property displayName=\"" + t.display +
              "\" hidden=\"false\" name=\"" + t.prop + "\" nullable=\"true\" readonly=\"false\" type=\"string\">\n              <mtg:Value>" +
              xesc(node_value(n)) + "</mtg:Value>\n            </mtg:Property>\n";
        if (n.type == "account")
            mg += "            <mtg:Property displayName=\"Title\" hidden=\"false\" name=\"title\" nullable=\"true\" readonly=\"false\" type=\"string\">\n              <mtg:Value>" +
                  xesc(n.label) + "</mtg:Value>\n            </mtg:Property>\n";
        mg += "          </mtg:Properties>\n        </mtg:MaltegoEntity>\n      </data>\n    </node>\n";
    }
    for (size_t i = 0; i < g.edges.size(); i++) {
        auto& e = g.edges[i];
        mg += "    <edge id=\"e" + std::to_string(i) + "\" source=\"n" + std::to_string(pos[e.from]) + "\" target=\"n" + std::to_string(pos[e.to]) +
              "\">\n      <data key=\"d3\">\n        <mtg:MaltegoLink xmlns:mtg=\"http://maltego.paterva.com/xml/mtgx\" type=\"maltego.link.manual-link\">\n"
              "          <mtg:Properties>\n            <mtg:Property displayName=\"Label\" hidden=\"false\" name=\"maltego.link.manual.type\" nullable=\"true\" readonly=\"false\" type=\"string\">\n"
              "              <mtg:Value>" + xesc(e.label) + "</mtg:Value>\n            </mtg:Property>\n          </mtg:Properties>\n"
              "        </mtg:MaltegoLink>\n      </data>\n    </edge>\n";
    }
    mg += "  </graph>\n</graphml>\n";
    std::string version = "#ReconX export\nmaltego.client.version=4.3.0\nmaltego.client.subtitle=\nmaltego.pandora.version=1.4.2\nmaltego.mtgx.version=1.0\n";
    std::string mtgx = fsx::join(folder, "reconx_" + stamp + ".mtgx");
    fsx::write(mtgx, zip_store({{"version.properties", version}, {"Graphs/Graph1.graphml", mg}, {"Graphs/Graph1.properties", "#Graph properties\n"}}));

    // 2. plain GraphML (Gephi, yEd, Cytoscape, Maltego "import graph")
    std::string gm = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<graphml xmlns=\"http://graphml.graphdrawing.org/xmlns\">\n"
                     "  <key id=\"type\" for=\"node\" attr.name=\"type\" attr.type=\"string\"/>\n"
                     "  <key id=\"label\" for=\"node\" attr.name=\"label\" attr.type=\"string\"/>\n"
                     "  <key id=\"url\" for=\"node\" attr.name=\"url\" attr.type=\"string\"/>\n"
                     "  <key id=\"elabel\" for=\"edge\" attr.name=\"label\" attr.type=\"string\"/>\n  <graph edgedefault=\"directed\">\n";
    for (size_t i = 0; i < g.nodes.size(); i++)
        gm += "    <node id=\"n" + std::to_string(i) + "\"><data key=\"type\">" + xesc(g.nodes[i].type) + "</data><data key=\"label\">" +
              xesc(g.nodes[i].label) + "</data><data key=\"url\">" + xesc(g.nodes[i].url) + "</data></node>\n";
    for (auto& e : g.edges)
        gm += "    <edge source=\"n" + std::to_string(pos[e.from]) + "\" target=\"n" + std::to_string(pos[e.to]) + "\"><data key=\"elabel\">" +
              xesc(e.label) + "</data></edge>\n";
    gm += "  </graph>\n</graphml>\n";
    std::string graphml = fsx::join(folder, "reconx_" + stamp + ".graphml");
    fsx::write(graphml, gm);

    // 3. one CSV per entity-type pair (Maltego: Import → Import Graph from Table)
    std::map<std::string, std::string> tables;
    auto csv = [](const std::string& s) { return "\"" + str::replace_all(s, "\"", "\"\"") + "\""; };
    for (auto& e : g.edges) {
        auto& a = g.nodes[pos[e.from]];
        auto& b = g.nodes[pos[e.to]];
        std::string ta = std::string(maltego_type(a.type).type).substr(8), tb = std::string(maltego_type(b.type).type).substr(8);
        std::string fname = ta + "_to_" + tb + ".csv";
        auto& t = tables[fname];
        if (t.empty()) t = csv(ta) + "," + csv(tb) + ",\"Link\"\r\n";
        t += csv(node_value(a)) + "," + csv(node_value(b)) + "," + csv(e.label) + "\r\n";
    }
    for (auto& t : tables) fsx::write(fsx::join(folder, t.first), "\xEF\xBB\xBF" + t.second);
    fsx::write(fsx::join(folder, "README.txt"),
               "ReconX -> Maltego export\r\n\r\n"
               "1. " + fsx::basename(mtgx) + "  - open directly in Maltego (File > Open).\r\n"
               "2. *_to_*.csv - Maltego: Import > Import Graph from Table. Map column 1 and 2 to the entity types in the file name,\r\n"
               "   and link column 1 -> column 2 (column 3 is the link label).\r\n"
               "3. " + fsx::basename(graphml) + " - standard GraphML for Gephi, yEd, Cytoscape.\r\n\r\n" +
               std::to_string(g.nodes.size()) + " entities, " + std::to_string(g.edges.size()) + " links.\r\n");
    return {mtgx, graphml, folder};
}

}  // namespace report
