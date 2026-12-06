// OMNISIGHT v2 — the desktop app's page. Served by gui.cpp; %%TOKEN%% and %%VERSION%% are filled in.
#pragma once
static const char GUI_PAGE[] = R"OMNIPAGE(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>OMNISIGHT</title>
<link rel="icon" href="/icon.png">
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
:root{
  --bg:#110910; --panel:#1a0f17; --panel2:#221420; --line:#33202d; --line2:#4a2e40;
  --text:#ecdde5; --dim:#a08394; --faint:#6e5262; --acc:#ff79b0; --acc2:#ffa8cc; --accbg:rgba(255,121,176,.12);
  --ok:#8ce86e; --okbg:rgba(140,232,110,.10); --warn:#ffd278; --bad:#ff566e;
  --mono:"Cascadia Mono","Cascadia Code",Consolas,monospace;
}
*{box-sizing:border-box}
html,body{margin:0;height:100%;background:var(--bg);color:var(--text);font:14px/1.45 "Segoe UI Variable Text","Segoe UI",system-ui,sans-serif;overflow:hidden}
button{font:inherit;color:inherit}
a{color:var(--acc2);text-decoration:none;cursor:pointer}
a:hover{text-decoration:underline}
::-webkit-scrollbar{width:10px;height:10px}::-webkit-scrollbar-thumb{background:var(--line2);border-radius:6px;border:2px solid var(--bg)}::-webkit-scrollbar-track{background:transparent}
#app{display:grid;grid-template-columns:248px 1fr;height:100vh}
/* sidebar */
#side{background:var(--panel);border-right:1px solid var(--line);display:flex;flex-direction:column;min-height:0}
.brand{display:flex;gap:12px;align-items:center;padding:18px 18px 14px}
.brand img{width:40px;height:40px;border-radius:10px}
.brand b{display:block;font-size:17px;letter-spacing:.14em}
.brand small{color:var(--dim);font-size:12px}
nav{flex:1;overflow:auto;padding:4px 10px 10px}
.navh{color:var(--faint);font-size:11px;font-weight:600;letter-spacing:.12em;text-transform:uppercase;margin:14px 10px 4px}
.nb{display:flex;align-items:center;gap:10px;width:100%;text-align:left;background:none;border:0;border-radius:8px;padding:7px 10px;cursor:pointer;color:var(--text)}
.nb:hover{background:var(--panel2)}
.nb.on{background:var(--accbg);color:var(--acc2)}
.nb .ic{width:18px;text-align:center;color:var(--acc);flex:none}
.nb .sub{margin-left:auto;color:var(--faint);font-size:12px}
.nb.big{font-weight:600;padding:10px}
.foot{border-top:1px solid var(--line);padding:12px 18px;color:var(--dim);font-size:12px;display:grid;gap:3px}
.foot .upd{color:var(--ok)}
/* main */
main{display:flex;flex-direction:column;min-width:0;min-height:0}
#bar{display:flex;gap:10px;align-items:center;padding:14px 22px;border-bottom:1px solid var(--line);background:linear-gradient(180deg,#170c14,#120a10)}
#chip{flex:none;background:var(--accbg);color:var(--acc2);border:1px solid #5a2a44;border-radius:999px;padding:6px 12px;font-size:13px;font-weight:600;cursor:pointer;white-space:nowrap}
#q{flex:1;min-width:0;background:var(--panel);border:1px solid var(--line2);border-radius:10px;padding:11px 14px;color:var(--text);font-size:15px;outline:none}
#q:focus{border-color:var(--acc)}
.btn{background:var(--panel2);border:1px solid var(--line2);border-radius:9px;padding:9px 15px;cursor:pointer;white-space:nowrap}
.btn:hover{border-color:var(--acc)}
.btn.primary{background:var(--acc);color:#2a0b1c;border-color:var(--acc);font-weight:700}
.btn.primary:hover{background:var(--acc2)}
.btn.danger{border-color:#6b2633;color:#ff9aa9}
.btn.sm{padding:5px 10px;font-size:13px}
.btn:disabled{opacity:.45;cursor:default}
#views{flex:1;overflow:auto;min-height:0}
.view{display:none;padding:22px 26px 40px;max-width:1280px}
.view.on{display:block}
h1{font-size:22px;margin:0 0 4px}
h2{font-size:18px;margin:0}
.muted{color:var(--dim)}
.card{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:18px 20px;margin-bottom:16px}
.row{display:flex;gap:12px;align-items:center;flex-wrap:wrap}
.spacer{flex:1}
/* home */
.hero{display:flex;gap:26px;align-items:center;padding:26px 28px}
.hero img{width:96px;height:96px;border-radius:22px}
.hero h1{font-size:28px;letter-spacing:.12em}
.stats{display:grid;grid-template-columns:repeat(4,1fr);gap:12px;margin-bottom:16px}
.stat{background:var(--panel);border:1px solid var(--line);border-radius:12px;padding:14px 16px}
.stat b{display:block;font-size:22px;color:var(--acc2)}
.stat span{color:var(--dim);font-size:12px}
.chips{display:flex;flex-wrap:wrap;gap:8px}
.ex{background:var(--panel2);border:1px solid var(--line2);border-radius:999px;padding:6px 12px;cursor:pointer;font-size:13px}
.ex:hover{border-color:var(--acc);color:var(--acc2)}
.ex i{font-style:normal;color:var(--faint);margin-left:6px}
.grid3{display:grid;grid-template-columns:repeat(auto-fill,minmax(230px,1fr));gap:10px}
.mod{background:var(--panel2);border:1px solid var(--line);border-radius:12px;padding:12px 14px;cursor:pointer;text-align:left}
.mod:hover{border-color:var(--acc)}
.mod b{display:block}.mod span{color:var(--dim);font-size:12.5px}
/* progress */
.prog{display:flex;gap:14px;align-items:center}
.spin{width:22px;height:22px;border:3px solid var(--line2);border-top-color:var(--acc);border-radius:50%;animation:sp 0.8s linear infinite;flex:none}
@keyframes sp{to{transform:rotate(360deg)}}
.log{background:#0b0609;border:1px solid var(--line);border-radius:10px;font:12.5px/1.5 var(--mono);color:#cdb9c4;padding:10px 12px;height:300px;overflow:auto;white-space:pre-wrap;word-break:break-word;margin-top:14px}
details summary{cursor:pointer;color:var(--dim);margin-top:10px}
/* results */
.rhead{display:flex;gap:18px;align-items:center}
.av{width:84px;height:84px;border-radius:16px;object-fit:cover;border:1px solid var(--line2);background:#000;flex:none}
.kind{color:var(--acc);font-size:11px;font-weight:700;letter-spacing:.14em;text-transform:uppercase}
.hits{color:var(--ok);font-weight:700}
.sec{margin-top:16px}
.sec h3{font-size:12px;letter-spacing:.12em;text-transform:uppercase;color:var(--acc2);margin:0 0 6px;display:flex;gap:8px;align-items:center}
.sec h3 small{color:var(--faint);letter-spacing:0;text-transform:none;font-weight:400}
table.f{width:100%;border-collapse:collapse}
table.f td{padding:5px 8px;border-top:1px solid #26161f;vertical-align:top}
table.f td.k{color:var(--dim);width:220px;max-width:220px;word-break:break-word}
table.f td.v{word-break:break-word}
table.f tr.hit td.v{color:var(--ok)}
table.f tr.hit td.k:before{content:"● ";color:var(--ok)}
.note{color:var(--warn);font-size:13px;margin:4px 0 0 8px}
.more{margin-top:6px}
.prof{display:grid;grid-template-columns:repeat(auto-fill,minmax(280px,1fr));gap:12px}
.pbox{background:var(--panel2);border:1px solid var(--line);border-radius:12px;padding:12px 14px}
.pbox h4{margin:0 0 6px;font-size:12px;letter-spacing:.12em;text-transform:uppercase;color:var(--acc2)}
.pbox div{font-size:13px;word-break:break-word;padding:2px 0}
.ent{display:flex;flex-wrap:wrap;gap:8px;margin-top:8px}
.entc{background:var(--panel2);border:1px solid var(--line2);border-radius:10px;padding:6px 10px;font-size:13px;cursor:pointer}
.entc:hover,.entc.on{border-color:var(--acc)}
.entc small{color:var(--faint);margin-left:6px}
.entc b{color:var(--ok);margin-left:6px}
.toolbar{display:flex;gap:8px;flex-wrap:wrap;margin:0 0 16px}
.err{color:var(--bad)}
/* lists */
table.list{width:100%;border-collapse:collapse}
table.list th{text-align:left;color:var(--faint);font-weight:600;font-size:12px;padding:6px 8px;border-bottom:1px solid var(--line)}
table.list td{padding:8px;border-bottom:1px solid #26161f}
table.list tr.click{cursor:pointer}
table.list tr.click:hover td{background:var(--panel2)}
.tool{background:var(--panel2);border:1px solid var(--line);border-radius:12px;padding:12px 14px;display:flex;flex-direction:column;gap:4px}
.tool b{display:flex;gap:8px;align-items:center}
.tool .tag{font-size:10.5px;border:1px solid var(--line2);border-radius:6px;padding:0 5px;color:var(--dim)}
.tool p{margin:0;color:var(--dim);font-size:12.5px}
.gchip{background:var(--panel2);border:1px solid var(--line2);border-radius:999px;padding:4px 11px;cursor:pointer;font-size:12.5px}
.gchip.on,.gchip:hover{border-color:var(--acc);color:var(--acc2)}
.gchip small{color:var(--faint);margin-left:4px}
input.t,select.t{background:var(--panel2);border:1px solid var(--line2);border-radius:8px;padding:8px 10px;color:var(--text);outline:none;font:inherit}
input.t:focus,select.t:focus{border-color:var(--acc)}
.form{display:grid;grid-template-columns:240px 1fr;gap:10px 18px;align-items:center}
.form label{color:var(--dim)}
.form .help{grid-column:2;color:var(--faint);font-size:12px;margin-top:-6px}
.sw{position:relative;width:42px;height:24px;display:inline-block}
.sw input{opacity:0;width:0;height:0}
.sw span{position:absolute;inset:0;background:var(--line2);border-radius:99px;cursor:pointer;transition:.15s}
.sw span:before{content:"";position:absolute;width:18px;height:18px;left:3px;top:3px;background:#fff;border-radius:50%;transition:.15s}
.sw input:checked+span{background:var(--acc)}
.sw input:checked+span:before{transform:translateX(18px)}
/* graph */
#gwrap{position:relative;height:calc(100vh - 210px);min-height:420px;background:#0b0609;border:1px solid var(--line);border-radius:14px;overflow:hidden}
#gcv{width:100%;height:100%;display:block;cursor:grab}
#glegend{position:absolute;left:12px;top:10px;display:flex;flex-wrap:wrap;gap:10px;font-size:12px;color:var(--dim);pointer-events:none}
#glegend i{display:inline-block;width:10px;height:10px;border-radius:50%;margin-right:5px;vertical-align:-1px}
/* modal + toast */
#modal{position:fixed;inset:0;background:rgba(5,2,4,.66);display:none;align-items:center;justify-content:center;z-index:10}
#modal.on{display:flex}
#modal .box{background:var(--panel);border:1px solid var(--line2);border-radius:16px;padding:22px 24px;width:min(560px,92vw);box-shadow:0 20px 60px rgba(0,0,0,.6)}
#modal .box p{white-space:pre-wrap;margin:0 0 14px}
#modal input{width:100%;margin-bottom:14px}
#toast{position:fixed;right:22px;bottom:22px;background:var(--panel2);border:1px solid var(--line2);border-radius:12px;padding:12px 16px;max-width:460px;display:none;z-index:11;box-shadow:0 10px 30px rgba(0,0,0,.5)}
#toast.on{display:block}
.warnline{color:var(--warn);font-size:12.5px;margin-top:10px}
</style>
</head>
<body>
<div id="app">
  <aside id="side">
    <div class="brand"><img src="/icon.png" alt=""><div><b>OMNISIGHT</b><small>v%%VERSION%% · OSINT</small></div></div>
    <nav id="nav"></nav>
    <div class="foot" id="foot"></div>
  </aside>
  <main>
    <header id="bar">
      <button id="chip" title="Change what kind of search runs">Search everything</button>
      <input id="q" autocomplete="off" spellcheck="false" placeholder="Username, email, phone, domain, IP, URL, wallet, file or full name">
      <button class="btn" id="pick" hidden>Browse…</button>
      <button class="btn primary" id="go">Search</button>
    </header>
    <div id="views">
      <section class="view on" id="v-home"></section>
      <section class="view" id="v-run"></section>
      <section class="view" id="v-results"></section>
      <section class="view" id="v-graph"></section>
      <section class="view" id="v-library"></section>
      <section class="view" id="v-tools"></section>
      <section class="view" id="v-settings"></section>
    </div>
  </main>
</div>
<div id="modal"><div class="box"><div class="kind" id="mkind">Question</div><p id="mtext"></p><input class="t" id="minput"><div class="row" id="mbtns"></div></div></div>
<div id="toast"></div>
<script>
"use strict";
const TOKEN = "%%TOKEN%%";
const $ = s => document.querySelector(s);
const esc = s => String(s ?? "").replace(/[&<>"']/g, c => ({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
async function api(path, body, method) {
  const opt = {method: method || (body !== undefined ? "POST" : "GET"), headers: {"X-Omni-Token": TOKEN}};
  if (body !== undefined) { opt.headers["Content-Type"] = "application/json"; opt.body = JSON.stringify(body); }
  const r = await fetch("/api/" + path, opt);
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw new Error(j.error || ("HTTP " + r.status));
  return j;
}
let toastT = 0;
function toast(msg, ms) {
  const t = $("#toast"); t.innerHTML = msg; t.classList.add("on");
  clearTimeout(toastT); toastT = setTimeout(() => t.classList.remove("on"), ms || 4200);
}
function openLink(u) {
  if (!u) return;
  if (u.startsWith("omnisight://")) {
    const rest = u.slice(12), i = rest.indexOf("/");
    const kind = i < 0 ? rest : rest.slice(0, i), target = i < 0 ? "" : decodeURIComponent(rest.slice(i + 1));
    setMode(kind); $("#q").value = target; if (target) run(); else $("#q").focus();
    return;
  }
  api("open", {target: u}).catch(e => toast(esc(e.message)));
}
document.addEventListener("click", e => {
  const a = e.target.closest("[data-href]");
  if (a) { e.preventDefault(); openLink(a.dataset.href); }
});

// ── modules and modes ───────────────────────────────────────────────────────
const CORE = ["username","email","phone","domain","ip","url","image","crypto","dorks","hitta","hibp","holehe","eyes","phunter","ghosttrack","web"];
const RECON = ["harvester","spiderfoot","nmap","wireshark","shodan","censys","darkweb","geolocate","amass","reconng","livemap","holmes","osintgram"];
const ICON = {bot:"✿",username:"@",email:"✉",phone:"☎",domain:"◎",ip:"⌖",url:"⛓",image:"▣",crypto:"₿",dorks:"⌕",hitta:"⌂",web:"⚲",
  harvester:"⚘",censys:"◈",hibp:"⚠",holehe:"✉",eyes:"◐",phunter:"☏",ghosttrack:"⌖",holmes:"⌕",osintgram:"▣",amass:"⌬",reconng:"⚙",livemap:"◉",godseye:"◉",satview:"◎",spiderfoot:"✺",nmap:"⇶",wireshark:"≋",shodan:"◉",darkweb:"☾",geolocate:"⚑"};
const HINT = {bot:"Username, email, phone, domain, IP, URL, wallet, file or full name",
  username:"Username, e.g. torvalds", email:"Email address", phone:"Phone number with country code, e.g. +44 20 7946 0958",
  domain:"Domain, e.g. example.com", ip:"IPv4 or IPv6 address", url:"URL or hostname", image:"Image path or image URL — or Browse…",
  crypto:"BTC or ETH wallet address", dorks:"Domain, name or keyword", hitta:"Swedish full name, optionally  Name, Town", web:"Search query",
  harvester:"Domain", spiderfoot:"Domain, IP, email, username or name", nmap:"Host or IP you are authorised to scan",
  wireshark:".pcap / .pcapng path — or Browse…, or type  live", shodan:"IP address or domain", censys:"IP address, domain or certificate SHA-256", darkweb:"Email, domain, username, IP or keyword",
  geolocate:"Image path / URL, or  lat, lon", hibp:"Email, domain, latest — or p to check a password", holehe:"Email address",
  eyes:"Email address", phunter:"Phone number with +country code", ghosttrack:"IP address, phone, username — or  me",
  holmes:"Optional target — Mr.Holmes opens in its own window", osintgram:"Optional Instagram username — opens in your browser", amass:"Domain", reconng:"Domain",
  livemap:"Place or  lat, lon  — a snapshot here; the interactive map runs in the console"};
const PICK = {image:"image", geolocate:"image", wireshark:"pcap"};
let INFO = {modules: []}, MODE = "bot", VIEW = "home";
const modName = k => k === "bot" ? "Search everything" : ((INFO.modules.find(m => m.key === k) || {}).name || k);
const modDesc = k => (INFO.modules.find(m => m.key === k) || {}).desc || "";

function setMode(k) {
  MODE = k;
  $("#chip").textContent = (ICON[k] || "") + "  " + modName(k);
  $("#q").placeholder = HINT[k] || "";
  $("#pick").hidden = !PICK[k];
  document.querySelectorAll(".nb[data-mode]").forEach(b => b.classList.toggle("on", b.dataset.mode === k && (VIEW === "home" || VIEW === "run")));
}
$("#chip").onclick = () => { setMode("bot"); $("#q").focus(); };
$("#pick").onclick = async () => {
  const r = await api("pick", {mode: PICK[MODE]}).catch(e => ({}));
  if (r.path) { $("#q").value = r.path; $("#q").focus(); }
};
$("#q").addEventListener("keydown", e => { if (e.key === "Enter") run(); });
$("#go").onclick = () => run();

function show(v) {
  VIEW = v;
  document.querySelectorAll(".view").forEach(s => s.classList.toggle("on", s.id === "v-" + v));
  document.querySelectorAll(".nb[data-view]").forEach(b => b.classList.toggle("on", b.dataset.view === v));
  document.querySelectorAll(".nb[data-mode]").forEach(b => b.classList.toggle("on", b.dataset.mode === MODE && (v === "home" || v === "run")));
  $("#views").scrollTop = 0;
  if (v === "results") renderSession();
  if (v === "graph") renderGraph();
  if (v === "library") renderLibrary();
  if (v === "tools") renderTools();
  if (v === "settings") renderSettings();
}

function buildNav() {
  const b = (attr, val, ic, label, sub, cls) =>
    `<button class="nb ${cls||""}" ${attr}="${val}"><span class="ic">${ic}</span>${esc(label)}${sub ? `<span class="sub" id="${sub}"></span>` : ""}</button>`;
  let h = b("data-mode", "bot", "✿", "Search everything", "", "big");
  h += `<div class="navh">Core search</div>` + CORE.map(k => b("data-mode", k, ICON[k], modName(k))).join("");
  h += `<div class="navh">Recon arsenal</div>` + RECON.map(k => b("data-mode", k, ICON[k], modName(k))).join("");
  h += `<div class="navh">Session</div>` + b("data-view", "results", "☰", "Results", "n-res") + b("data-view", "graph", "⌬", "Link graph") +
       `<div class="navh">More</div>` + b("data-view", "library", "▤", "Tool library", "n-lib") + b("data-view", "tools", "⚙", "External tools") +
       b("data-view", "settings", "☷", "Settings");
  $("#nav").innerHTML = h;
  document.querySelectorAll(".nb[data-mode]").forEach(x => x.onclick = () => {
    setMode(x.dataset.mode);
    if (VIEW !== "run" || !JOB.running) show(LAST ? "run" : "home");
    $("#q").focus();
  });
  document.querySelectorAll(".nb[data-view]").forEach(x => x.onclick = () => show(x.dataset.view));
}

function renderFoot() {
  const f = [];
  if (INFO.update_ready) f.push(`<span class="upd">v${esc(INFO.update_ready)} ready — restart to use it</span>`);
  f.push(`Public IP ${esc(INFO.ip || "…")}`);
  f.push(`Proxy ${INFO.proxy ? "on" : "off"} · Shodan key ${INFO.shodan ? "set" : "none"}`);
  f.push(`Lookup DB ${esc(INFO.db_built || "")}`);
  $("#foot").innerHTML = f.map(x => `<div>${x}</div>`).join("");
  const nr = $("#n-res"); if (nr) nr.textContent = INFO.results || "";
  const nl = $("#n-lib"); if (nl) nl.textContent = INFO.tools ? INFO.tools.toLocaleString() : "";
}

function renderHome() {
  const ex = [["torvalds","username"],["someone@protonmail.com","email"],["+44 20 7946 0958","phone"],["github.com","domain"],
              ["1.1.1.1","IP"],["https://example.com","website"]];
  const mods = [...CORE, ...RECON].map(k => `<button class="mod" data-pick="${k}"><b>${ICON[k]}  ${esc(modName(k))}</b><span>${esc(modDesc(k))}</span></button>`).join("");
  $("#v-home").innerHTML = `
    <div class="card hero"><img src="/icon.png" alt=""><div>
      <h1>OMNISIGHT</h1>
      <div class="muted">Type anything at the top. The bot works out what it is, runs every matching source, follows the new leads it finds and gives you one merged profile with a link graph.</div>
      <div class="warnline">Verify every finding. Lawful, ethical use only — scan only what you are authorised to test.</div>
    </div></div>
    <div class="stats">
      <div class="stat"><b>${((INFO.sherlock||0)+(INFO.maigret||0)).toLocaleString()}</b><span>Sherlock + Maigret sites</span></div>
      <div class="stat"><b>${(INFO.consensus||0).toLocaleString()}</b><span>Consensus checks</span></div>
      <div class="stat"><b>${(INFO.tools||0).toLocaleString()}</b><span>Tools in the library</span></div>
      <div class="stat"><b>${INFO.modules.length}</b><span>Modules</span></div>
    </div>
    <div class="card"><div class="kind" style="margin-bottom:10px">Try a search</div><div class="chips">
      ${ex.map(e => `<span class="ex" data-ex="${esc(e[0])}">${esc(e[0])}<i>${e[1]}</i></span>`).join("")}
    </div></div>
    <div class="card"><div class="kind" style="margin-bottom:10px">Or pick a module</div><div class="grid3">${mods}</div></div>`;
  document.querySelectorAll("[data-ex]").forEach(x => x.onclick = () => { setMode("bot"); $("#q").value = x.dataset.ex; run(); });
  document.querySelectorAll("[data-pick]").forEach(x => x.onclick = () => { setMode(x.dataset.pick); $("#q").focus(); });
}

// ── running a search ────────────────────────────────────────────────────────
let JOB = {running: false}, LAST = null, since = 0, pollT = 0, asked = "";
async function run() {
  const target = $("#q").value.trim();
  if (!target) { $("#q").focus(); return; }
  if (JOB.running) { toast("A search is already running — stop it first."); return; }
  try {
    await api("run", {kind: MODE, target});
  } catch (e) { toast(esc(e.message)); return; }
  since = 0; asked = "";
  JOB = {running: true, kind: MODE, target, log: [], status: "Starting…", elapsed: 0};
  LAST = null;
  show("run"); renderRun(); poll();
}
async function poll() {
  clearTimeout(pollT);
  let j;
  try { j = await api("job?since=" + since); } catch (e) { pollT = setTimeout(poll, 1000); return; }
  since = j.next;
  JOB.log.push(...j.log);
  Object.assign(JOB, {running: j.running, status: j.status, elapsed: j.elapsed, kind: j.kind, target: j.target});
  if (j.asking && j.question && asked !== j.question) { asked = j.question; ask(j.question); }
  if (!j.asking && $("#modal").classList.contains("on")) closeModal();
  if (j.running) { updateRun(); pollT = setTimeout(poll, 400); return; }
  closeModal();
  LAST = {kind: j.kind, target: j.target, results: j.results || [], bot: j.bot, error: j.error, log: JOB.log, elapsed: j.elapsed};
  refreshInfo();
  if (VIEW === "run") renderLast();
}
function fmtTime(s) { s = Math.round(s || 0); return s < 60 ? s + "s" : Math.floor(s / 60) + "m " + (s % 60) + "s"; }
function renderRun() {
  $("#v-run").innerHTML = `
    <div class="card">
      <div class="prog"><div class="spin"></div><div style="flex:1;min-width:0">
        <div class="kind">${esc(modName(JOB.kind))}</div>
        <h2 style="word-break:break-all">${esc(JOB.target)}</h2>
        <div class="muted" id="rstatus"></div></div>
        <button class="btn danger" id="stop">Stop</button></div>
      <div class="log" id="rlog"></div>
    </div>`;
  $("#stop").onclick = () => { api("cancel", {}); $("#stop").disabled = true; $("#stop").textContent = "Stopping…"; };
  updateRun();
}
function updateRun() {
  const st = $("#rstatus"), lg = $("#rlog");
  if (!st || !lg) return;
  st.textContent = (JOB.status || "Working") + "  ·  " + fmtTime(JOB.elapsed);
  const stick = lg.scrollTop + lg.clientHeight >= lg.scrollHeight - 30;
  lg.textContent = JOB.log.slice(-1500).join("\n");
  if (stick) lg.scrollTop = lg.scrollHeight;
}

// ── a question from a module ────────────────────────────────────────────────
function ask(q) {
  const yn = /\[(y\/N|Y\/n)\]/.exec(q);
  $("#mkind").textContent = modName(JOB.kind) + " asks";
  $("#mtext").textContent = q.replace(/\s*\[(y\/N|Y\/n)\]\s*$/, "");
  const inp = $("#minput"), btns = $("#mbtns");
  inp.style.display = yn ? "none" : "";
  inp.value = "";
  const send = t => { api("answer", {text: t}); closeModal(); };
  if (yn) {
    btns.innerHTML = `<button class="btn primary" id="m-y">Yes</button><button class="btn" id="m-n">No</button><span class="spacer"></span><button class="btn danger" id="m-c">Stop search</button>`;
    $("#m-y").onclick = () => send("y"); $("#m-n").onclick = () => send("n");
  } else {
    btns.innerHTML = `<button class="btn primary" id="m-ok">OK</button><button class="btn" id="m-skip">Default</button><span class="spacer"></span><button class="btn danger" id="m-c">Stop search</button>`;
    $("#m-ok").onclick = () => send(inp.value); $("#m-skip").onclick = () => send("");
    inp.onkeydown = e => { if (e.key === "Enter") send(inp.value); };
  }
  $("#m-c").onclick = () => { api("cancel", {}); closeModal(); };
  $("#modal").classList.add("on");
  if (!yn) setTimeout(() => inp.focus(), 30);
}
function closeModal() { $("#modal").classList.remove("on"); }

// ── results ─────────────────────────────────────────────────────────────────
function resultCard(r, opts) {
  opts = opts || {};
  const secs = [], by = {};
  for (const f of r.findings || []) {
    const s = f.section || "Findings";
    if (!by[s]) { by[s] = {name: s, rows: [], notes: []}; secs.push(by[s]); }
    by[s].rows.push(f);
  }
  for (const n of r.notes || []) {
    const s = n.section || "Findings";
    if (!by[s]) { by[s] = {name: s, rows: [], notes: []}; secs.push(by[s]); }
    by[s].notes.push(n.text);
  }
  const id = "r" + r.index;
  let h = `<div class="card" id="${id}"><div class="rhead">`;
  if (r.avatar) h += `<img class="av" src="${esc(r.avatar)}" alt="" title="${esc(r.avatar_from ? "Picture from " + r.avatar_from : "")}">`;
  h += `<div style="flex:1;min-width:0"><div class="kind">${esc(r.title || r.type)}</div><h2 style="word-break:break-all">${esc(r.target)}</h2>
        <div class="muted"><span class="hits">${r.hits} hits</span> · ${(r.findings||[]).length} findings · ${esc((r.time||"").replace("T"," "))}${r.avatar_from ? " · picture from " + esc(r.avatar_from) : ""}</div></div>
        <label class="muted row" style="gap:8px;font-size:13px"><span class="sw"><input type="checkbox" class="onlyhits"><span></span></span>Hits only</label></div>`;
  if (!secs.length) h += `<div class="muted" style="margin-top:12px">No findings.</div>`;
  for (const s of secs) {
    const nh = s.rows.filter(x => x.hit).length;
    h += `<div class="sec" data-hits="${nh}"><h3>${esc(s.name)} <small>${s.rows.length}${nh ? " · " + nh + " hits" : ""}</small></h3>`;
    if (s.rows.length) {
      h += `<table class="f">`;
      s.rows.forEach((f, i) => {
        const v = f.url ? `<a data-href="${esc(f.url)}" title="${esc(f.url)}">${esc(f.value)}</a>` : esc(f.value);
        h += `<tr class="${f.hit ? "hit" : ""}${i >= 60 ? " extra" : ""}" ${i >= 60 ? 'style="display:none"' : ""}><td class="k">${esc(f.key)}</td><td class="v">${v}</td></tr>`;
      });
      h += `</table>`;
      if (s.rows.length > 60) h += `<button class="btn sm more">Show all ${s.rows.length}</button>`;
    }
    for (const n of s.notes) h += `<div class="note">${esc(n)}</div>`;
    h += `</div>`;
  }
  return h + `</div>`;
}
function wireCards(root) {
  root.querySelectorAll(".more").forEach(b => b.onclick = () => {
    b.previousElementSibling.querySelectorAll("tr.extra").forEach(t => t.style.display = ""); b.remove();
  });
  root.querySelectorAll(".onlyhits").forEach(c => c.onchange = () => {
    const card = c.closest(".card");
    card.querySelectorAll("table.f tr").forEach(t => t.classList.toggle("hidehit", c.checked && !t.classList.contains("hit")));
    card.querySelectorAll("table.f tr").forEach(t => { if (c.checked) t.style.display = t.classList.contains("hit") ? "" : "none"; else t.style.display = t.classList.contains("extra") ? "none" : ""; });
    card.querySelectorAll(".sec").forEach(s => s.style.display = c.checked && s.dataset.hits === "0" ? "none" : "");
  });
}
function sessionToolbar() {
  return `<div class="toolbar"><button class="btn" data-act="report">Save HTML report</button><button class="btn" data-act="maltego">Export to Maltego</button>
          <button class="btn" data-act="graph">Link graph</button></div>`;
}
function wireToolbar(root) {
  root.querySelectorAll("[data-act]").forEach(b => b.onclick = async () => {
    const a = b.dataset.act;
    if (a === "graph") return show("graph");
    b.disabled = true;
    try {
      if (a === "report") {
        const r = await api("report", {});
        toast(`Report saved.<br><span class="muted">${esc(r.html)}</span>`, 6000);
        openLink(r.html);
      } else {
        const r = await api("maltego", {});
        toast(`Maltego export written:<br><span class="muted">${r.files.map(esc).join("<br>")}</span>`, 8000);
        if (r.files[2]) openLink(r.files[2]);
      }
    } catch (e) { toast(esc(e.message)); }
    b.disabled = false;
  });
}
function renderLast() {
  const L = LAST, v = $("#v-run");
  if (!L) return;
  let h = `<div class="row" style="margin-bottom:14px"><div><div class="kind">${esc(modName(L.kind))} · finished in ${fmtTime(L.elapsed)}</div>
           <h1 style="word-break:break-all">${esc(L.target)}</h1></div></div>`;
  if (L.error) h += `<div class="card ${L.error.startsWith("Error") ? "err" : ""}">${esc(L.error)}</div>`;
  h += sessionToolbar();
  if (L.bot && L.bot.entities) {
    const P = L.bot.profile || {}, order = ["Names","Usernames","Emails","Phones","Locations","Accounts","Websites","Domains","IPs","Services","Vulnerabilities","Exposure","Wallets","Files"];
    const keys = order.filter(k => P[k] && P[k].length).concat(Object.keys(P).filter(k => !order.includes(k)));
    const hits = L.bot.entities.reduce((a, e) => a + e.hits, 0);
    h += `<div class="card"><div class="row"><div><div class="kind">Merged profile</div><h2>${L.bot.entities.length} identifiers · <span class="hits">${hits} hits</span></h2></div></div>`;
    if (keys.length) h += `<div class="prof" style="margin-top:14px">` + keys.map(k => `<div class="pbox"><h4>${esc(k)} · ${P[k].length}</h4>` +
      P[k].slice(0, 40).map(x => { const m = /(https?:\/\/\S+)/.exec(x); return `<div>${m ? esc(x.slice(0, m.index)) + `<a data-href="${esc(m[1])}">${esc(m[1])}</a>` : esc(x)}</div>`; }).join("") +
      (P[k].length > 40 ? `<div class="muted">+ ${P[k].length - 40} more</div>` : "") + `</div>`).join("") + `</div>`;
    h += `<div class="kind" style="margin-top:16px">Identifiers investigated</div><div class="ent">` +
      L.bot.entities.map(e => `<span class="entc" data-ent="${e.id}">${esc(e.value)}<small>${esc(e.kind)}${e.via ? " · via " + esc(e.via) : ""}</small><b>${e.hits || ""}</b></span>`).join("") + `</div></div>`;
  }
  h += `<div id="rcards">` + L.results.map(r => resultCard(r)).join("") + `</div>`;
  if (!L.results.length && !L.error) h += `<div class="card muted">Nothing came back.</div>`;
  h += `<details><summary>Search log (${L.log.length} lines)</summary><div class="log">${esc(L.log.join("\n"))}</div></details>`;
  v.innerHTML = h;
  wireCards(v); wireToolbar(v);
  v.querySelectorAll("[data-ent]").forEach(x => x.onclick = () => {
    const e = L.bot.entities.find(z => String(z.id) === x.dataset.ent);
    if (!e || !e.results.length) return;
    const r = L.results[e.results[0]];
    const card = r && document.getElementById("r" + r.index);
    if (card) card.scrollIntoView({behavior: "smooth", block: "start"});
  });
}

async function renderSession() {
  const v = $("#v-results");
  v.innerHTML = `<div class="muted">Loading…</div>`;
  const s = await api("session");
  const R = s.results;
  let h = `<div class="row" style="margin-bottom:14px"><div><h1>Session results</h1><div class="muted">${R.length} searches this session · ${R.reduce((a, r) => a + r.hits, 0)} hits</div></div>
           <span class="spacer"></span><button class="btn danger" id="clr" ${R.length ? "" : "disabled"}>Clear session</button></div>`;
  if (!R.length) { v.innerHTML = h + `<div class="card muted">No searches yet. Type a target at the top.</div>`; return; }
  h += sessionToolbar();
  h += `<div class="card" style="padding:8px 12px"><table class="list"><tr><th>#</th><th>Module</th><th>Target</th><th>Hits</th><th>Time</th></tr>` +
    R.map((r, i) => `<tr class="click" data-i="${i}"><td class="muted">${i + 1}</td><td>${esc(r.title)}</td><td style="word-break:break-all">${esc(r.target)}</td><td class="${r.hits ? "hits" : "muted"}">${r.hits}</td><td class="muted">${esc((r.time||"").slice(11, 19))}</td></tr>`).join("") +
    `</table></div><div id="sdetail"></div>`;
  v.innerHTML = h;
  wireToolbar(v);
  $("#clr").onclick = async () => { if (!confirm("Clear every result from this session?")) return; await api("clear", {}); refreshInfo(); renderSession(); };
  v.querySelectorAll("tr[data-i]").forEach(t => t.onclick = () => {
    const d = $("#sdetail"); d.innerHTML = resultCard(R[+t.dataset.i]); wireCards(d); d.scrollIntoView({behavior: "smooth"});
  });
}

// ── link graph ──────────────────────────────────────────────────────────────
const GCOL = {email:"#ff79b0",domain:"#7cc4ff",dns:"#5aa0d8",ip:"#ffd278",username:"#8ce86e",alias:"#b6f09c",phone:"#ffb36b",url:"#c6a8ff",
  person:"#ffa8cc",account:"#9be8d8",location:"#6be0c8",org:"#e0a46b",phrase:"#a08394",wallet:"#f2e86b",file:"#d0d0d0"};
let G = null, gAnim = 0;
async function renderGraph() {
  const v = $("#v-graph");
  const g = await api("graph");
  v.innerHTML = `<div class="row" style="margin-bottom:12px"><div><h1>Link graph</h1><div class="muted">${g.nodes.length} entities · ${g.edges.length} links · drag to move, scroll to zoom, double-click a node to open it</div></div></div>
    <div id="gwrap"><canvas id="gcv"></canvas><div id="glegend"></div></div>`;
  if (!g.nodes.length) { $("#gwrap").innerHTML = `<div class="muted" style="padding:20px">Run a search first — the graph fills in as you investigate.</div>`; return; }
  const types = [...new Set(g.nodes.map(n => n.type))];
  $("#glegend").innerHTML = types.map(t => `<span><i style="background:${GCOL[t] || "#aaa"}"></i>${esc(t)}</span>`).join("");
  const cv = $("#gcv"), ctx = cv.getContext("2d");
  const idx = {}; g.nodes.forEach((n, i) => { idx[n.id] = i; n.x = Math.cos(i * 2.4) * (60 + i * 6); n.y = Math.sin(i * 2.4) * (60 + i * 6); n.vx = n.vy = 0; n.deg = 0; });
  const E = g.edges.filter(e => idx[e.from] !== undefined && idx[e.to] !== undefined).map(e => ({a: g.nodes[idx[e.from]], b: g.nodes[idx[e.to]], label: e.label}));
  E.forEach(e => { e.a.deg++; e.b.deg++; });
  G = {nodes: g.nodes, edges: E, scale: 1, ox: 0, oy: 0, drag: null, pan: null, hover: null, heat: 1};
  const resize = () => { const r = cv.getBoundingClientRect(); cv.width = r.width * devicePixelRatio; cv.height = r.height * devicePixelRatio; };
  resize(); new ResizeObserver(resize).observe(cv);
  const toWorld = (mx, my) => { const r = cv.getBoundingClientRect(); return [(mx - r.left - r.width / 2 - G.ox) / G.scale, (my - r.top - r.height / 2 - G.oy) / G.scale]; };
  const hit = (mx, my) => { const [x, y] = toWorld(mx, my); let best = null, bd = 1e9; for (const n of G.nodes) { const d = Math.hypot(n.x - x, n.y - y); if (d < 8 + Math.min(n.deg, 10) * 1.2 + 6 && d < bd) { bd = d; best = n; } } return best; };
  cv.onmousedown = e => { const n = hit(e.clientX, e.clientY); if (n) G.drag = n; else G.pan = [e.clientX - G.ox, e.clientY - G.oy]; G.heat = Math.max(G.heat, .4); };
  window.onmouseup = () => { G && (G.drag = null, G.pan = null); };
  cv.onmousemove = e => {
    if (G.drag) { const [x, y] = toWorld(e.clientX, e.clientY); G.drag.x = x; G.drag.y = y; G.drag.vx = G.drag.vy = 0; G.heat = Math.max(G.heat, .3); }
    else if (G.pan) { G.ox = e.clientX - G.pan[0]; G.oy = e.clientY - G.pan[1]; }
    else { G.hover = hit(e.clientX, e.clientY); cv.style.cursor = G.hover ? "pointer" : "grab"; }
  };
  cv.ondblclick = e => { const n = hit(e.clientX, e.clientY); if (n && n.url) openLink(n.url); };
  cv.onwheel = e => { e.preventDefault(); const f = e.deltaY < 0 ? 1.12 : 1 / 1.12; G.scale = Math.max(.15, Math.min(4, G.scale * f)); };
  cancelAnimationFrame(gAnim);
  const step = () => {
    if (VIEW !== "graph" || !G) return;
    const N = G.nodes;
    if (G.heat > .01) {
      for (let i = 0; i < N.length; i++) for (let j = i + 1; j < N.length; j++) {
        const a = N[i], b = N[j]; let dx = a.x - b.x, dy = a.y - b.y, d2 = dx * dx + dy * dy + .01;
        if (d2 > 250000) continue; const f = 900 / d2; a.vx += dx * f; a.vy += dy * f; b.vx -= dx * f; b.vy -= dy * f;
      }
      for (const e of G.edges) { const dx = e.b.x - e.a.x, dy = e.b.y - e.a.y, d = Math.hypot(dx, dy) + .01, f = (d - 90) * .02; e.a.vx += dx / d * f; e.a.vy += dy / d * f; e.b.vx -= dx / d * f; e.b.vy -= dy / d * f; }
      for (const n of N) { n.vx -= n.x * .002; n.vy -= n.y * .002; if (n !== G.drag) { n.x += n.vx * G.heat; n.y += n.vy * G.heat; } n.vx *= .6; n.vy *= .6; }
      G.heat *= .995;
    }
    const W = cv.width, H = cv.height, s = G.scale * devicePixelRatio;
    ctx.setTransform(1, 0, 0, 1, 0, 0); ctx.clearRect(0, 0, W, H);
    ctx.setTransform(s, 0, 0, s, W / 2 + G.ox * devicePixelRatio, H / 2 + G.oy * devicePixelRatio);
    ctx.lineWidth = 1 / G.scale;
    for (const e of G.edges) {
      const on = G.hover && (e.a === G.hover || e.b === G.hover);
      ctx.strokeStyle = on ? "rgba(255,168,204,.9)" : "rgba(160,131,148,.28)";
      ctx.beginPath(); ctx.moveTo(e.a.x, e.a.y); ctx.lineTo(e.b.x, e.b.y); ctx.stroke();
    }
    ctx.textAlign = "center"; ctx.font = `${12 / Math.max(.7, G.scale)}px Segoe UI`;
    for (const n of N) {
      const r = 5 + Math.min(n.deg, 10) * 1.2;
      ctx.fillStyle = GCOL[n.type] || "#aaa"; ctx.beginPath(); ctx.arc(n.x, n.y, r, 0, 7); ctx.fill();
      if (n === G.hover) { ctx.strokeStyle = "#fff"; ctx.lineWidth = 2 / G.scale; ctx.stroke(); ctx.lineWidth = 1 / G.scale; }
      if (G.scale > .45 || n.deg > 3 || n === G.hover) {
        ctx.fillStyle = n === G.hover ? "#fff" : "rgba(236,221,229,.85)";
        const l = n.label.length > 34 && n !== G.hover ? n.label.slice(0, 33) + "…" : n.label;
        ctx.fillText(l, n.x, n.y + r + 13 / Math.max(.7, G.scale));
      }
    }
    gAnim = requestAnimationFrame(step);
  };
  step();
}

// ── library ─────────────────────────────────────────────────────────────────
let LIBG = "", LIBQ = "";
async function renderLibrary(keep) {
  const v = $("#v-library");
  const q = new URLSearchParams({q: LIBQ, group: LIBG});
  const d = await api("library?" + q);
  if (!keep) {
    v.innerHTML = `<div class="row" style="margin-bottom:12px"><div><h1>Tool library</h1><div class="muted">${d.count.toLocaleString()} tools from <a data-href="${esc(d.source)}">osint_stuff_tool_collection</a>, similar tools combined · synced ${esc(d.built)}</div></div></div>
      <div class="row" style="margin-bottom:12px"><input class="t" id="libq" style="flex:1" placeholder="Search tools — e.g. telegram, face, exif, whois"></div>
      <div class="chips" id="libg" style="margin-bottom:14px"></div><div id="libres"></div>`;
    $("#libq").value = LIBQ;
    let t = 0; $("#libq").oninput = e => { clearTimeout(t); t = setTimeout(() => { LIBQ = e.target.value.trim(); renderLibrary(true); }, 220); };
  }
  $("#libg").innerHTML = `<span class="gchip ${LIBG ? "" : "on"}" data-g="">All</span>` + d.groups.map(g => `<span class="gchip ${g.key === LIBG ? "on" : ""}" data-g="${esc(g.key)}">${esc(g.name)}<small>${g.count}</small></span>`).join("");
  $("#libg").querySelectorAll("[data-g]").forEach(x => x.onclick = () => { LIBG = x.dataset.g; renderLibrary(true); });
  const res = $("#libres");
  if (!LIBQ && !LIBG) { res.innerHTML = `<div class="muted">Pick a group or search to list tools.</div>`; return; }
  res.innerHTML = `<div class="muted" style="margin-bottom:10px">${d.total} tools${d.total > d.tools.length ? " · showing " + d.tools.length : ""}</div><div class="grid3">` +
    d.tools.map(t => `<div class="tool"><b><a data-href="${esc(t.url)}">${esc(t.name)}</a>${t.cli ? '<span class="tag">CLI</span>' : ""}</b><p>${esc(t.desc || t.url)}</p></div>`).join("") + `</div>`;
}

// ── external tools ──────────────────────────────────────────────────────────
async function renderTools() {
  const v = $("#v-tools");
  v.innerHTML = `<div class="muted">Checking…</div>`;
  const d = await api("tools");
  v.innerHTML = `<h1>External tools</h1><div class="muted" style="margin-bottom:14px">Every module works without these — OMNISIGHT falls back to its built-in engines. To install them all at once, close OMNISIGHT and run <b>install.bat</b> in its folder.</div>
    <div class="card" style="padding:8px 12px"><table class="list"><tr><th>Tool</th><th>Status</th><th></th></tr>` +
    d.tools.map((t, i) => `<tr><td><b>${esc(t.name)}</b></td><td>${t.path ? `<span class="hits">✓</span> <span class="muted">${esc(t.path)}</span>` : `<span style="color:var(--warn)">not installed</span><div class="muted" style="font-family:var(--mono);font-size:12px">${esc(t.install)}</div>`}</td>
      <td style="white-space:nowrap;text-align:right">${t.path ? "" : `<button class="btn sm" data-copy="${i}">Copy install command</button> `}<button class="btn sm" data-home="${i}">Project page</button></td></tr>`).join("") + `</table></div>`;
  v.querySelectorAll("[data-copy]").forEach(b => b.onclick = async () => { await api("copy", {text: d.tools[+b.dataset.copy].install}); toast("Copied — paste it into a terminal to install."); });
  v.querySelectorAll("[data-home]").forEach(b => b.onclick = () => openLink(d.tools[+b.dataset.home].homepage));
}

// ── settings ────────────────────────────────────────────────────────────────
async function renderSettings() {
  const v = $("#v-settings"), s = await api("settings");
  const sw = (k, label, help) => `<label>${label}</label><div><span class="sw"><input type="checkbox" data-k="${k}" ${s[k] ? "checked" : ""}><span></span></span></div>${help ? `<div class="help">${help}</div>` : ""}`;
  const num = (k, label, lo, hi, help) => `<label>${label}</label><div><input class="t" type="number" min="${lo}" max="${hi}" data-k="${k}" data-num value="${s[k]}" style="width:110px"></div>${help ? `<div class="help">${help}</div>` : ""}`;
  const txt = (k, label, ph, help) => `<label>${label}</label><div><input class="t" data-k="${k}" value="${esc(s[k])}" placeholder="${esc(ph || "")}" style="width:100%"></div>${help ? `<div class="help">${help}</div>` : ""}`;
  v.innerHTML = `<h1>Settings</h1><div class="muted" style="margin-bottom:14px">Saved as you change them.</div>
    <div class="card"><div class="kind" style="margin-bottom:12px">Searching</div><div class="form">
      <label>Username lookup scope</label><div><select class="t" data-k="scope"><option value="fast">Fast — about 2,500 checks, ~1 min</option><option value="full">Full — about 9,900 checks, ~4 min</option></select></div>
      ${sw("nsfw", "Include NSFW sites")}
      ${num("timeout", "Request timeout (seconds)", 3, 60)}
      ${num("threads", "Parallel requests", 1, 48)}
      ${num("lookup_threads", "Lookup parallelism", 8, 128)}
      ${num("bot_depth", "Bot pivot depth", 0, 3, "How many rounds of new leads the bot follows. 0 = no pivoting.")}
      ${num("bot_max", "Bot max identifiers", 1, 60)}
      ${sw("bot_web", "Bot web search", "Search engines rate-limit; off is more reliable.")}
    </div></div>
    <div class="card"><div class="kind" style="margin-bottom:12px">Network &amp; privacy</div><div class="form">
      ${txt("proxy", "HTTP(S) proxy", "http://127.0.0.1:8080")}
      ${sw("mask_ip", "Mask public IP in the sidebar")}
      <label>Shodan API key</label><div class="row"><input class="t" id="shodan" type="password" autocomplete="off" placeholder="${s.shodan_key_set ? "A key is saved — paste a new one to replace it" : "Paste your key for full host and domain data"}" style="flex:1">
        <button class="btn sm" id="shsave">Save key</button>${s.shodan_key_set ? '<button class="btn sm danger" id="shdel">Remove</button>' : ""}</div>
      <label>Censys access token</label><div class="row"><input class="t" id="censys" type="password" autocomplete="off" placeholder="${s.censys_token_set ? "A token is saved — paste a new one to replace it" : "Free personal access token from accounts.censys.io"}" style="flex:1">
        <button class="btn sm" id="cssave">Save token</button>${s.censys_token_set ? '<button class="btn sm danger" id="csdel">Remove</button>' : ""}</div>
      <label>Have I Been Pwned API key</label><div class="row"><input class="t" id="hibp" type="password" autocomplete="off" placeholder="${s.hibp_key_set ? "A key is saved — paste a new one to replace it" : "For email searches — haveibeenpwned.com/API/Key"}" style="flex:1">
        <button class="btn sm" id="hbsave">Save key</button>${s.hibp_key_set ? '<button class="btn sm danger" id="hbdel">Remove</button>' : ""}</div>
    </div></div>
    <div class="card"><div class="kind" style="margin-bottom:12px">Reports &amp; updates</div><div class="form">
      ${txt("reports", "Reports folder")}
      ${sw("auto_update", "Automatic updates", "Checks a few times a day, verifies the SHA-256, and installs for the next start.")}
      ${txt("update_url", "Update source", "owner/repo or https://…/update.json")}
      <label></label><div class="row"><button class="btn" id="upg">Check for a new version now</button><button class="btn" id="upd">Update lookup databases</button></div>
    </div></div>
    <div class="card"><div class="kind" style="margin-bottom:12px">External tool paths <span class="muted" style="text-transform:none;letter-spacing:0">· blank = auto-detect</span></div><div class="form">
      ${txt("nmap_path", "Nmap (nmap.exe)")}${txt("tshark_path", "tshark.exe")}${txt("harvester_path", "theHarvester")}
      ${txt("spiderfoot_path", "SpiderFoot folder")}${txt("voidaccess_path", "VoidAccess")}${txt("netryx_path", "Netryx folder")}${txt("python_path", "Python (python.exe)")}
    </div></div>`;
  v.querySelector('[data-k="scope"]').value = s.scope;
  const save = async (k, val) => { try { await api("settings", {[k]: val}); toast("Saved.", 1400); refreshInfo(); } catch (e) { toast(esc(e.message)); } };
  v.querySelectorAll("[data-k]").forEach(el => el.onchange = () => {
    const k = el.dataset.k;
    save(k, el.type === "checkbox" ? el.checked : el.hasAttribute("data-num") ? parseInt(el.value, 10) || 0 : el.value);
  });
  $("#shsave").onclick = async () => { const k = $("#shodan").value.trim(); if (!k) return; await save("shodan_key", k); renderSettings(); };
  if ($("#shdel")) $("#shdel").onclick = async () => { await save("shodan_key", ""); renderSettings(); };
  $("#cssave").onclick = async () => { const k = $("#censys").value.trim(); if (!k) return; await save("censys_token", k); renderSettings(); };
  if ($("#csdel")) $("#csdel").onclick = async () => { await save("censys_token", ""); renderSettings(); };
  $("#hbsave").onclick = async () => { const k = $("#hibp").value.trim(); if (!k) return; await save("hibp_key", k); renderSettings(); };
  if ($("#hbdel")) $("#hbdel").onclick = async () => { await save("hibp_key", ""); renderSettings(); };
  $("#upg").onclick = async e => { e.target.disabled = true; e.target.textContent = "Checking…"; const r = await api("upgrade", {}).catch(x => ({message: x.message}));
    toast(esc(r.message), 7000); e.target.disabled = false; e.target.textContent = "Check for a new version now"; refreshInfo(); };
  $("#upd").onclick = async e => { e.target.disabled = true; e.target.textContent = "Updating… (a minute or two)"; const r = await api("update-data", {}).catch(x => ({messages: [x.message]}));
    toast((r.messages || []).map(esc).join("<br>"), 9000); e.target.disabled = false; e.target.textContent = "Update lookup databases"; refreshInfo(); };
}

// ── start ───────────────────────────────────────────────────────────────────
async function refreshInfo() {
  try { INFO = await api("info"); } catch (e) { return; }
  renderFoot();
}
(async () => {
  await refreshInfo();
  buildNav(); renderFoot(); renderHome(); setMode("bot");
  // resume a search that is still running (the window was reopened)
  const j = await api("job?since=0").catch(() => null);
  if (j && j.running) { JOB = {running: true, kind: j.kind, target: j.target, log: [], status: j.status}; since = 0; show("run"); renderRun(); poll(); }
  $("#q").focus();
  setInterval(() => api("ping").catch(() => {}), 20000);
  setInterval(refreshInfo, 60000);
})();
</script>
</body>
</html>
)OMNIPAGE";
