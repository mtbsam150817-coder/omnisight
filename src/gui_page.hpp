// ReconX — the desktop app's page. Served by gui.cpp; %%TOKEN%% and %%VERSION%% are filled in.
#pragma once
static const char GUI_PAGE[] = R"RECONXPAGE(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>ReconX</title>
<link rel="icon" href="/icon.png">
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
:root{
  --bg:#060609; --bg2:#0a0a0f; --panel:#0e0e15; --panel2:#13131c; --panel3:#191924;
  --line:#1d1d29; --line2:#2a2a3a; --text:#ecebf5; --dim:#9a98b3; --faint:#5d5b75;
  --acc:#5b8cff; --acc2:#5b8cff; --hot:#5b8cff; --bad:#ef4444; --ok:#34d399; --warn:#f5b041;
  --grad:#5b8cff;
  --hotgrad:#5b8cff;
  --r:14px; --rail:76px; --side:300px;
  --font:"Segoe UI Variable Display","Segoe UI",Inter,"Noto Sans",system-ui,-apple-system,sans-serif;
  --mono:"Cascadia Code","JetBrains Mono","Fira Code",Consolas,"DejaVu Sans Mono",monospace;
}
*{box-sizing:border-box;margin:0;padding:0}
html,body{height:100%;background:var(--bg);color:var(--text);font:14px/1.45 var(--font);overflow:hidden;-webkit-font-smoothing:antialiased}
button,input,select,textarea{font:inherit;color:inherit}
::selection{background:#5b8cff55}
::-webkit-scrollbar{width:10px;height:10px}::-webkit-scrollbar-thumb{background:#24243300;border:3px solid transparent;border-radius:9px;background-clip:padding-box}
*:hover::-webkit-scrollbar-thumb{background:#2a2a3c;background-clip:padding-box}
a{color:inherit;text-decoration:none}
svg{display:block}
svg:not([width]){width:18px;height:18px;flex:none}
.mono{font-family:var(--mono)}

/* ── frame ─────────────────────────────────────────────────────────── */
#app{display:grid;grid-template-columns:var(--rail) 1fr auto;height:100vh}
#rail{background:#08080c;border-right:1px solid var(--line);display:flex;flex-direction:column;align-items:center;padding:14px 0 12px;gap:6px;z-index:5}
#rail .logo{width:44px;height:44px;margin-bottom:14px;cursor:pointer;filter:drop-shadow(0 0 14px #5b8cff55);transition:transform .25s}
#rail .logo:hover{transform:scale(1.07) rotate(-4deg)}
.navi{position:relative;width:48px;height:48px;border-radius:14px;display:grid;place-items:center;cursor:pointer;color:var(--faint);transition:all .18s}
.navi svg{width:22px;height:22px}
.navi svg.brand{width:26px;height:26px}
.navi:hover{background:var(--panel2);color:var(--text)}
.navi.on{background:var(--panel3);color:#fff;box-shadow:inset 0 0 0 1px var(--line2)}
.navi.on::before{content:"";position:absolute;left:-14px;top:12px;bottom:12px;width:4px;border-radius:0 4px 4px 0;background:var(--grad);box-shadow:0 0 12px #5b8cff}
.navi .tip{position:absolute;left:60px;white-space:nowrap;background:#101018;border:1px solid var(--line2);padding:6px 10px;border-radius:9px;font-size:12.5px;color:var(--text);opacity:0;pointer-events:none;transform:translateX(-6px);transition:all .15s;z-index:50;box-shadow:0 10px 30px #000a}
.navi:hover .tip{opacity:1;transform:none}
.navi .dot{position:absolute;right:9px;top:9px;width:8px;height:8px;border-radius:50%;background:var(--ok);box-shadow:0 0 8px var(--ok);display:none}
.navi .dot.on{display:block;animation:pulse 1.4s infinite}
.rail-sep{width:28px;height:1px;background:var(--line2);margin:6px 0}
.rail-fill{flex:1}

.navi.on.c-discord,.navi.on.c-mc,.navi.on.c-mcs,.navi.on.c-br,.navi.on.c-case,.navi.on.c-graph{color:#fff}

#main{position:relative;display:flex;flex-direction:column;min-width:0;overflow:hidden}
#top{height:58px;flex:none;display:flex;align-items:center;gap:12px;padding:0 18px;border-bottom:1px solid var(--line);background:linear-gradient(180deg,#0a0a10,#08080c);z-index:4}
.crumb{display:flex;align-items:center;gap:8px;padding:7px 12px;border:1px solid var(--line);border-radius:10px;color:var(--faint);font-size:13px}
.crumb b{color:var(--text);font-weight:600}
.top-mid{flex:1;display:flex;justify-content:center}
.statpill{display:flex;align-items:center;gap:12px;padding:6px 8px 6px 6px;border:1px solid var(--line);border-radius:12px;background:#0c0c13;font-size:12.5px;color:var(--dim)}
.statpill .badge{padding:4px 9px;border-radius:8px;border:1px solid var(--line2);font-weight:700;letter-spacing:.06em;font-size:11px;color:var(--text);display:flex;align-items:center;gap:6px}
.statpill .badge i{width:8px;height:8px;border-radius:50%;background:var(--faint)}
.statpill .badge.run i{background:var(--ok);box-shadow:0 0 8px var(--ok);animation:pulse 1.2s infinite}
.statpill .bar{width:90px;height:5px;border-radius:9px;background:var(--line2);overflow:hidden}
.statpill .bar i{display:block;height:100%;width:30%;background:var(--grad);border-radius:9px}
.statpill .bar.run i{animation:indet 1.3s ease-in-out infinite}
.top-right{display:flex;align-items:center;gap:8px}
.chip{display:inline-flex;align-items:center;gap:7px;padding:6px 11px;border-radius:10px;border:1px solid var(--line);background:#0c0c13;font-size:12.5px;color:var(--dim);cursor:pointer;white-space:nowrap;transition:all .15s}
.chip:hover{border-color:var(--line2);color:var(--text)}
.chip svg{width:15px;height:15px}
.chip.acc{color:#fff;border-color:#5b8cff66;background:#5b8cff1a}
.iconbtn{width:36px;height:36px;border-radius:10px;display:grid;place-items:center;border:1px solid var(--line);background:#0c0c13;color:var(--dim);cursor:pointer;transition:all .15s}
.iconbtn:hover{color:#fff;border-color:var(--line2)}
.iconbtn svg{width:17px;height:17px}

#view{flex:1;overflow:auto;position:relative;scroll-behavior:smooth}
.page{padding:26px 30px 60px;max-width:1500px;margin:0 auto;animation:pagein .35s ease}
@keyframes pagein{from{opacity:0;transform:translateY(8px)}to{opacity:1;transform:none}}
@keyframes pulse{50%{opacity:.35}}
@keyframes indet{0%{transform:translateX(-100%)}100%{transform:translateX(330%)}}
@keyframes spin{to{transform:rotate(360deg)}}
@keyframes shimmer{to{background-position:-200% 0}}
@keyframes floaty{50%{transform:translateY(-6px)}}

/* background aurora */
#aurora{display:none!important;position:absolute;inset:0;pointer-events:none;overflow:hidden;z-index:0}
#aurora i{position:absolute;width:620px;height:620px;border-radius:50%;filter:blur(110px);opacity:.16}
#aurora i:nth-child(1){background:#5b8cff;left:-120px;top:-200px;animation:drift1 22s ease-in-out infinite}
#aurora i:nth-child(2){background:#5b8cff;right:-200px;top:30%;animation:drift2 26s ease-in-out infinite}
#aurora i:nth-child(3){background:#ef4444;left:30%;bottom:-380px;opacity:.09;animation:drift1 30s ease-in-out infinite reverse}
@keyframes drift1{50%{transform:translate(120px,90px) scale(1.1)}}
@keyframes drift2{50%{transform:translate(-140px,-60px) scale(.9)}}
#view>*{position:relative;z-index:1}

/* ── right panel (activity) ────────────────────────────────────────── */
#side{width:var(--side);background:#09090d;border-left:1px solid var(--line);display:flex;flex-direction:column;transition:width .25s;overflow:hidden}
#side.closed{width:0;border:0}
.side-in{width:var(--side);display:flex;flex-direction:column;height:100%;padding:14px}
.me{display:flex;align-items:center;gap:11px;padding:10px;border-radius:14px;background:var(--panel);border:1px solid var(--line)}
.me .av{width:40px;height:40px;border-radius:50%;background:var(--grad);display:grid;place-items:center;position:relative;flex:none}
.me .av svg{width:24px;height:24px}
.me .av::after{content:"";position:absolute;right:-1px;bottom:-1px;width:11px;height:11px;border-radius:50%;background:var(--ok);border:2px solid var(--panel)}
.me b{display:block;font-size:14px}.me small{color:var(--ok);font-size:12px}
.me .grow{flex:1;min-width:0}
.tabs3{display:grid;grid-template-columns:repeat(3,1fr);gap:4px;margin:12px 0;padding:4px;border-radius:12px;background:var(--panel);border:1px solid var(--line)}
.tabs3 button{height:34px;border:0;border-radius:9px;background:none;color:var(--faint);cursor:pointer;display:grid;place-items:center;position:relative}
.tabs3 button svg{width:17px;height:17px}
.tabs3 button.on{background:var(--panel3);color:#fff}
.tabs3 button.on::after{content:"";position:absolute;bottom:-1px;left:30%;right:30%;height:2px;border-radius:2px;background:var(--hot)}
.side-search{display:flex;align-items:center;gap:8px;padding:0 11px;height:36px;border-radius:10px;background:var(--panel);border:1px solid var(--line);color:var(--faint);margin-bottom:12px}
.side-search svg{width:16px;height:16px;flex:none}
.side-search input{background:none;border:0;outline:0;flex:1;color:var(--text);min-width:0}
.side-h{font-size:12.5px;font-weight:700;color:var(--dim);margin:6px 4px 8px;display:flex;justify-content:space-between}
.side-h span{color:var(--faint);font-weight:500}
.side-list{flex:1;overflow:auto;margin:0 -6px;padding:0 6px}
.friend{display:flex;align-items:center;gap:10px;padding:8px;border-radius:11px;cursor:pointer;transition:background .15s}
.friend:hover{background:var(--panel2)}
.friend .fav{width:34px;height:34px;border-radius:50%;display:grid;place-items:center;background:var(--panel3);position:relative;flex:none;overflow:hidden}
.friend .fav img{width:100%;height:100%;object-fit:cover;image-rendering:auto}
.friend .fav svg{width:17px;height:17px}
.friend .fav i{position:absolute;right:0;bottom:0;width:10px;height:10px;border-radius:50%;border:2px solid #09090d;background:var(--faint)}
.friend .fav i.hit{background:var(--ok)}
.friend b{display:block;font-size:13.5px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;max-width:200px}
.friend small{display:block;font-size:12px;color:var(--faint);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;max-width:200px}
.side-empty{color:var(--faint);font-size:13px;padding:14px 8px;line-height:1.6}

/* ── shared bits ───────────────────────────────────────────────────── */
h1.ttl{font-size:30px;font-weight:800;letter-spacing:-.02em}
.sub{color:var(--dim);margin-top:4px}
.row{display:flex;align-items:center;gap:10px}
.spread{display:flex;align-items:center;justify-content:space-between;gap:12px}
.grow{flex:1;min-width:0}
.btn{height:38px;padding:0 16px;border-radius:11px;border:1px solid var(--line2);background:var(--panel2);cursor:pointer;display:inline-flex;align-items:center;gap:8px;font-weight:600;font-size:13.5px;transition:all .15s;white-space:nowrap}
.btn:hover{background:var(--panel3);border-color:#3a3a50}
.btn svg{width:16px;height:16px}
.btn.pri{border:0;background:var(--grad);color:#fff;box-shadow:0 8px 24px #5b8cff40}
.btn.pri:hover{filter:brightness(1.12);box-shadow:0 10px 30px #5b8cff70}
.btn.hot{border:0;background:var(--hotgrad);color:#fff;box-shadow:0 8px 24px #5b8cff33}
.btn.ghost{background:none}
.btn.sm{height:30px;padding:0 11px;font-size:12.5px;border-radius:9px}
.btn:disabled{opacity:.45;cursor:default}
.card{background:linear-gradient(180deg,#0f0f17,#0c0c12);border:1px solid var(--line);border-radius:var(--r);position:relative}
.card.pad{padding:18px}
.glowcard{transition:transform .2s,border-color .2s,box-shadow .2s}
.glowcard:hover{transform:translateY(-3px);border-color:#3a3a52;box-shadow:0 18px 40px #0008,0 0 0 1px #5b8cff22}
.tag{display:inline-flex;align-items:center;gap:6px;padding:3px 9px;border-radius:999px;font-size:11.5px;border:1px solid var(--line2);color:var(--dim);background:#0c0c13;white-space:nowrap}
.tag.ok{color:var(--ok);border-color:#34d39944;background:#34d39910}
.tag.hot{color:#f87171;border-color:#ef444444;background:#ef444410}
.tag.warn{color:var(--warn);border-color:#f5b04144;background:#f5b04110}
.tag.acc{color:#a9c2ff;border-color:#5b8cff55;background:#5b8cff14}
.tag.cy{color:#a9c2ff;border-color:#5b8cff44;background:#5b8cff10}
.k{color:var(--faint);font-size:12px;text-transform:uppercase;letter-spacing:.08em;font-weight:700}
.empty{padding:50px 20px;text-align:center;color:var(--faint)}
.empty svg{width:34px;height:34px;margin:0 auto 12px;color:var(--dim)}
.empty b{display:block;color:var(--text);font-size:17px;margin-bottom:6px}
.grid{display:grid;gap:14px}
.sec-h{display:flex;align-items:center;justify-content:space-between;margin:34px 0 14px}
.sec-h h2{font-size:21px;font-weight:800;letter-spacing:-.01em}
.sec-h h2 small{font-size:13px;color:var(--faint);font-weight:500;margin-left:8px}
.input{height:40px;padding:0 13px;border-radius:11px;border:1px solid var(--line);background:#0b0b11;outline:0;transition:border-color .15s;min-width:0}
.input:focus{border-color:#5b8cff88}
select.input{padding-right:30px;appearance:none;background-image:url("data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 24 24' fill='none' stroke='%239a98b3' stroke-width='2.5'><path d='m6 9 6 6 6-6'/></svg>");background-repeat:no-repeat;background-position:right 11px center;cursor:pointer}
textarea.input{height:auto;padding:11px 13px;resize:vertical;min-height:80px}
.skel{background:linear-gradient(90deg,#14141d 25%,#1d1d29 50%,#14141d 75%);background-size:200% 100%;animation:shimmer 1.4s infinite;border-radius:10px}
.toast{position:fixed;left:50%;bottom:26px;transform:translateX(-50%) translateY(20px);background:#13131c;border:1px solid var(--line2);padding:11px 16px;border-radius:12px;opacity:0;transition:all .25s;z-index:100;box-shadow:0 16px 40px #000c;max-width:70vw}
.toast.on{opacity:1;transform:translateX(-50%)}

/* big pill search (OSINT X style) */
.bigsearch{display:flex;align-items:center;height:58px;border-radius:999px;border:1px solid #2a2a3c;background:#0b0b11;padding:0 7px 0 8px;box-shadow:0 0 0 0 #5b8cff00,0 20px 60px #0008;transition:all .25s;position:relative}
.bigsearch:focus-within{border-color:#5b8cffaa;box-shadow:0 0 0 5px #5b8cff1a,0 0 50px #5b8cff2a,0 20px 60px #0008}
.bigsearch .ic{width:40px;display:grid;place-items:center;color:var(--faint)}
.bigsearch .ic svg{width:18px;height:18px}
.bigsearch input{flex:1;background:none;border:0;outline:0;font-size:16px;min-width:0;height:100%}
.bigsearch input::placeholder{color:#5f5d78}
.bigsearch .go{width:44px;height:44px;border-radius:50%;border:0;background:#fff;color:#000;display:grid;place-items:center;cursor:pointer;transition:transform .15s,box-shadow .2s;flex:none}
.bigsearch .go:hover{transform:scale(1.06);box-shadow:0 0 24px #ffffff55}
.bigsearch .go svg{width:18px;height:18px}
.bigsearch .go.stop{background:var(--hot);color:#fff}
.typesel{position:relative;flex:none}
.typesel>button{height:42px;padding:0 14px;border:0;background:none;border-right:1px solid var(--line2);display:flex;align-items:center;gap:7px;cursor:pointer;color:var(--text);font-weight:600;font-size:13.5px}
.typesel>button svg{width:14px;height:14px;color:var(--faint)}
.menu{position:absolute;top:calc(100% + 10px);left:0;min-width:210px;background:#0e0e15;border:1px solid var(--line2);border-radius:13px;padding:6px;box-shadow:0 20px 50px #000c;z-index:30;display:none}
.menu.on{display:block;animation:pagein .15s}
.menu div{display:flex;align-items:center;gap:10px;padding:9px 10px;border-radius:9px;cursor:pointer;color:var(--dim);font-weight:500}
.menu div:hover{background:var(--panel2);color:var(--text)}
.menu div.on{background:var(--panel3);color:#fff;box-shadow:inset 2px 0 0 var(--acc)}
.menu div svg{width:16px;height:16px}

.center-hero{min-height:calc(100vh - 220px);display:flex;flex-direction:column;align-items:center;justify-content:center;text-align:center;gap:6px}
.center-hero .mark{width:54px;height:54px;margin-bottom:12px;animation:floaty 4s ease-in-out infinite;filter:drop-shadow(0 0 22px #5b8cff88)}
.center-hero h1{font-size:23px;font-weight:700}
.center-hero .sub{max-width:540px}
.center-hero .bigsearch{width:min(680px,92%);margin-top:26px}
.center-hero .meta{margin-top:16px;display:flex;gap:8px;flex-wrap:wrap;justify-content:center}
.center-hero .meta .tag{cursor:pointer}
.center-hero .meta .tag:hover{color:#fff;border-color:#5b8cff77}
.compact .center-hero{min-height:0;padding:10px 0 4px}
.compact .center-hero .mark,.compact .center-hero h1,.compact .center-hero .sub{display:none}
.compact .center-hero .bigsearch{margin-top:0}

/* ── home ──────────────────────────────────────────────────────────── */
.hero{position:relative;height:440px;border-radius:22px;overflow:hidden;border:1px solid var(--line);background:radial-gradient(ellipse at 75% 40%,#141c2e 0%,#0c0f17 40%,#07070b 75%)}
.hero canvas{position:absolute;inset:0;width:100%;height:100%}
.hero .scan{position:absolute;inset:0;background:repeating-linear-gradient(0deg,#ffffff05 0 1px,transparent 1px 3px);pointer-events:none;mix-blend-mode:overlay}
.hero .grad{position:absolute;inset:0;background:linear-gradient(90deg,#07070bf0 0%,#07070bcc 32%,#07070b00 62%),linear-gradient(0deg,#07070b 0%,#07070b00 35%)}
.hero .txt{position:absolute;left:46px;top:50%;transform:translateY(-50%);max-width:560px}
.hero .over{display:flex;align-items:center;gap:12px;color:#c9ccd6;letter-spacing:.42em;font-size:12px;font-weight:700}
.hero .over::before,.hero .over::after{content:"";width:28px;height:1px;background:#c9ccd688}
.hero h1{font-size:76px;line-height:.92;font-weight:900;letter-spacing:-.03em;margin:14px 0 4px;background:linear-gradient(180deg,#fff 30%,#c9ccd6);-webkit-background-clip:text;color:transparent;font-stretch:condensed;text-transform:uppercase}
.hero h1 span{background:var(--grad);-webkit-background-clip:text;color:transparent}
.hero .strap{display:inline-block;padding:3px 10px;background:var(--hotgrad);color:#fff;font-weight:800;font-size:11px;letter-spacing:.3em;border-radius:3px;margin-bottom:18px}
.hero h3{font-size:22px;font-weight:700;letter-spacing:.02em;text-transform:uppercase;margin-bottom:6px}
.hero p{color:#b9bcc6;font-size:14.5px;max-width:440px;text-transform:uppercase;letter-spacing:.06em;font-weight:600;font-size:13px}
.hero .cta{margin-top:22px;display:flex;gap:10px}
.hero .cta .btn{height:46px;padding:0 24px;border-radius:12px;font-size:15px}
.hero .dots{position:absolute;right:26px;bottom:22px;display:flex;gap:8px}
.hero .dots i{width:28px;height:4px;border-radius:4px;background:#ffffff30;cursor:pointer;transition:all .3s}
.hero .dots i.on{width:44px;background:#fff}
.hero .live{position:absolute;right:26px;top:22px;display:flex;gap:8px}
.homesearch{margin:-30px auto 0;width:min(760px,90%);position:relative;z-index:3}
.tiles{grid-template-columns:repeat(auto-fill,minmax(210px,1fr))}
.tile{padding:18px;cursor:pointer;overflow:hidden;min-height:132px;display:flex;flex-direction:column;justify-content:space-between}
.tile .tic{width:44px;height:44px;border-radius:13px;display:grid;place-items:center;position:relative}
.tile .tic svg{width:22px;height:22px;position:relative;z-index:1}
.tile .tic:has(svg.brand)::before,.mod .tic:has(svg.brand)::before{display:none}
.tic svg.brand{width:100%!important;height:100%!important}
.mod .tic:has(svg.brand),.tile .tic:has(svg.brand){background:none!important}
.tile .tic::before{content:"";position:absolute;inset:0;border-radius:inherit;background:currentColor;opacity:.14}
.tile b{display:block;font-size:15.5px;margin-top:14px}
.tile small{color:var(--faint);font-size:12.5px}
.tile::after{content:"";position:absolute;right:-40px;top:-40px;width:120px;height:120px;border-radius:50%;background:currentColor;opacity:0;filter:blur(40px);transition:opacity .3s}
.tile:hover::after{opacity:.22}
.news{grid-template-columns:repeat(auto-fill,minmax(280px,1fr))}
.newscard{overflow:hidden;cursor:pointer}
.newscard .art{height:150px;position:relative;overflow:hidden;border-bottom:1px solid var(--line)}
.newscard .art canvas{width:100%;height:100%}
.newscard .art .big{position:absolute;left:18px;bottom:14px;width:52px;height:52px;border-radius:15px;display:grid;place-items:center;background:#000a;backdrop-filter:blur(6px);border:1px solid #ffffff22}
.newscard .art .big svg{width:26px;height:26px}
.newscard .body{padding:15px 18px 18px}
.newscard .body b{font-size:16px}
.newscard .body p{color:var(--dim);font-size:13px;margin-top:5px}
.stats{grid-template-columns:repeat(4,1fr);margin-top:18px}
.stat{padding:16px 18px}
.stat b{font-size:26px;font-weight:800;display:block;letter-spacing:-.02em}
.stat small{color:var(--faint)}

/* ── discover ──────────────────────────────────────────────────────── */
.cat-h{display:flex;align-items:center;gap:10px;margin:28px 0 12px;font-weight:800;font-size:15px}
.cat-h i{width:8px;height:8px;border-radius:2px;transform:rotate(45deg)}
.mods{grid-template-columns:repeat(auto-fill,minmax(240px,1fr))}
.mod{padding:14px;display:flex;gap:12px;cursor:pointer;align-items:center}
.mod .tic{width:40px;height:40px;flex:none;border-radius:12px;display:grid;place-items:center;position:relative}
.mod .tic::before{content:"";position:absolute;inset:0;border-radius:inherit;background:currentColor;opacity:.13}
.mod .tic svg{width:19px;height:19px}
.mod b{display:block;font-size:14px}
.mod small{display:block;color:var(--faint);font-size:12px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}

/* ── module page ───────────────────────────────────────────────────── */
.modhead{display:flex;align-items:center;gap:16px}
.modhead .tic{width:58px;height:58px;border-radius:17px;display:grid;place-items:center;position:relative;flex:none}
.modhead .tic::before{content:"";position:absolute;inset:0;border-radius:inherit;background:currentColor;opacity:.15}
.modhead .tic::after{content:"";position:absolute;inset:-1px;border-radius:inherit;border:1px solid currentColor;opacity:.3}
.modhead .tic svg{width:28px;height:28px}
.runbar{margin-top:20px}
.progress{margin-top:16px;padding:14px 16px;display:none}
.progress.on{display:block;animation:pagein .25s}
.radar{width:42px;height:42px;border-radius:50%;border:1px solid #5b8cff55;position:relative;flex:none;background:radial-gradient(circle,#5b8cff22,transparent 70%);overflow:hidden}
.radar::before{content:"";position:absolute;inset:0;background:conic-gradient(from 0deg,#5b8cffaa,transparent 30%);animation:spin 1.6s linear infinite;border-radius:50%}
.radar::after{content:"";position:absolute;left:50%;top:50%;width:5px;height:5px;margin:-2.5px;border-radius:50%;background:#fff;box-shadow:0 0 8px #fff}
.progress .st{font-weight:600}
.progress .el{color:var(--faint);font-size:12.5px}
.log{margin-top:12px;max-height:190px;overflow:auto;background:#07070b;border:1px solid var(--line);border-radius:10px;padding:10px 12px;font:12px/1.55 var(--mono);color:#8f8daa;white-space:pre-wrap;display:none}
.log.on{display:block}
.results{margin-top:20px;display:flex;flex-direction:column;gap:16px}
.err{margin-top:16px;padding:12px 15px;border-radius:12px;background:#ef444412;border:1px solid #ef444440;color:#fca5a5}

/* generic result */
.res{overflow:hidden;animation:pagein .35s}
.res-h{display:flex;align-items:center;gap:14px;padding:16px 18px;border-bottom:1px solid var(--line);background:linear-gradient(90deg,#5b8cff0d,transparent 60%)}
.res-h .av{width:46px;height:46px;border-radius:12px;object-fit:cover;flex:none;border:1px solid var(--line2);image-rendering:auto}
.res-h .ttl b{font-size:16px}
.res-h .ttl small{display:block;color:var(--faint);font-size:12.5px}
.res-body{padding:6px 18px 16px}
.kvsec{margin-top:12px}
.kvsec>.k{margin:8px 0 6px;display:flex;align-items:center;gap:8px}
.kvsec>.k::after{content:"";flex:1;height:1px;background:var(--line)}
.kv{display:grid;grid-template-columns:170px 1fr;gap:12px;padding:7px 8px;border-radius:8px;font-size:13.5px;align-items:start}
.kv:hover{background:#ffffff05}
.kv>span:first-child{color:var(--faint)}
.kv>span:last-child{word-break:break-word;color:#dad8ea}
.kv.hit>span:last-child{color:#fff;font-weight:600}
.kv.hit>span:first-child::before{content:"";display:inline-block;width:6px;height:6px;border-radius:50%;background:var(--ok);box-shadow:0 0 6px var(--ok);margin-right:7px;vertical-align:1px}
.lnk{color:#a9c2ff;cursor:pointer;border-bottom:1px dashed #a9c2ff55}
.lnk:hover{color:#fff;border-color:#fff}
.notes{margin-top:12px;padding:10px 12px;border-radius:10px;background:#f5b0410b;border:1px solid #f5b04122;font-size:13px;color:#e6c991}
.notes div+div{margin-top:4px}
.res-actions{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
.res-actions .pill{display:inline-flex;align-items:center;gap:6px;padding:5px 10px;border-radius:99px;font-size:12px;color:#a5f3fc;background:#a9c2ff14;border:1px solid #a9c2ff30}
.res-actions .pill svg{width:13px;height:13px}

/* discord */
.dprof{overflow:hidden;max-width:880px}
.dprof .banner{height:150px;background:var(--grad);background-size:cover;background-position:center;position:relative}
.dprof .banner::after{content:"";position:absolute;inset:0;background:linear-gradient(0deg,#0d0d14 0%,transparent 60%)}
.dprof .head{display:flex;align-items:flex-end;gap:18px;padding:0 24px;margin-top:-56px;position:relative;z-index:1}
.dprof .avw{width:120px;height:120px;border-radius:50%;padding:6px;background:#0d0d14;flex:none;position:relative}
.dprof .avw img{width:100%;height:100%;border-radius:50%;object-fit:cover;background:#2b2d31}
.dprof .avw.deco::after{content:"";position:absolute;inset:-4px;border-radius:50%;border:3px solid transparent;background:conic-gradient(#5b8cff,#5b8cff,#ef4444,#5b8cff) border-box;-webkit-mask:linear-gradient(#000 0 0) padding-box,linear-gradient(#000 0 0);-webkit-mask-composite:xor;mask-composite:exclude;animation:spin 6s linear infinite}
.dprof .names{padding-bottom:10px}
.dprof .names b{font-size:26px;font-weight:800;display:block;line-height:1.1}
.dprof .names span{color:var(--dim)}
.dgrid{display:grid;grid-template-columns:1fr 280px;gap:18px;padding:20px 24px 24px}
.dtable .kv{grid-template-columns:150px 1fr;border-bottom:1px solid #ffffff08;border-radius:0;padding:9px 4px}
.badges{display:flex;gap:6px;flex-wrap:wrap}
.swatch{display:inline-block;width:14px;height:14px;border-radius:4px;vertical-align:-2px;margin-right:7px;border:1px solid #ffffff33}
.snow{font:11px/1 var(--mono);display:flex;height:34px;border-radius:9px;overflow:hidden;border:1px solid var(--line2);margin-top:8px}
.snow div{display:flex;align-items:center;justify-content:center;color:#fff;white-space:nowrap;overflow:hidden}
.dside .card{padding:14px}
.dside .card+.card{margin-top:12px}
.guild-ic{width:88px;height:88px;border-radius:26px;border:6px solid #0d0d14;background:#2b2d31;object-fit:cover}

/* minecraft */
.mcwrap{display:grid;grid-template-columns:240px 1fr;gap:26px;padding:22px}
.mcskin{height:300px;border-radius:14px;background:repeating-linear-gradient(45deg,#ffffff06 0 10px,transparent 10px 20px),#0b0b11;border:1px solid var(--line);display:grid;place-items:center;perspective:700px;overflow:hidden;position:relative}
.mcskin{height:340px;perspective:900px}
.mc3d{position:absolute;inset:0;cursor:grab;touch-action:none;user-select:none}
.mc3d.grab{cursor:grabbing}
.mc3d .scene,.mc3d .joint,.mc3d .off,.mc3d .cube{position:absolute;left:50%;top:50%;width:0;height:0;transform-style:preserve-3d}
.mc3d .joint{transform:translate3d(var(--px),var(--py),0)}
.mc3d .cube i{position:absolute;display:block;background-repeat:no-repeat;image-rendering:pixelated;backface-visibility:hidden}
.mc3d .shadow{position:absolute;left:-56px;top:56px;width:112px;height:112px;border-radius:50%;background:radial-gradient(closest-side,#000a,transparent);transform:rotateX(90deg) translateZ(-2px)}
.mcctl{position:absolute;top:10px;right:10px;display:flex;gap:6px;z-index:2}
.mcctl button{width:30px;height:30px;border-radius:9px;border:1px solid var(--line2);background:#0e0e15cc;color:var(--faint);display:grid;place-items:center;cursor:pointer}
.mcctl button svg{width:15px;height:15px}
.mcctl button.on{color:var(--text);border-color:#5b8cff66}
.mcskin .hint{position:absolute;bottom:8px;font-size:11px;color:var(--faint)}
.mcname{font-size:34px;font-weight:800;letter-spacing:-.02em;display:flex;align-items:center;gap:12px}
.mchead{width:40px;height:40px;image-rendering:pixelated;border-radius:6px}
.mcfields{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:16px;margin-top:16px}
.mcfields .v{font:12.5px/1.5 var(--mono);word-break:break-all;color:#d8d6ea;margin-top:4px}
.copy{margin-top:6px}
.statsrow{display:grid;grid-template-columns:repeat(3,1fr);gap:14px;margin-top:16px}
.statbox{padding:16px 18px}
.statbox b{font-size:28px;font-weight:800;display:block}
.statbox small{color:var(--faint)}
.timeline{padding:18px}
.tl{position:relative;padding-left:22px}
.tl::before{content:"";position:absolute;left:5px;top:6px;bottom:6px;width:2px;background:var(--line2)}
.tl div{position:relative;padding:6px 0}
.tl div::before{content:"";position:absolute;left:-21px;top:12px;width:10px;height:10px;border-radius:3px;background:#3a3a50}
.tl div.cur::before{background:var(--ok);box-shadow:0 0 10px var(--ok)}
.tl b{font-size:15px}
.tl small{color:var(--faint);margin-left:8px}

/* minecraft server */
.srv{overflow:hidden}
.srv-top{display:flex;gap:20px;padding:22px;align-items:center;background:radial-gradient(ellipse at 0% 0%,#e8b64c1a,transparent 50%)}
.srv-ic{width:96px;height:96px;border-radius:16px;image-rendering:pixelated;border:1px solid var(--line2);background:#0b0b11;flex:none}
.motd{margin-top:10px;padding:12px 14px;border-radius:10px;background:#000;border:1px solid #222;font:15px/1.35 var(--mono);white-space:pre-wrap;color:#aaa;text-shadow:2px 2px 0 #0007}
.motd .ob{animation:obf .12s steps(1) infinite}
@keyframes obf{50%{filter:blur(1px)}}
.players{margin-top:12px}
.pbar{height:8px;border-radius:9px;background:var(--line2);overflow:hidden;margin-top:6px}
.pbar i{display:block;height:100%;background:linear-gradient(90deg,#34d399,#5b8cff);border-radius:9px;box-shadow:0 0 12px #34d39988}
.srvgrid{display:grid;grid-template-columns:repeat(auto-fill,minmax(190px,1fr));gap:12px;padding:0 22px 22px}
.srvgrid .card{padding:13px 15px}
.srvgrid .card b{display:block;font-size:14.5px;margin-top:4px;word-break:break-word}
.chips{display:flex;flex-wrap:wrap;gap:6px}
.live-dot{display:inline-block;width:9px;height:9px;border-radius:50%;background:var(--ok);box-shadow:0 0 10px var(--ok);animation:pulse 1.6s infinite;margin-right:6px}

/* breaches */
.bgrid{grid-template-columns:repeat(auto-fill,minmax(300px,1fr))}
.bcard{padding:16px;cursor:pointer;display:flex;flex-direction:column;gap:10px}
.bcard .top{display:flex;gap:12px;align-items:center}
.blogo{width:44px;height:44px;border-radius:11px;background:#fff;object-fit:contain;padding:5px;flex:none}
.blogo.none{display:grid;place-items:center;background:var(--panel3);color:var(--dim);font-weight:800;padding:0}
.bcard b{font-size:15px;display:block}
.bcard small{color:var(--faint);font-size:12px}
.bcard .cnt{font-weight:800;color:#f87171}
.bcard .cls{display:flex;flex-wrap:wrap;gap:5px}
.bcard p{color:var(--dim);font-size:12.5px;display:-webkit-box;-webkit-line-clamp:3;-webkit-box-orient:vertical;overflow:hidden}
.bsum{display:grid;grid-template-columns:repeat(3,1fr);gap:14px}
.pwbig{padding:30px;text-align:center}
.pwbig b{font-size:46px;font-weight:900;display:block;letter-spacing:-.02em}
.filters{display:flex;gap:10px;flex-wrap:wrap;align-items:center}
.counter{color:var(--faint);font-size:12.5px;display:flex;align-items:center;gap:6px}
.counter i{width:6px;height:6px;border-radius:50%;background:var(--acc2)}

/* cases */
.stack{display:flex;gap:18px;margin-top:22px;flex-wrap:wrap}
.stk{display:flex;flex-direction:column;align-items:center;gap:8px;cursor:pointer}
.stk .sq{width:76px;height:76px;position:relative}
.stk .sq::before{content:"";position:absolute;inset:4px -10px -6px 14px;border-radius:18px;transform:rotate(12deg);background:var(--c);opacity:.9;transition:transform .25s}
.stk .sq::after{content:"";position:absolute;inset:0;border-radius:18px;background:linear-gradient(145deg,#3a3a46,#1a1a22);border:1px solid #ffffff1c;box-shadow:0 10px 24px #000a}
.stk .sq svg{position:absolute;z-index:2;left:50%;top:50%;width:26px;height:26px;margin:-13px;color:#fff}
.stk .sq b{position:absolute;z-index:2;right:-6px;top:-6px;min-width:22px;height:22px;padding:0 6px;border-radius:11px;background:#fff;color:#000;font-size:11.5px;display:grid;place-items:center;font-weight:800}
.stk:hover .sq::before{transform:rotate(20deg) translate(4px,-2px)}
.stk small{font-size:12.5px;color:var(--faint)}
.stk.on .sq::after{border:2px solid #fff;box-shadow:0 0 0 4px #ffffff14,0 10px 24px #000a}
.stk.on small{color:#fff}
.cgrid{grid-template-columns:repeat(auto-fill,minmax(250px,1fr));margin-top:20px}
.folder{position:relative;padding-top:16px;cursor:pointer}
.folder .tab{position:absolute;left:0;top:0;width:44%;height:26px;border-radius:12px 12px 0 0;background:#1d1d27;border:1px solid var(--line2);border-bottom:0}
.folder .fbody{position:relative;border-radius:0 14px 14px 14px;background:linear-gradient(160deg,#20202b,#14141c);border:1px solid var(--line2);padding:16px;min-height:150px;display:flex;flex-direction:column;transition:transform .2s,box-shadow .2s}
.folder:hover .fbody{transform:translateY(-3px);box-shadow:0 18px 40px #000b}
.folder .peek{position:absolute;left:12px;right:12px;top:4px;height:30px;border-radius:8px;background:#f5f3ff;opacity:0;transition:all .25s;z-index:0}
.folder:hover .peek{top:-8px;opacity:.9}
.folder .fbody b{font-size:15.5px}
.folder .fbody small{color:var(--faint);font-size:12px}
.folder .fbody .grow{flex:1}
.folder .ev{margin-top:8px;font:12px/1.5 var(--mono);color:var(--dim)}
.folder .ev div{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.prio-low{color:#8b8aa3}.prio-medium{color:#a9c2ff}.prio-high{color:#f5b041}.prio-critical{color:#ef4444}
.cases-empty{margin-top:28px;border-top:1px solid var(--line);padding-top:30px}
.casehead{display:flex;gap:16px;align-items:flex-start}
.casehead input.title{font-size:28px;font-weight:800;background:none;border:0;outline:0;width:100%;letter-spacing:-.02em;border-bottom:1px dashed transparent}
.casehead input.title:focus{border-color:var(--line2)}
.casemeta{display:flex;gap:10px;flex-wrap:wrap;margin-top:12px}
.tabsx{display:flex;gap:4px;border-bottom:1px solid var(--line);margin-top:22px}
.tabsx button{padding:10px 14px;border:0;background:none;color:var(--faint);cursor:pointer;font-weight:600;border-bottom:2px solid transparent;margin-bottom:-1px}
.tabsx button.on{color:#fff;border-color:var(--acc)}
.note{padding:12px 14px;margin-top:10px}
.note small{color:var(--faint)}
.note p{margin-top:4px;white-space:pre-wrap}
.evi{display:flex;align-items:center;gap:12px;padding:12px 14px;cursor:pointer}
.evi+.evi{border-top:1px solid var(--line)}
.evi:hover{background:#ffffff04}

/* graph */
.graphwrap{height:calc(100vh - 190px);min-height:420px;overflow:hidden;position:relative;margin-top:18px}
.graphwrap canvas{width:100%;height:100%;cursor:grab}
.graphwrap .legend{position:absolute;left:14px;bottom:14px;display:flex;gap:10px;flex-wrap:wrap;max-width:70%}
.graphwrap .ginfo{position:absolute;right:14px;top:14px;width:260px;padding:14px;display:none}
.graphwrap .ginfo.on{display:block}

/* modal */
.modal-bg{position:fixed;inset:0;background:#000b;backdrop-filter:blur(6px);display:none;place-items:center;z-index:80}
.modal-bg.on{display:grid;animation:pagein .2s}
.modal{width:min(560px,92vw);padding:22px;max-height:86vh;overflow:auto}
.modal h3{font-size:19px;font-weight:800;margin-bottom:6px}
.modal pre{white-space:pre-wrap;font:12.5px/1.5 var(--mono);color:#cfd1d8;background:#07070b;border:1px solid var(--line);border-radius:10px;padding:12px;margin:12px 0;max-height:300px;overflow:auto}
.field{display:flex;flex-direction:column;gap:6px;margin-top:12px}
.field label{font-size:12.5px;color:var(--dim);font-weight:600}
.two{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.three{display:grid;grid-template-columns:1fr 1fr 1fr;gap:12px}
.drawer{position:fixed;right:0;top:0;bottom:0;width:min(520px,94vw);background:#0b0b11;border-left:1px solid var(--line2);z-index:70;transform:translateX(100%);transition:transform .3s cubic-bezier(.2,.8,.2,1);padding:24px;overflow:auto;box-shadow:-30px 0 60px #000a}
.drawer.on{transform:none}

/* settings, library, tools */
.setgrid{grid-template-columns:repeat(auto-fill,minmax(340px,1fr))}
.setcard{padding:18px}
.setcard h3{font-size:15px;margin-bottom:4px}
.setcard .sub{font-size:12.5px;margin-bottom:6px}
.switch{position:relative;width:42px;height:24px;flex:none}
.switch input{opacity:0;width:0;height:0}
.switch span{position:absolute;inset:0;border-radius:99px;background:var(--line2);cursor:pointer;transition:.2s}
.switch span::before{content:"";position:absolute;left:3px;top:3px;width:18px;height:18px;border-radius:50%;background:#fff;transition:.2s}
.switch input:checked+span{background:var(--acc)}
.switch input:checked+span::before{transform:translateX(18px)}
.libitem{padding:14px 16px}
.libitem+.libitem{border-top:1px solid var(--line)}
.libitem b{cursor:pointer}
.libitem p{color:var(--dim);font-size:13px;margin-top:3px}
.toolrow{display:flex;align-items:center;gap:12px;padding:12px 16px}
.toolrow+.toolrow{border-top:1px solid var(--line)}
.consoles{grid-template-columns:repeat(auto-fill,minmax(230px,1fr))}

@media (max-width:1100px){#side{display:none}.dgrid,.mcwrap{grid-template-columns:1fr}.stats{grid-template-columns:1fr 1fr}.mcfields{grid-template-columns:1fr 1fr}}
</style>
</head>
<body>
<div id="app">
  <nav id="rail"></nav>
  <main id="main">
    <header id="top">
      <div class="crumb" id="crumb">Intel <span>›</span> <b>Home</b></div>
      <div class="top-mid">
        <div class="statpill">
          <span class="badge" id="jobBadge"><i></i><span>IDLE</span></span>
          <span id="jobText">Ready</span>
          <span class="bar" id="jobBar"><i></i></span>
          <span id="jobTime">0.0s</span>
        </div>
      </div>
      <div class="top-right">
        <span class="chip" id="caseChip" title="Active case"></span>
        <span class="chip" id="ipChip" title="Your public IP"></span>
        <button class="iconbtn" id="sideBtn" title="Activity panel"></button>
      </div>
    </header>
    <div id="view"><div id="aurora"><i></i><i></i><i></i></div><div id="page"></div></div>
  </main>
  <aside id="side"><div class="side-in" id="sideIn"></div></aside>
</div>
<div class="modal-bg" id="modalBg"><div class="card modal" id="modal"></div></div>
<div class="drawer" id="drawer"></div>
<div class="toast" id="toast"></div>
<script>
"use strict";
const TOKEN = "%%TOKEN%%", VERSION = "%%VERSION%%";

/* ══ icons (stroke, 24×24) ═══════════════════════════════════════════ */
const P = {
  home:'<path d="m3 10 9-7 9 7v10a1 1 0 0 1-1 1h-5v-6H9v6H4a1 1 0 0 1-1-1z"/>',
  grid:'<rect x="3" y="3" width="7" height="7" rx="1.5"/><rect x="14" y="3" width="7" height="7" rx="1.5"/><rect x="3" y="14" width="7" height="7" rx="1.5"/><rect x="14" y="14" width="7" height="7" rx="1.5"/>',
  search:'<circle cx="11" cy="11" r="7"/><path d="m20 20-3.5-3.5"/>',
  discord:'<path d="M8.5 7.5c2.3-.6 4.7-.6 7 0M8 16.6c2.6.9 5.4.9 8 0"/><path d="M15.5 7.5 16.4 6c1.6.3 3 .9 4.1 1.8 1.3 2.6 1.9 5.6 1.6 8.7-1.3 1-2.7 1.6-4.2 2l-1-1.7M8.5 7.5 7.6 6c-1.6.3-3 .9-4.1 1.8-1.3 2.6-1.9 5.6-1.6 8.7 1.3 1 2.7 1.6 4.2 2l1-1.7"/><circle cx="9" cy="12.5" r="1.3"/><circle cx="15" cy="12.5" r="1.3"/>',
  cube:'<path d="m12 2 9 5v10l-9 5-9-5V7z"/><path d="m3 7 9 5 9-5M12 12v10"/>',
  server:'<rect x="3" y="3" width="18" height="7" rx="2"/><rect x="3" y="14" width="18" height="7" rx="2"/><path d="M7 6.5h.01M7 17.5h.01M11 6.5h6M11 17.5h6"/>',
  shield:'<path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/><path d="m9.5 9.5 5 5m0-5-5 5"/>',
  folder:'<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>',
  folderplus:'<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/><path d="M12 11v6M9 14h6"/>',
  graph:'<circle cx="5" cy="6" r="2.5"/><circle cx="19" cy="6" r="2.5"/><circle cx="12" cy="18" r="2.5"/><circle cx="12" cy="10" r="1.6"/><path d="M7 7.2 10.6 9.3M17 7.2l-3.6 2.1M12 11.6v4"/>',
  book:'<path d="M4 4.5A2.5 2.5 0 0 1 6.5 2H20v17H6.5A2.5 2.5 0 0 0 4 21.5z"/><path d="M4 21.5V4.5M20 19v3H6.5"/>',
  tool:'<path d="M14.7 6.3a4 4 0 0 0 5 5L22 14l-8 8-2.3-2.3a4 4 0 0 0-5-5L4 12l8-8z" transform="scale(.9) translate(1 1)"/>',
  gear:'<circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1.1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1.1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9a1.7 1.7 0 0 0 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z"/>',
  user:'<circle cx="12" cy="8" r="4"/><path d="M4 21a8 8 0 0 1 16 0"/>',
  mail:'<rect x="3" y="5" width="18" height="14" rx="2"/><path d="m3 7 9 6 9-6"/>',
  phone:'<path d="M22 16.9v3a2 2 0 0 1-2.2 2 19.8 19.8 0 0 1-8.6-3.1 19.5 19.5 0 0 1-6-6A19.8 19.8 0 0 1 2.1 4.2 2 2 0 0 1 4.1 2h3a2 2 0 0 1 2 1.7c.1.9.4 1.8.7 2.7a2 2 0 0 1-.5 2.1L8 9.8a16 16 0 0 0 6 6l1.3-1.3a2 2 0 0 1 2.1-.4c.9.3 1.8.6 2.7.7a2 2 0 0 1 1.7 2z"/>',
  globe:'<circle cx="12" cy="12" r="9"/><path d="M3 12h18M12 3a14 14 0 0 1 0 18M12 3a14 14 0 0 0 0 18"/>',
  pin:'<path d="M12 22s7-6.2 7-12a7 7 0 0 0-14 0c0 5.8 7 12 7 12z"/><circle cx="12" cy="10" r="2.5"/>',
  link:'<path d="M10 13a5 5 0 0 0 7.5.5l3-3a5 5 0 0 0-7-7l-1.7 1.7"/><path d="M14 11a5 5 0 0 0-7.5-.5l-3 3a5 5 0 0 0 7 7l1.7-1.7"/>',
  image:'<rect x="3" y="3" width="18" height="18" rx="2"/><circle cx="9" cy="9" r="2"/><path d="m21 15-5-5L5 21"/>',
  coin:'<circle cx="12" cy="12" r="9"/><path d="M15 9.4c-.6-.9-1.7-1.4-3-1.4-1.9 0-3 .9-3 2.1s1.2 1.7 3 2.1 3 .9 3 2.2-1.3 2.1-3 2.1c-1.4 0-2.6-.5-3.2-1.4M12 6v2M12 16v2"/>',
  hash:'<path d="M4 9h16M4 15h16M10 3 8 21M16 3l-2 18"/>',
  radar:'<circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="5"/><path d="M12 12 19 5"/>',
  eye:'<path d="M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3"/>',
  plane:'<path d="M17.8 19.2 16 11l3.5-3.5C21 6 21.5 4 21 3c-1-.5-3 0-4.5 1.5L13 8 4.8 6.2c-.5-.1-.9.1-1.1.5l-.3.5c-.2.5-.1 1 .3 1.3L9 12l-2 3H4l-1 1 3 2 2 3 1-1v-3l3-2 3.5 5.3c.3.4.8.5 1.3.3l.5-.2c.4-.3.6-.7.5-1.2z"/>',
  ship:'<path d="M2 20c1.5 1 3 1 4.5 0s3-1 4.5 0 3 1 4.5 0 3-1 4.5 0M4 18l-1-6h18l-2 6M7 12V6h10v6M12 2v4"/>',
  car:'<path d="M5 17h14M6 17v2M18 17v2M3 13l2-6h14l2 6v4H3z"/><circle cx="7.5" cy="13.5" r="1"/><circle cx="16.5" cy="13.5" r="1"/>',
  wifi:'<path d="M5 12.5a10 10 0 0 1 14 0M8.5 16a5 5 0 0 1 7 0M2 9a15 15 0 0 1 20 0"/><circle cx="12" cy="19.5" r="1"/>',
  building:'<rect x="4" y="2" width="16" height="20" rx="1.5"/><path d="M9 22v-4h6v4M8 6h.01M12 6h.01M16 6h.01M8 10h.01M12 10h.01M16 10h.01M8 14h.01M12 14h.01M16 14h.01"/>',
  scale:'<path d="M12 3v18M7 21h10M3 7h18M6 7l-3 7a3.5 3.5 0 0 0 6 0zM18 7l-3 7a3.5 3.5 0 0 0 6 0z"/>',
  file:'<path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/><path d="M14 2v6h6M8 13h8M8 17h6"/>',
  skull:'<path d="M12 2a8 8 0 0 0-8 8c0 3 1.5 5 3 6v3h10v-3c1.5-1 3-3 3-6a8 8 0 0 0-8-8z"/><circle cx="9" cy="11" r="1.5"/><circle cx="15" cy="11" r="1.5"/><path d="M10 19v3M14 19v3"/>',
  terminal:'<rect x="2" y="4" width="20" height="16" rx="2"/><path d="m6 9 3 3-3 3M12 15h6"/>',
  activity:'<path d="M22 12h-4l-3 9L9 3l-3 9H2"/>',
  x:'<path d="M18 6 6 18M6 6l12 12"/>',
  stop:'<rect x="6" y="6" width="12" height="12" rx="2"/>',
  arrow:'<path d="M5 12h14M13 6l6 6-6 6"/>',
  chev:'<path d="m6 9 6 6 6-6"/>',
  copy:'<rect x="9" y="9" width="12" height="12" rx="2"/><path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1"/>',
  dl:'<path d="M12 3v12m-5-5 5 5 5-5M4 21h16"/>',
  ext:'<path d="M15 3h6v6M10 14 21 3M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6"/>',
  list:'<path d="M8 6h13M8 12h13M8 18h13M3 6h.01M3 12h.01M3 18h.01"/>',
  chat:'<path d="M21 12a8 8 0 0 1-11.6 7.1L3 21l1.9-6.4A8 8 0 1 1 21 12z"/>',
  plus:'<path d="M12 5v14M5 12h14"/>',
  check:'<circle cx="12" cy="12" r="9"/><path d="m8 12 3 3 5-6"/>',
  warn:'<path d="M10.3 3.9 1.8 18a2 2 0 0 0 1.7 3h17a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z"/><path d="M12 9v4M12 17h.01"/>',
  archive:'<rect x="2" y="3" width="20" height="5" rx="1"/><path d="M4 8v11a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8M10 12h4"/>',
  chart:'<path d="M3 3v18h18"/><path d="M7 16v-5M12 16V8M17 16v-8"/>',
  doc:'<path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/><path d="M14 2v6h6M9 14l2 2 4-4"/>',
  wand:'<path d="m15 4 5 5L9 20H4v-5z"/><path d="M13 6l5 5"/>',
  key:'<circle cx="7.5" cy="15.5" r="4.5"/><path d="m10.7 12.3 9.8-9.8M17 6l3 3M14 9l2 2"/>',
  side:'<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M15 3v18"/>',
  save:'<path d="M19 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h11l5 5v11a2 2 0 0 1-2 2z"/><path d="M17 21v-8H7v8M7 3v5h8"/>',
  refresh:'<path d="M21 12a9 9 0 0 1-15.5 6.2L3 16M3 12a9 9 0 0 1 15.5-6.2L21 8M21 3v5h-5M3 21v-5h5"/>',
  clock:'<circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/>',
  trash:'<path d="M3 6h18M8 6V4h8v2M6 6l1 15h10l1-15"/>',
  bolt:'<path d="M13 2 3 14h9l-1 8 10-12h-9z"/>',
  web:'<circle cx="12" cy="12" r="9"/><path d="M3.6 9h16.8M3.6 15h16.8M12 3c2.5 2.5 3.8 5.5 3.8 9s-1.3 6.5-3.8 9c-2.5-2.5-3.8-5.5-3.8-9S9.5 5.5 12 3z"/>',
};
/* ══ real brand marks for modules that are a known service ═══════════ */
const GRASS = (() => {   // a Minecraft grass block, pixel textured, in isometric view
  let seed = 7; const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  const top = ["#5f9f35","#6aab3c","#55912f","#77b847","#4f8a2b"], dirt = ["#866043","#79553a","#96694a","#6b4b33","#8d6447"];
  const shade = (h, k) => "#" + [1,3,5].map(i => Math.round(parseInt(h.substr(i,2),16) * k).toString(16).padStart(2,"0")).join("");
  const face = (o, u, v, k, isTop) => { let out = "";
    for (let y = 0; y < 8; y++) for (let x = 0; x < 8; x++) {
      const drip = isTop || y < 2 || (y === 2 && rnd() < .55) || (y === 3 && rnd() < .2);
      const pal = drip ? top : dirt; const c = shade(pal[Math.floor(rnd() * pal.length)], k);
      const pt = (a, b) => [o[0] + a*u[0] + b*v[0], o[1] + a*u[1] + b*v[1]].map(n => n.toFixed(2)).join(",");
      out += `<polygon points="${pt(x/8,y/8)} ${pt((x+1)/8,y/8)} ${pt((x+1)/8,(y+1)/8)} ${pt(x/8,(y+1)/8)}" fill="${c}" stroke="${c}" stroke-width=".12"/>`; }
    return out; };
  return face([2,7.5],[10,-5.5],[10,5.5],1,true) + face([2,7.5],[10,5.5],[0,10],.82,false) + face([12,13],[10,-5.5],[0,10],.64,false);
})();
const BRAND = {
  discord: `<rect width="24" height="24" rx="6" fill="#5865F2"/><path transform="translate(4 4.6) scale(.667)" fill="#fff" d="M20.317 4.3698a19.7913 19.7913 0 00-4.8851-1.5152.0741.0741 0 00-.0785.0371c-.211.3753-.4447.8648-.6083 1.2495-1.8447-.2762-3.68-.2762-5.4868 0-.1636-.3933-.4058-.8742-.6177-1.2495a.077.077 0 00-.0785-.037 19.7363 19.7363 0 00-4.8852 1.515.0699.0699 0 00-.0321.0277C.5334 9.0458-.319 13.5799.0992 18.0578a.0824.0824 0 00.0312.0561c2.0528 1.5076 4.0413 2.4228 5.9929 3.0294a.0777.0777 0 00.0842-.0276c.4616-.6304.8731-1.2952 1.226-1.9942a.076.076 0 00-.0416-.1057c-.6528-.2476-1.2743-.5495-1.8722-.8923a.077.077 0 01-.0076-.1277c.1258-.0943.2517-.1923.3718-.2914a.0743.0743 0 01.0776-.0105c3.9278 1.7933 8.18 1.7933 12.0614 0a.0739.0739 0 01.0785.0095c.1202.099.246.1981.3728.2924a.077.077 0 01-.0066.1276 12.2986 12.2986 0 01-1.873.8914.0766.0766 0 00-.0407.1067c.3604.698.7719 1.3628 1.225 1.9932a.076.076 0 00.0842.0286c1.961-.6067 3.9495-1.5219 6.0023-3.0294a.077.077 0 00.0313-.0552c.5004-5.177-.8382-9.6739-3.5485-13.6604a.061.061 0 00-.0312-.0286zM8.02 15.3312c-1.1825 0-2.1569-1.0857-2.1569-2.419 0-1.3332.9555-2.4189 2.157-2.4189 1.2108 0 2.1757 1.0952 2.1568 2.419 0 1.3332-.9555 2.4189-2.1569 2.4189zm7.9748 0c-1.1825 0-2.1569-1.0857-2.1569-2.419 0-1.3332.9554-2.4189 2.1569-2.4189 1.2108 0 2.1757 1.0952 2.1568 2.419 0 1.3332-.946 2.4189-2.1568 2.4189Z"/>`,
  minecraft: GRASS,
  mcserver: GRASS + `<circle cx="19.5" cy="19.5" r="4" fill="#0b0b0f"/><circle cx="19.5" cy="19.5" r="2.6" fill="#34d399"/>`,
  osintgram: `<defs><radialGradient id="igg" cx=".3" cy="1.05" r="1.25"><stop offset="0" stop-color="#feda75"/><stop offset=".25" stop-color="#fa7e1e"/><stop offset=".5" stop-color="#d62976"/><stop offset=".75" stop-color="#962fbf"/><stop offset="1" stop-color="#4f5bd5"/></radialGradient></defs>
    <rect width="24" height="24" rx="6.5" fill="url(#igg)"/><rect x="5" y="5" width="14" height="14" rx="4.2" fill="none" stroke="#fff" stroke-width="1.8"/><circle cx="12" cy="12" r="3.4" fill="none" stroke="#fff" stroke-width="1.8"/><circle cx="16.4" cy="7.6" r="1.05" fill="#fff"/>`,
  crypto: `<circle cx="12" cy="12" r="12" fill="#F7931A"/><text x="12" y="17.2" text-anchor="middle" font-family="Arial,Helvetica,sans-serif" font-weight="700" font-size="15" fill="#fff" transform="rotate(14 12 12)">&#x20BF;</text>`,
  hibp: `<rect width="24" height="24" rx="5" fill="#2a3e57"/><text x="12" y="15.6" text-anchor="middle" font-family="Consolas,'DejaVu Sans Mono',monospace" font-weight="700" font-size="9.5" fill="#fff">;--</text>`,
  wayback: `<rect width="24" height="24" rx="5" fill="#fff"/><g fill="#111"><path d="M4 8.2 12 4.2l8 4v1.2H4z"/><rect x="5.2" y="10.4" width="2" height="7"/><rect x="9.1" y="10.4" width="2" height="7"/><rect x="12.9" y="10.4" width="2" height="7"/><rect x="16.8" y="10.4" width="2" height="7"/><rect x="4" y="18.2" width="16" height="1.8"/></g>`,
  wireshark: `<rect width="24" height="24" rx="5" fill="#1679A7"/><path fill="#fff" d="M4 17.5c3.6-.4 6.3-3.1 7.6-11.4 1.9 4.9 4.2 8.6 8.4 11.4z"/><path d="M3.5 19.6c2.8-1.1 5.7-1.1 8.5 0s5.7 1.1 8.5 0" fill="none" stroke="#9fd8f3" stroke-width="1.3" stroke-linecap="round"/>`,
};
let icN = 0;
const ic = (n, cls) => BRAND[n] ? `<svg viewBox="0 0 24 24" class="brand${cls?" "+cls:""}">${BRAND[n].replace(/igg/g, "igg" + (++icN))}</svg>` : `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"${cls?` class="${cls}"`:""}>${P[n]||P.search}</svg>`;
const LOGO = (w) => `<svg width="${w}" height="${w}" viewBox="0 0 64 64">
<path fill="#fff" d="M21.5 25.5c-.4-6.2.6-11.6 3.3-14.6 1.6-1.8 3.4-1.4 4.6-.2 1.3 1.3 3.9 1.3 5.2 0 1.2-1.2 3-1.6 4.6.2 2.7 3 3.7 8.4 3.3 14.6z"/>
<path fill="#0a0a0f" d="M21.6 22.4h20.8l-.2 3H21.8z" opacity=".85"/>
<path fill="#fff" d="M4.5 27.6c4.6-3.2 14.4-4.6 27.5-4.6s22.9 1.4 27.5 4.6c-3.2 1.6-7.4 1.4-11-.1-4.7-1.2-10.4-1.5-16.5-1.5s-11.8.3-16.5 1.5c-3.6 1.5-7.8 1.7-11 .1z"/>
<path fill="#fff" d="M22.2 29.3c.3 7.9 4.3 12.9 9.8 12.9s9.5-5 9.8-12.9c-3-.6-6.3-.9-9.8-.9s-6.8.3-9.8.9z"/>
<path fill="#0a0a0f" d="M22.9 31.2c2.3-.5 5.3-.7 7.2-.4.7 2.2-.6 4.4-3.4 4.5-2.5.1-3.9-1.9-3.8-4.1zm18.2 0c-2.3-.5-5.3-.7-7.2-.4-.7 2.2.6 4.4 3.4 4.5 2.5.1 3.9-1.9 3.8-4.1zM29.6 31.3h4.8v1.1h-4.8z"/>
<path fill="#fff" d="M6 63c.6-9.4 4.6-15.2 12.4-18.3l4.6-6.2c1.6 3.7 4.8 6.2 9 6.2s7.4-2.5 9-6.2l4.6 6.2C53.4 47.8 57.4 53.6 58 63z"/>
<path fill="#0a0a0f" d="M32 46.6 26.7 41.6l-2.2 3.3L32 62.4l7.5-17.5-2.2-3.3z" opacity=".9"/>
<path fill="#fff" d="M32 48.2l-1.6 2.4 1.6 9.6 1.6-9.6z"/>
</svg>`;

/* ══ module catalogue ════════════════════════════════════════════════ */
const MODS = {
  discord:{i:"discord",c:"#7d87ff",cat:"Gaming & social",ph:"Discord user ID or invite link…",ex:["80351110224678912","discord.gg/discord-developers"]},
  minecraft:{i:"minecraft",c:"#5fd068",cat:"Gaming & social",ph:"Minecraft username or UUID…",ex:["Notch","jeb_","Dream"]},
  mcserver:{i:"mcserver",c:"#e8b64c",cat:"Gaming & social",ph:"Server address, e.g. play.example.net…",ex:["hypixel.net","2b2t.org","mc.cubecraft.net"]},
  breaches:{i:"shield",c:"#ef4444",cat:"Breaches & leaks",ph:"Email, website or password…"},
  username:{i:"user",c:"#a9c2ff",cat:"People & accounts",ph:"Username, e.g. johndoe",ex:["johndoe"]},
  email:{i:"mail",c:"#5b8cff",cat:"People & accounts",ph:"Email address"},
  phone:{i:"phone",c:"#34d399",cat:"People & accounts",ph:"Phone number with country code, e.g. +46701234567"},
  activity:{i:"activity",c:"#a9c2ff",cat:"People & accounts",ph:"Username (Reddit / GitHub / Bluesky)"},
  hitta:{i:"pin",c:"#fbbf24",cat:"People & accounts",ph:"Name (and town), Swedish directory"},
  holehe:{i:"mail",c:"#a9c2ff",cat:"People & accounts",ph:"Email address"},
  eyes:{i:"eye",c:"#c084fc",cat:"People & accounts",ph:"Email address"},
  phunter:{i:"phone",c:"#6ee7b7",cat:"People & accounts",ph:"Phone number"},
  holmes:{i:"search",c:"#fca5a5",cat:"People & accounts",ph:"Opens Mr.Holmes"},
  osintgram:{i:"osintgram",c:"#a9c2ff",cat:"People & accounts",ph:"Instagram username"},
  hibp:{i:"hibp",c:"#fb7185",cat:"Breaches & leaks",ph:"Email address (needs your HIBP key)"},
  darkweb:{i:"skull",c:"#f87171",cat:"Breaches & leaks",ph:"Email, domain, username, IP or keyword"},
  domain:{i:"globe",c:"#5b8cff",cat:"Infrastructure",ph:"Domain, e.g. example.com"},
  ip:{i:"pin",c:"#5b8cff",cat:"Infrastructure",ph:"IP address"},
  url:{i:"link",c:"#5b8cff",cat:"Infrastructure",ph:"Website or URL"},
  wayback:{i:"wayback",c:"#a9c2ff",cat:"Infrastructure",ph:"Domain or URL"},
  threat:{i:"warn",c:"#fb923c",cat:"Infrastructure",ph:"IP, domain, URL or hash"},
  shodan:{i:"radar",c:"#ef4444",cat:"Infrastructure",ph:"IP or domain (Shodan key)"},
  censys:{i:"radar",c:"#f97316",cat:"Infrastructure",ph:"IP, domain or certificate hash"},
  nmap:{i:"terminal",c:"#4ade80",cat:"Infrastructure",ph:"Host or IP you are allowed to scan"},
  harvester:{i:"web",c:"#2dd4bf",cat:"Infrastructure",ph:"Domain"},
  amass:{i:"graph",c:"#5eead4",cat:"Infrastructure",ph:"Domain"},
  reconng:{i:"terminal",c:"#86efac",cat:"Infrastructure",ph:"Domain"},
  spiderfoot:{i:"web",c:"#fcd34d",cat:"Infrastructure",ph:"Domain, IP, email or name"},
  ghosttrack:{i:"pin",c:"#94a3b8",cat:"Infrastructure",ph:"IP, phone or username"},
  wireshark:{i:"wireshark",c:"#5b8cff",cat:"Infrastructure",ph:".pcap / .pcapng path, or  live",pick:"pcap"},
  image:{i:"image",c:"#a9c2ff",cat:"Media & files",ph:"Image path or URL",pick:"image"},
  geolocate:{i:"pin",c:"#4ade80",cat:"Media & files",ph:"Image path",pick:"image"},
  docmeta:{i:"file",c:"#cbd5e1",cat:"Media & files",ph:"PDF / Office document path",pick:"doc"},
  mailheader:{i:"mail",c:"#fde68a",cat:"Media & files",ph:"Path to a saved .eml, or  clipboard"},
  crypto:{i:"crypto",c:"#facc15",cat:"Money & organisations",ph:"Bitcoin / Ethereum address"},
  company:{i:"building",c:"#a9c2ff",cat:"Money & organisations",ph:"Company name or LEI"},
  sanctions:{i:"scale",c:"#fda4af",cat:"Money & organisations",ph:"Person or company name"},
  aircraft:{i:"plane",c:"#7dd3fc",cat:"Transport & places",ph:"Registration, Mode S hex or callsign"},
  ship:{i:"ship",c:"#a9c2ff",cat:"Transport & places",ph:"MMSI or IMO number"},
  plate:{i:"car",c:"#fcd34d",cat:"Transport & places",ph:"Swedish number plate"},
  wigle:{i:"wifi",c:"#a3e635",cat:"Transport & places",ph:"SSID or BSSID"},
  asn:{i:"graph",c:"#c9ccd6",cat:"Infrastructure",ph:"ASN (e.g. AS13335), IP or network name",ex:["AS13335","1.1.1.1"]},
  typo:{i:"globe",c:"#c9ccd6",cat:"Infrastructure",ph:"Domain, e.g. example.com",ex:["paypal.com"]},
  favicon:{i:"image",c:"#c9ccd6",cat:"Infrastructure",ph:"Website, e.g. example.com",ex:["github.com"]},
  tor:{i:"web",c:"#c9ccd6",cat:"Infrastructure",ph:"IP address or relay name"},
  cve:{i:"warn",c:"#c9ccd6",cat:"Infrastructure",ph:"CVE ID, e.g. CVE-2021-44228",ex:["CVE-2021-44228"]},
  pgp:{i:"key",c:"#c9ccd6",cat:"People & accounts",ph:"Email address or name"},
  hash:{i:"hash",c:"#c9ccd6",cat:"Media & files",ph:"MD5, SHA-1 or SHA-256 hash, or a file"},
  livemap:{i:"globe",c:"#5b8cff",cat:"Transport & places",ph:"Place or  lat, lon",console:"map"},
  satview:{i:"image",c:"#86efac",cat:"Transport & places",ph:"Place or  lat, lon",console:"sat"},
  godseye:{i:"globe",c:"#a9c2ff",cat:"Transport & places",ph:"Opens God's Eye View"},
  web:{i:"web",c:"#e2e8f0",cat:"Search",ph:"Anything"},
  dorks:{i:"hash",c:"#d8b4fe",cat:"Search",ph:"Name, domain or phrase"},
};
const CATS = ["Gaming & social","People & accounts","Breaches & leaks","Infrastructure","Media & files","Money & organisations","Transport & places","Search","Other"];
const CATC = {"Gaming & social":"#7d87ff","People & accounts":"#a9c2ff","Breaches & leaks":"#ef4444","Infrastructure":"#5b8cff","Media & files":"#a9c2ff","Money & organisations":"#facc15","Transport & places":"#4ade80","Search":"#e2e8f0","Other":"#94a3b8"};
for (const k in MODS) MODS[k].c = "#c9ccd6";
const M = k => MODS[k] || {i:"search",c:"#94a3b8",cat:"Other",ph:"Target"};

/* ══ state ═══════════════════════════════════════════════════════════ */
const S = {info:null, route:"home", param:"", job:null, since:0, log:[], polling:false, recent:[], sideTab:0,
           cases:null, catalog:null, settings:null, owner:null, lastResults:{}, sideFilter:""};
const $ = (q, el=document) => el.querySelector(q);
const $$ = (q, el=document) => [...el.querySelectorAll(q)];
const esc = s => String(s ?? "").replace(/[&<>"']/g, c => ({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
const fmt = n => (n==null||n<0) ? "—" : Number(n).toLocaleString("en-US");
const short = n => n>=1e9 ? (n/1e9).toFixed(1)+"B" : n>=1e6 ? (n/1e6).toFixed(1)+"M" : n>=1e3 ? (n/1e3).toFixed(1)+"K" : String(n);
const ago = iso => { if(!iso) return ""; const t=(Date.now()-Date.parse(iso))/1000; if(isNaN(t)) return iso;
  if(t<60) return "just now"; if(t<3600) return Math.floor(t/60)+"m ago"; if(t<86400) return Math.floor(t/3600)+"h ago"; if(t<86400*30) return Math.floor(t/86400)+"d ago"; return iso.slice(0,10); };
const img = u => "/img?t=" + TOKEN + "&u=" + encodeURIComponent(u);

async function api(path, body, method) {
  const opt = {method: method || (body ? "POST" : "GET"), headers: {"x-omni-token": TOKEN}};
  if (body) { opt.headers["content-type"] = "application/json"; opt.body = JSON.stringify(body); }
  const r = await fetch("/api/" + path, opt);
  let j = {}; try { j = await r.json(); } catch {}
  if (!r.ok) throw new Error(j.error || ("HTTP " + r.status));
  return j;
}
let toastT;
function toast(msg) { const t = $("#toast"); t.textContent = msg; t.classList.add("on"); clearTimeout(toastT); toastT = setTimeout(() => t.classList.remove("on"), 2600); }
function openUrl(u) { api("open", {target: u}).catch(e => toast(e.message)); }
function copy(t) { (navigator.clipboard ? navigator.clipboard.writeText(t) : Promise.reject()).catch(() => api("copy", {text: t})).finally(() => toast("Copied")); }

/* ══ rail + routing ══════════════════════════════════════════════════ */
const NAV = [
  ["home","home","Home",""],["discover","grid","All modules",""],["sep"],
  ["m/discord","discord","Discord ID","c-discord"],["m/minecraft","minecraft","Minecraft","c-mc"],["m/mcserver","mcserver","Minecraft server","c-mcs"],
  ["breaches","shield","Breaches","c-br"],["sep"],
  ["cases","folder","Cases","c-case"],["graph","graph","Link graph","c-graph"],["library","book","Tool library",""],["tools","terminal","Tools & consoles",""],
  ["fill"],["settings","gear","Settings",""]];
function rail() {
  $("#rail").innerHTML = `<div class="logo" onclick="go('home')">${LOGO(44)}</div>` + NAV.map(n =>
    n[0]==="sep" ? `<div class="rail-sep"></div>` : n[0]==="fill" ? `<div class="rail-fill"></div>` :
    `<div class="navi ${n[3]}" data-r="${n[0]}" onclick="go('${n[0]}')">${ic(n[1])}<span class="dot"></span><span class="tip">${n[2]}</span></div>`).join("");
}
function go(r) { location.hash = "#/" + r; }
function route() {
  const h = decodeURIComponent(location.hash.replace(/^#\/?/, "")) || "home";
  const [a, ...rest] = h.split("/"); S.route = a; S.param = rest.join("/");
  $$(".navi").forEach(n => { const r = n.dataset.r; n.classList.toggle("on", r === h || (a === "m" && r === "m/" + S.param) || (r === a && a !== "m") || (a === "case" && r === "cases")); });
  const names = {home:"Home",discover:"All modules",breaches:"Breaches",cases:"Cases",case:"Case",graph:"Link graph",library:"Tool library",tools:"Tools & consoles",settings:"Settings"};
  const title = a === "m" ? (modInfo(S.param)?.name || S.param) : names[a] || "Home";
  $("#crumb").innerHTML = `Intel <span>›</span> <b>${esc(title)}</b>`;
  stopHero();
  const pg = $("#page"); pg.className = ""; pg.innerHTML = "";
  ({home:pHome,discover:pDiscover,m:pModule,breaches:pBreaches,cases:pCases,case:pCase,graph:pGraph,library:pLibrary,tools:pTools,settings:pSettings}[a] || pHome)(pg);
  $("#view").scrollTop = 0;
}
const modInfo = k => (S.info?.modules || []).find(m => m.key === k);

/* ══ activity panel (the "friends list") ═════════════════════════════ */
function side() {
  const s = $("#sideIn");
  const tabs = [["list","Recent searches"],["chat","Notes & cases"],["folderplus","New case"]];
  s.innerHTML = `
    <div class="me"><div class="av">${LOGO(24)}</div><div class="grow"><b>ReconX</b><small>● Online · local session</small></div>
      <button class="iconbtn" onclick="toggleSide()" title="Hide">${ic("arrow")}</button></div>
    <div class="tabs3">${tabs.map((t,i) => `<button class="${S.sideTab===i?"on":""}" title="${t[1]}" onclick="sideTab(${i})">${ic(t[0])}</button>`).join("")}</div>
    <div class="side-search">${ic("search")}<input id="sideQ" placeholder="Search" value="${esc(S.sideFilter)}" oninput="S.sideFilter=this.value;sideList()"></div>
    <div class="side-list" id="sideList"></div>`;
  sideList();
}
function sideTab(i) { if (i === 2) { newCaseModal(); return; } S.sideTab = i; side(); if (i === 1) loadCases().then(sideList); }
function sideList() {
  const el = $("#sideList"); if (!el) return;
  const q = (S.sideFilter || "").toLowerCase();
  if (S.sideTab === 0) {
    const live = S.job && S.job.running ? [{run:true, kind:S.job.kind, target:S.job.target}] : [];
    const items = S.recent.filter(r => !q || (r.target + r.title).toLowerCase().includes(q));
    el.innerHTML = (live.length ? `<div class="side-h">Running <span>1</span></div>` + live.map(r => `
      <div class="friend" onclick="go('m/${r.kind==="bot"?"":r.kind}')"><div class="fav" style="color:${M(r.kind).c}">${ic(M(r.kind).i)}<i class="hit" style="animation:pulse 1s infinite"></i></div>
      <div><b>${esc(r.target)}</b><small style="color:var(--ok)">${esc(S.job.status || "Searching")}</small></div></div>`).join("") : "") +
      `<div class="side-h">Session <span>${items.length}</span></div>` +
      (items.length ? items.slice().reverse().map(r => `
      <div class="friend" onclick="showRecent(${r.index})"><div class="fav" style="color:${M(r.type).c}">${r.avatar ? `<img src="${r.avatar}">` : ic(M(r.type).i)}<i class="${r.hits?"hit":""}"></i></div>
      <div><b>${esc(r.target)}</b><small>${esc(r.title)} · ${r.hits ? r.hits + " hits" : "no hits"}</small></div></div>`).join("")
       : `<div class="side-empty">Nothing searched yet. Everything you look up in this session shows up here.</div>`);
  } else {
    const cs = (S.cases?.cases || []).filter(c => !q || c.haystack.includes(q));
    el.innerHTML = `<div class="side-h">Cases <span>${cs.length}</span></div>` + (cs.length ? cs.map(c => `
      <div class="friend" onclick="go('case/${c.slug}')"><div class="fav" style="color:${STAT[c.status]?.c||"#a9c2ff"}">${ic("folder")}<i class="${c.slug===S.cases.current?"hit":""}"></i></div>
      <div><b>${esc(c.name)}</b><small>${STAT[c.status]?.n || c.status} · ${c.searches} searches · ${ago(c.updated)}</small></div></div>`).join("")
      : `<div class="side-empty">No cases yet.</div>`);
  }
}
function toggleSide() { $("#side").classList.toggle("closed"); localStorage.setItem("rx_side", $("#side").classList.contains("closed") ? "0" : "1"); }
function showRecent(i) { const r = S.recent.find(x => x.index === i); if (!r) return;
  drawer(`<div class="spread"><h3 style="font-size:18px">${esc(r.title)}</h3><button class="iconbtn" onclick="closeDrawer()">${ic("x")}</button></div><div style="margin-top:14px">${renderResult(r)}</div>`); }

/* ══ jobs ════════════════════════════════════════════════════════════ */
async function run(kind, target, owner, fresh) {
  target = (target || "").trim();
  if (!target) { toast("Type something to search for."); return; }
  if (S.job && S.job.running) { toast("A search is already running — stop it first."); return; }
  try {
    await api("run", {kind, target, fresh: !!fresh});
    S.owner = owner || null; S.lastOwner = S.owner; S.since = 0; S.log = [];
    S.job = {running:true, kind, target: kind==="breaches" && /^password:/i.test(target) ? "password (hidden)" : target, status:"Starting…", elapsed:0};
    jobUi(); if (!S.polling) poll();
  } catch (e) { toast(e.message); }
}
async function stop() { try { await api("cancel", {}); } catch {} }
async function poll() {
  S.polling = true;
  while (true) {
    let j; try { j = await api("job?since=" + S.since); } catch { await sleep(800); continue; }
    if (j.log && j.log.length) { S.log.push(...j.log); if (S.log.length > 1500) S.log.splice(0, S.log.length - 1500); }
    S.since = j.next || S.since;
    S.job = j; jobUi();
    if (j.asking && !$("#modalBg").classList.contains("on")) ask(j.question);
    if (!j.running) { finish(j); break; }
    await sleep(350);
  }
  S.polling = false;
}
const sleep = ms => new Promise(r => setTimeout(r, ms));
function finish(j) {
  closeModal(true);
  const res = j.results || [];
  for (const r of res) { if (!S.recent.find(x => x.index === r.index)) S.recent.push(r); }
  S.lastResults[j.kind] = {results: res, bot: j.bot, error: j.error, target: j.target};
  if (S.owner && S.owner.done) S.owner.done(j);
  sideList();
  if (j.error) toast(j.error);
}
function jobUi() {
  const j = S.job || {}; const runn = !!j.running;
  const b = $("#jobBadge"); b.classList.toggle("run", runn); b.lastElementChild.textContent = runn ? "LIVE" : "IDLE";
  $("#jobText").textContent = runn ? (j.status || "Searching…") : (j.id ? (j.error ? "Stopped" : "Done · " + (j.results?.length || 0) + " result" + ((j.results?.length||0) === 1 ? "" : "s")) : "Ready");
  $("#jobBar").classList.toggle("run", runn);
  $("#jobTime").textContent = (j.elapsed || 0).toFixed(1) + "s";
  $$(".navi .dot").forEach(d => d.classList.remove("on"));
  if (runn) { const n = $(`.navi[data-r="m/${j.kind}"] .dot`) || $(`.navi[data-r="${j.kind}"] .dot`); if (n) n.classList.add("on"); }
  if (S.owner && S.owner.tick) S.owner.tick(j, S.log);
  if (S.sideTab === 0) sideList();
}
function ask(q) {
  modal(`<h3>ReconX needs an answer</h3><pre>${esc(q)}</pre>
    <div class="row"><input class="input grow" id="askIn" placeholder="Type your answer" onkeydown="if(event.key==='Enter')answer()"><button class="btn pri" onclick="answer()">Send</button><button class="btn" onclick="answer('q')">Cancel</button></div>`);
  setTimeout(() => $("#askIn")?.focus(), 50);
}
function answer(t) { const v = t ?? $("#askIn").value; api("answer", {text: v}); closeModal(true); }

/* ══ modal / drawer ══════════════════════════════════════════════════ */
function modal(html) { $("#modal").innerHTML = html; $("#modalBg").classList.add("on"); }
function closeModal(force) { if (!force && S.job?.asking) return; $("#modalBg").classList.remove("on"); }
$("#modalBg").addEventListener("mousedown", e => { if (e.target.id === "modalBg") closeModal(); });
function drawer(html) { const d = $("#drawer"); d.innerHTML = html; d.classList.add("on"); }
function closeDrawer() { $("#drawer").classList.remove("on"); }
document.addEventListener("keydown", e => { if (e.key === "Escape") { closeDrawer(); closeModal(); $$(".menu.on").forEach(m => m.classList.remove("on")); }
  if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "k") { e.preventDefault(); go("home"); setTimeout(() => $("#homeQ")?.focus(), 80); } });
document.addEventListener("mousedown", e => { if (!e.target.closest(".typesel")) $$(".menu.on").forEach(m => m.classList.remove("on")); });

/* ══ HOME ════════════════════════════════════════════════════════════ */
const SLIDES = [
  {over:"OPERATION", title:"Recon<span>X</span>", strap:"OPEN-SOURCE INTELLIGENCE", h:"See what the internet knows", p:"Usernames, emails, domains, servers and more — one search, every source.", cta:["Start investigating","discover"], hue:265},
  {over:"NEW MODULE", title:"Discord <span>ID</span>", strap:"GAMING & SOCIAL", h:"Decode any Discord account", p:"Creation date, badges, Nitro perks, avatar and banner — from just an ID or invite.", cta:["Look up an ID","m/discord"], hue:235},
  {over:"NEW MODULE", title:"Mine<span>craft</span>", strap:"PLAYERS & SERVERS", h:"Profiles and servers, live", p:"Skins, UUIDs and name history. Server MOTD, logo, players, software and anticheat.", cta:["Look up a player","m/minecraft"], hue:140},
  {over:"NEW MODULE", title:"Bre<span>aches</span>", strap:"LEAKS & EXPOSURE", h:"Every public data breach", p:"Check an email or a site against thousands of breaches. Passwords stay on your computer.", cta:["Check exposure","breaches"], hue:350},
];
let heroRAF = 0, heroSlide = 0, heroTimer = 0;
function stopHero() { cancelAnimationFrame(heroRAF); heroRAF = 0; clearInterval(heroTimer); }
function pHome(pg) {
  const i = S.info || {};
  pg.className = "page";
  pg.innerHTML = `
  <section class="hero" id="hero"><canvas id="heroCv"></canvas><div class="scan"></div><div class="grad"></div>
    <div class="txt" id="heroTxt"></div>
    <div class="live"><span class="tag ok"><span class="live-dot"></span>${fmt((i.sherlock||0)+(i.maigret||0)+(i.consensus||0))} sites indexed</span><span class="tag acc">v${esc(VERSION)}</span></div>
    <div class="dots" id="heroDots">${SLIDES.map((s,k) => `<i class="${k===0?"on":""}" onclick="slide(${k},true)"></i>`).join("")}</div></section>
  <div class="homesearch"><div class="bigsearch">
      <span class="ic">${ic("search")}</span>
      <input id="homeQ" placeholder="Search anything — a username, email, domain, IP, Discord ID, Minecraft server…" onkeydown="if(event.key==='Enter')homeGo()">
      <button class="go" onclick="homeGo()" title="Search everything">${ic("arrow")}</button></div></div>
  <div class="sec-h"><h2>Quick launch<small>jump straight into a module</small></h2><button class="btn ghost sm" onclick="go('discover')">All modules ${ic("arrow")}</button></div>
  <div class="grid tiles">${["discord","minecraft","mcserver","breaches","username","email","domain","ip"].map(k => {
      const m = M(k), mi = modInfo(k) || {name:k, desc:""};
      return `<div class="card tile glowcard" style="color:${m.c}" onclick="go('${k==="breaches"?"breaches":"m/"+k}')"><div class="tic">${ic(m.i)}</div><div style="color:var(--text)"><b>${esc(mi.name)}</b><small>${esc(mi.desc)}</small></div></div>`; }).join("")}</div>
  <div class="sec-h"><h2>What's new<small>ReconX</small></h2></div>
  <div class="grid news">${[["discord","Discord ID","Snowflake decoding, profile, badges, Nitro perks and server invites.",235],
      ["minecraft","Minecraft profiles","3D-style skin preview, UUIDs, capes and username history.",140],
      ["mcserver","Minecraft servers","Live MOTD, server logo, players, software, plugins and anticheat.",40],
      ["breaches","Breach explorer","Browse every public breach, or check an email, site or password.",350]].map(n => `
    <div class="card newscard glowcard" onclick="go('${n[0]==="breaches"?"breaches":"m/"+n[0]}')"><div class="art"><canvas data-hue="${n[3]}"></canvas><div class="big" style="color:${M(n[0]).c}">${ic(M(n[0]).i)}</div></div>
      <div class="body"><b>${n[1]}</b><p>${n[2]}</p></div></div>`).join("")}</div>
  <div class="grid stats">
    <div class="card stat"><b>${fmt(i.modules?.length)}</b><small>modules</small></div>
    <div class="card stat"><b>${fmt((i.sherlock||0)+(i.maigret||0)+(i.consensus||0))}</b><small>username site checks</small></div>
    <div class="card stat"><b>${fmt(i.tools)}</b><small>tools in the library</small></div>
    <div class="card stat"><b>${fmt(S.recent.length)}</b><small>results this session</small></div></div>`;
  slide(0); heroTimer = setInterval(() => slide((heroSlide + 1) % SLIDES.length), 7000);
  heroCanvas($("#heroCv"));
  $$(".newscard canvas").forEach(c => miniArt(c, 222));
}
function slide(k, user) {
  heroSlide = k; const s = SLIDES[k]; const t = $("#heroTxt"); if (!t) return;
  if (user) { clearInterval(heroTimer); heroTimer = setInterval(() => slide((heroSlide + 1) % SLIDES.length), 9000); }
  t.style.opacity = 0;
  setTimeout(() => { t.innerHTML = `<div class="over">${s.over}</div><h1>${s.title}</h1><div class="strap">${s.strap}</div><h3>${s.h}</h3><p>${s.p}</p>
    <div class="cta"><button class="btn hot" onclick="go('${s.cta[1]}')">${s.cta[0]}</button><button class="btn" onclick="$('#homeQ').focus()">${ic("search")} Search</button></div>`;
    t.style.transition = "opacity .5s"; t.style.opacity = 1; HERO.hue = 222; }, 220);
  $$("#heroDots i").forEach((d, i) => d.classList.toggle("on", i === k));
}
async function homeGo() {
  const q = $("#homeQ").value.trim(); if (!q) return;
  const k = guess(q);
  if (k) { go(k === "breaches" ? "breaches" : "m/" + k); setTimeout(() => { const inp = $("#modQ") || $("#brQ"); if (inp) { inp.value = q; (window.modRun || window.brRun)?.(); } }, 60); }
  else { go("m/bot"); setTimeout(() => { $("#modQ").value = q; window.modRun(); }, 60); }
}
function guess(q) {
  if (/^(https?:\/\/)?(www\.)?(discord\.gg|discord(app)?\.com\/invite)\//i.test(q)) return "discord";
  if (/^<?@?!?\d{17,20}>?$/.test(q)) return "discord";
  if (/^mc:/i.test(q)) return "minecraft";
  if (/^[\w.-]+\.[a-z]{2,}:\d{2,5}$/i.test(q)) return "mcserver";
  if (/^(play|mc|hub|server|pvp|lobby)\.[\w.-]+\.[a-z]{2,}$/i.test(q)) return "mcserver";
  return "";
}

/* hero canvas: a rotating globe of signals, linked like a graph */
const HERO = {hue: 222};
function heroCanvas(cv) {
  const ctx = cv.getContext("2d"); let W, H, dpr;
  const fit = () => { dpr = Math.min(2, devicePixelRatio || 1); W = cv.clientWidth; H = cv.clientHeight; cv.width = W * dpr; cv.height = H * dpr; ctx.setTransform(dpr,0,0,dpr,0,0); };
  fit(); new ResizeObserver(fit).observe(cv);
  const N = 260, pts = [];
  for (let i = 0; i < N; i++) { const y = 1 - (i / (N - 1)) * 2, r = Math.sqrt(1 - y * y), th = i * 2.399963; pts.push([Math.cos(th) * r, y, Math.sin(th) * r]); }
  const links = []; for (let i = 0; i < N; i++) for (let j = i + 1; j < N; j++) { const d = Math.hypot(pts[i][0]-pts[j][0], pts[i][1]-pts[j][1], pts[i][2]-pts[j][2]); if (d < .27) links.push([i, j]); }
  const pulses = []; let t0 = performance.now(), hue = HERO.hue;
  const frame = now => {
    if (!document.body.contains(cv)) return;
    const t = (now - t0) / 1000; hue += (HERO.hue - hue) * .03;
    ctx.clearRect(0, 0, W, H);
    const R = Math.min(H * .62, W * .32), cx = W * .72, cy = H * .52, a = t * .12, tilt = .35;
    const proj = pts.map(p => { let x = p[0] * Math.cos(a) - p[2] * Math.sin(a), z = p[0] * Math.sin(a) + p[2] * Math.cos(a), y = p[1];
      const y2 = y * Math.cos(tilt) - z * Math.sin(tilt), z2 = y * Math.sin(tilt) + z * Math.cos(tilt); return [cx + x * R, cy + y2 * R, z2]; });
    const g = ctx.createRadialGradient(cx, cy, R * .2, cx, cy, R * 1.25); g.addColorStop(0, `hsla(${hue},55%,60%,.22)`); g.addColorStop(1, "transparent");
    ctx.fillStyle = g; ctx.beginPath(); ctx.arc(cx, cy, R * 1.25, 0, 7); ctx.fill();
    ctx.lineWidth = 1;
    for (const [i, j] of links) { const p = proj[i], q = proj[j]; const z = (p[2] + q[2]) / 2; if (z < -.2) continue;
      ctx.strokeStyle = `hsla(${hue + 20},90%,${62 + z * 20}%,${.08 + (z + .2) * .3})`; ctx.beginPath(); ctx.moveTo(p[0], p[1]); ctx.lineTo(q[0], q[1]); ctx.stroke(); }
    for (const p of proj) { const z = p[2]; ctx.fillStyle = z > 0 ? `hsla(${hue + 40},100%,${70 + z * 25}%,${.35 + z * .6})` : `hsla(${hue},60%,50%,.18)`;
      ctx.beginPath(); ctx.arc(p[0], p[1], z > 0 ? 1.2 + z * 1.6 : .9, 0, 7); ctx.fill(); }
    if (Math.random() < .08) { const L = links[(Math.random() * links.length) | 0]; pulses.push({L, s: 0}); }
    for (let k = pulses.length - 1; k >= 0; k--) { const pu = pulses[k]; pu.s += .025; if (pu.s >= 1) { pulses.splice(k, 1); continue; }
      const p = proj[pu.L[0]], q = proj[pu.L[1]]; if ((p[2] + q[2]) / 2 < 0) continue;
      const x = p[0] + (q[0] - p[0]) * pu.s, y = p[1] + (q[1] - p[1]) * pu.s;
      ctx.fillStyle = "#fff"; ctx.shadowColor = `hsl(${hue + 60},100%,70%)`; ctx.shadowBlur = 12; ctx.beginPath(); ctx.arc(x, y, 2, 0, 7); ctx.fill(); ctx.shadowBlur = 0; }
    // orbit ring
    ctx.strokeStyle = `hsla(${hue + 60},100%,70%,.25)`; ctx.setLineDash([2, 8]); ctx.beginPath(); ctx.ellipse(cx, cy, R * 1.45, R * .38, -.25, 0, 7); ctx.stroke(); ctx.setLineDash([]);
    const oa = t * .5, ox = cx + Math.cos(oa) * R * 1.45 * Math.cos(-.25) - Math.sin(oa) * R * .38 * Math.sin(-.25), oy = cy + Math.cos(oa) * R * 1.45 * Math.sin(-.25) + Math.sin(oa) * R * .38 * Math.cos(-.25);
    ctx.fillStyle = "#fff"; ctx.shadowColor = "#fff"; ctx.shadowBlur = 16; ctx.beginPath(); ctx.arc(ox, oy, 3, 0, 7); ctx.fill(); ctx.shadowBlur = 0;
    heroRAF = requestAnimationFrame(frame);
  };
  heroRAF = requestAnimationFrame(frame);
}
function miniArt(cv, hue) {
  const ctx = cv.getContext("2d"); const W = cv.width = cv.clientWidth * 2, H = cv.height = cv.clientHeight * 2;
  const g = ctx.createLinearGradient(0, 0, W, H); g.addColorStop(0, `hsl(${hue},70%,18%)`); g.addColorStop(1, `hsl(${hue + 40},80%,6%)`);
  ctx.fillStyle = g; ctx.fillRect(0, 0, W, H);
  let seed = hue * 13 + 7; const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  const pts = Array.from({length: 34}, () => [rnd() * W, rnd() * H]);
  ctx.lineWidth = 1.4;
  for (let i = 0; i < pts.length; i++) for (let j = i + 1; j < pts.length; j++) { const d = Math.hypot(pts[i][0]-pts[j][0], pts[i][1]-pts[j][1]); if (d < W * .2) {
    ctx.strokeStyle = `hsla(${hue + 30},100%,70%,${.35 - d / W})`; ctx.beginPath(); ctx.moveTo(...pts[i]); ctx.lineTo(...pts[j]); ctx.stroke(); } }
  for (const p of pts) { ctx.fillStyle = `hsla(${hue + 50},100%,80%,.9)`; ctx.beginPath(); ctx.arc(p[0], p[1], 2.4 + rnd() * 3, 0, 7); ctx.fill(); }
  ctx.fillStyle = "#ffffff08"; for (let y = 0; y < H; y += 6) ctx.fillRect(0, y, W, 2);
}

/* ══ DISCOVER ════════════════════════════════════════════════════════ */
function pDiscover(pg) {
  pg.className = "page";
  const mods = S.info?.modules || [];
  const by = {}; for (const m of mods) (by[M(m.key).cat] ||= []).push(m);
  pg.innerHTML = `<div class="spread"><div><h1 class="ttl">All modules</h1><div class="sub">${mods.length} modules. Pick one, or search everything from Home.</div></div>
    <div class="bigsearch" style="width:340px;height:46px"><span class="ic">${ic("search")}</span><input placeholder="Filter modules" oninput="filterMods(this.value)" autofocus></div></div>
    <div id="modlist">${CATS.filter(c => by[c]).map(c => `<div class="cat-sec"><div class="cat-h"><i style="background:${CATC[c]}"></i>${c}</div>
      <div class="grid mods">${by[c].map(m => `<div class="card mod glowcard" data-q="${esc((m.name + " " + m.desc + " " + m.key).toLowerCase())}" onclick="go('${m.key==="breaches"?"breaches":"m/"+m.key}')">
        <div class="tic" style="color:${M(m.key).c}">${ic(M(m.key).i)}</div><div class="grow"><b>${esc(m.name)}</b><small>${esc(m.desc)}</small></div></div>`).join("")}</div></div>`).join("")}</div>`;
}
function filterMods(q) { q = q.toLowerCase(); $$(".mod").forEach(m => m.style.display = m.dataset.q.includes(q) ? "" : "none");
  $$(".cat-sec").forEach(s => s.style.display = $$(".mod", s).some(m => m.style.display !== "none") ? "" : "none"); }

/* ══ MODULE PAGE ═════════════════════════════════════════════════════ */
function pModule(pg) {
  const key = S.param || "bot";
  const bot = key === "bot";
  const mi = bot ? {name:"Search everything", desc:"ReconX recognises what you typed and follows every lead it finds"} : (modInfo(key) || {name:key, desc:""});
  const m = bot ? {i:"bolt", c:"#5b8cff", ph:"Anything — username, email, domain, IP, phone…"} : M(key);
  const custom = ["discord","minecraft","mcserver"].includes(key);
  pg.className = "page" + (custom ? "" : "");
  const exs = (m.ex || []).map(e => `<span class="tag" onclick="$('#modQ').value='${esc(e)}';modRun()">${esc(e)}</span>`).join("");
  const consoleBtn = m.console ? `<button class="btn" onclick="launch('${m.console}', $('#modQ').value)">${ic("terminal")} Open interactive view</button>` : "";
  const pick = m.pick ? `<button class="btn" onclick="pickFile('${m.pick}')">${ic("folder")} Browse…</button>` : "";
  if (custom) {
    pg.innerHTML = `<div id="modTop" class="center-hero">
      <div class="mark" style="color:${m.c};width:60px;height:60px">${ic(m.i)}</div>
      <h1>${key === "discord" ? "Who's behind this Discord ID?" : key === "minecraft" ? "Which player do you want to look up?" : "Which server do you want to scan?"}</h1>
      <div class="sub">${esc(mi.desc)}</div>
      <div class="bigsearch"><span class="ic">${ic("search")}</span><input id="modQ" placeholder="${esc(m.ph)}" onkeydown="if(event.key==='Enter')modRun()"><button class="go" id="modGo" onclick="modRun()">${ic("search")}</button></div>
      <div class="meta">${exs}</div></div>
      <div class="card progress" id="prog"></div><div id="modErr"></div><div class="results" id="modRes"></div>`;
  } else {
    pg.innerHTML = `<div class="modhead"><div class="tic" style="color:${m.c}">${ic(m.i)}</div><div class="grow"><h1 class="ttl">${esc(mi.name)}</h1><div class="sub">${esc(mi.desc)}</div></div>${consoleBtn}</div>
      <div class="runbar row"><div class="bigsearch grow" style="height:52px"><span class="ic">${ic("search")}</span><input id="modQ" placeholder="${esc(m.ph)}" onkeydown="if(event.key==='Enter')modRun()"><button class="go" id="modGo" onclick="modRun()" style="width:40px;height:40px">${ic("arrow")}</button></div>${pick}</div>
      <div class="meta row" style="margin-top:10px;gap:6px">${exs}</div>
      <div class="card progress" id="prog"></div><div id="modErr"></div><div class="results" id="modRes"></div>`;
  }
  const owner = {
    tick(j, log) {
      const p = $("#prog"); if (!p) return;
      const go_ = $("#modGo");
      if (j.running && j.kind === key) {
        p.classList.add("on");
        if (!$("#progSt", p)) p.innerHTML = `<div class="row"><div class="radar"></div><div class="grow"><div class="st" id="progSt"></div><div class="el" id="progEl"></div></div>
          <button class="btn sm" onclick="$('#log').classList.toggle('on')">${ic("terminal")} Log</button><button class="btn sm hot" onclick="stop()">${ic("stop")} Stop</button></div><div class="log" id="log"></div>`;
        $("#progSt").textContent = j.status || "Searching…";
        $("#progEl").textContent = `${(j.elapsed || 0).toFixed(1)}s · ${log.length} lines of output`;
        const lg = $("#log"); const stick = lg.scrollTop + lg.clientHeight >= lg.scrollHeight - 30;
        lg.textContent = log.slice(-400).join("\n").replace(/\x1b\[[0-9;?]*[A-Za-z]/g, ""); if (stick) lg.scrollTop = lg.scrollHeight;
        if (go_) { go_.classList.add("stop"); go_.innerHTML = ic("stop"); go_.onclick = stop; }
      }
    },
    done(j) {
      if (j.kind !== key) return;
      const p = $("#prog"); if (p) { p.classList.remove("on"); p.innerHTML = ""; }
      const go_ = $("#modGo"); if (go_) { go_.classList.remove("stop"); go_.innerHTML = ic(custom ? "search" : "arrow"); go_.onclick = modRun; }
      showModResults(key, S.lastResults[key]);
    }
  };
  window.modRun = () => run(key, $("#modQ").value, owner);
  S.owner = (S.job && S.job.running && S.job.kind === key) ? owner : S.owner;
  if (S.job && S.job.running && S.job.kind === key) { S.owner = owner; owner.tick(S.job, S.log); $("#modQ").value = S.job.target || ""; }
  else if (S.lastResults[key]) { $("#modQ").value = S.lastResults[key].target || ""; showModResults(key, S.lastResults[key]); }
  if (!(S.job && S.job.running)) setTimeout(() => $("#modQ")?.focus(), 30);
}
function showModResults(key, r) {
  if (!r) return;
  const box = $("#modRes"); if (!box) return;
  $("#modErr").innerHTML = r.error ? `<div class="err">${esc(r.error)}</div>` : "";
  $("#page").classList.toggle("compact", true);
  let html = "";
  if (r.bot && r.bot.entities && r.bot.entities.length) html += renderBot(r.bot, r.results);
  html += r.results.map(x => renderResult(x)).join("");
  box.innerHTML = html || `<div class="card empty">${ic("search")}<b>Nothing came back</b>Try another spelling or a different module.</div>`;
  hydrate(box);
}
async function pickFile(mode) { try { const r = await api("pick", {mode}); if (r.path) $("#modQ").value = r.path; } catch (e) { toast(e.message); } }
async function launch(what, arg) { try { await api("launch", {what, arg: arg || ""}); toast("Opened in a terminal window"); } catch (e) { toast(e.message); } }

/* ══ result renderers ════════════════════════════════════════════════ */
function renderResult(r) {
  const v = r.data && r.data.view;
  if (v === "discord") return renderDiscord(r);
  if (v === "minecraft") return renderMinecraft(r);
  if (v === "mcserver") return renderServer(r);
  if (v === "breaches") return renderBreaches(r);
  return renderGeneric(r);
}
function refresh(i) { const r = S.recent.find(x => x.index === i); if (r) run(r.kind, r.target, S.lastOwner, true); }
function resActions(r) {
  return `<div class="res-actions">${r.cached ? `<span class="pill" title="Same search a moment ago — answered instantly">${ic("clock")} Cached</span><button class="btn sm ghost" onclick="refresh(${r.index})">${ic("refresh")} Refresh</button>` : ""}<button class="btn sm" onclick="addToCase(${r.index})">${ic("folderplus")} Add to case</button>
    <button class="btn sm ghost" onclick="copy(JSON.stringify(S.recent.find(x=>x.index===${r.index})||{},null,1))">${ic("copy")} JSON</button></div>`;
}
function val(f) {
  const v = esc(f.value);
  return f.url ? `<span class="lnk" data-url="${esc(f.url)}">${v}</span>` : v;
}
function renderGeneric(r) {
  const m = M(r.type), secs = [];
  for (const f of r.findings || []) { let s = secs.find(x => x.n === f.section); if (!s) secs.push(s = {n: f.section, f: []}); s.f.push(f); }
  return `<div class="card res">
    <div class="res-h">${r.avatar ? `<img class="av" src="${r.avatar}">` : `<div class="tic" style="color:${m.c};width:46px;height:46px;border-radius:12px;display:grid;place-items:center;background:#ffffff08">${ic(m.i)}</div>`}
      <div class="ttl grow"><b>${esc(r.title || r.type)}</b><small>${esc(r.target)} · ${ago(r.time)}</small></div>
      ${r.hits ? `<span class="tag ok">${r.hits} hit${r.hits === 1 ? "" : "s"}</span>` : `<span class="tag">no hits</span>`}${resActions(r)}</div>
    <div class="res-body">${secs.map(s => `<div class="kvsec"><div class="k">${esc(s.n || "Result")}</div>${s.f.map(f => `<div class="kv ${f.hit ? "hit" : ""}"><span>${esc(f.key)}</span><span>${val(f)}</span></div>`).join("")}</div>`).join("")}
    ${(r.notes || []).length ? `<div class="notes">${r.notes.slice(0, 30).map(n => `<div>${esc(n.text).replace(/\x1b\[[0-9;?]*[A-Za-z]/g, "")}</div>`).join("")}</div>` : ""}
    ${!(r.findings || []).length && !(r.notes || []).length ? `<div class="empty" style="padding:24px">Nothing found.</div>` : ""}</div></div>`;
}
function renderBot(b, results) {
  const prof = Object.entries(b.profile || {});
  return `<div class="card pad"><div class="spread"><div><div class="k">Investigation</div><b style="font-size:18px">${b.entities.length} leads followed</b></div></div>
    ${prof.length ? `<div style="margin-top:12px">${prof.map(([k, v]) => `<div class="kv"><span>${esc(k)}</span><span>${esc(Array.isArray(v) ? v.join(", ") : v)}</span></div>`).join("")}</div>` : ""}
    <div class="chips" style="margin-top:14px">${b.entities.map(e => `<span class="tag ${e.hits ? "ok" : ""}" title="via ${esc(e.via)}">${esc(e.kind)} · ${esc(e.value)}${e.hits ? " · " + e.hits : ""}</span>`).join("")}</div></div>`;
}
function hydrate(el) {
  $$(".lnk[data-url]", el).forEach(a => a.onclick = () => openUrl(a.dataset.url));
  $$(".mc3d[data-skin]", el).forEach(skin3d);
  $$("canvas[data-head]", el).forEach(drawHead);
  $$("canvas[data-cape]", el).forEach(drawCape);
  $$("img[data-fallback]", el).forEach(i => i.onerror = () => { i.replaceWith(Object.assign(document.createElement("div"), {className: "blogo none", textContent: i.dataset.fallback})); });
}

/* discord */
function renderDiscord(r) {
  const d = r.data;
  if (!d.found) return `<div class="card empty">${ic("discord")}<b>Nothing found</b>${esc(d.type === "invite" ? "That invite is not valid." : "No such user.")}</div>`;
  if (d.type === "invite") {
    const g = d.guild;
    return `<div class="card dprof">
      <div class="banner" style="${g.banner ? `background-image:url(${g.banner})` : ""}"></div>
      <div class="head"><img class="guild-ic" src="${g.icon || ""}"><div class="names"><b>${esc(g.name)}</b><span>discord.gg/${esc(d.code)} ${g.vanity ? "· vanity " + esc(g.vanity) : ""}</span></div><div class="grow"></div><div style="padding-bottom:12px">${resActions(r)}</div></div>
      <div class="dgrid"><div class="dtable">
        ${kvs([["Server ID", g.id], ["Created", g.created ? new Date(g.created).toUTCString().replace("GMT","UTC") : ""], ["Members", fmt(d.members)], ["Online", fmt(d.online)], ["Boosts", g.boosts],
               ["Verification", g.verification], ["Invite channel", d.channel ? "#" + d.channel : ""], ["Expires", d.expires || "never"],
               ["Created by", d.inviter ? `${d.inviter.global_name || d.inviter.username} (@${d.inviter.username}) · ${d.inviter.id}` : ""]])}
        ${g.description ? `<div class="kv"><span>Description</span><span>${esc(g.description)}</span></div>` : ""}</div>
        <div class="dside"><div class="card"><div class="k">Online now</div><b style="font-size:28px">${short(Math.max(0, d.online))}</b>
          <div class="pbar"><i style="width:${d.members > 0 ? Math.min(100, d.online / d.members * 100) : 0}%"></i></div><small style="color:var(--faint)">of ${fmt(d.members)} members</small></div>
          <div class="card"><div class="k">Features</div><div class="chips" style="margin-top:8px">${(g.features || []).slice(0, 24).map(f => `<span class="tag">${esc(f.toLowerCase().replace(/_/g, " "))}</span>`).join("")}</div></div></div></div></div>`;
  }
  const created = new Date(d.created);
  const bits = 64, total = 22 + 42;
  return `<div class="card dprof">
    <div class="banner" style="${d.banner ? `background-image:url(${d.banner})` : d.accent ? `background:linear-gradient(135deg,${esc(d.accent)},#0d0d14)` : ""}"></div>
    <div class="head"><div class="avw ${d.decoration ? "deco" : ""}"><img src="${d.avatar || ""}"></div>
      <div class="names"><b>${esc(d.global_name || d.username || "Discord user")}</b><span>${d.username ? "@" + esc(d.username) : "ID " + esc(d.id)}${d.bot ? ' <span class="tag cy">BOT</span>' : ""}</span></div>
      <div class="grow"></div><div style="padding-bottom:12px">${resActions(r)}</div></div>
    <div class="dgrid"><div class="dtable">
      ${d.source === "id" ? `<div class="notes" style="margin:0 0 12px">Only what the ID itself reveals. Add a Discord bot token in <span class="lnk" onclick="go('settings')">Settings</span> to see the full profile.</div>` : ""}
      ${kvs([["Username", d.username ? "@" + d.username : ""], ["Display name", d.global_name], ["User ID", d.id],
             ["Created", created.toISOString().slice(0, 16).replace("T", " ") + " UTC"], ["Account age", fmt(d.age_days) + " days"]])}
      ${d.source !== "id" ? kvs([["Badges", d.badges.length ? d.badges.join(", ") : "none"],
             ["Nitro", d.nitro ? `yes (${d.perks.join(", ")} in use)` : (d.perks.length ? "perks: " + d.perks.join(", ") : "no sign of it")],
             ["Avatar decoration", d.decoration ? "yes" : "no"], ["Display name style", d.name_style ? "custom font & effect" : "default"],
             ["Server tag", d.tag]]) +
        (d.accent ? `<div class="kv"><span>Profile colour</span><span><i class="swatch" style="background:${esc(d.accent)}"></i>${esc(d.accent)}</span></div>` : "") +
        kvs([["Avatar", d.avatar_custom ? (d.avatar_animated ? "custom (animated)" : "custom") : "default"], ["Banner", d.banner ? (d.banner_animated ? "custom (animated)" : "custom") : "none"]]) : ""}
    </div>
    <div class="dside">
      <div class="card"><div class="k">Account age</div><b style="font-size:30px">${(d.age_days / 365.25).toFixed(1)}<small style="font-size:14px;color:var(--faint)"> years</small></b>
        <div class="pbar"><i style="width:${Math.min(100, d.age_days / 4500 * 100)}%;background:linear-gradient(90deg,#7d87ff,#a9c2ff)"></i></div><small style="color:var(--faint)">since ${created.toUTCString().slice(5, 16)}</small></div>
      ${d.badges && d.badges.length ? `<div class="card"><div class="k">Badges</div><div class="badges" style="margin-top:8px">${d.badges.map(b => `<span class="tag ${b === "Nitro" ? "acc" : "cy"}">${esc(b)}</span>`).join("")}</div></div>` : ""}
      <div class="card"><div class="k">Snowflake anatomy</div>
        <div class="snow"><div style="flex:42;background:#5865f2">timestamp · 42 bits</div><div style="flex:5;background:#5b8cff" title="worker ${d.worker}">${d.worker}</div><div style="flex:5;background:#22a6b3" title="process ${d.process}">${d.process}</div><div style="flex:12;background:#2e8b57" title="increment">#${d.increment}</div></div>
        <small style="color:var(--faint);display:block;margin-top:8px">worker ${d.worker} · process ${d.process} · increment ${d.increment}</small></div>
    </div></div></div>`;
}
function kvs(rows) { return rows.filter(r => r[1] !== "" && r[1] != null).map(r => `<div class="kv"><span>${esc(r[0])}</span><span>${esc(r[1])}</span></div>`).join(""); }

/* minecraft */
function renderMinecraft(r) {
  const d = r.data;
  if (!d.found) return `<div class="card empty">${ic("cube")}<b>No such player</b>No Minecraft Java account matches “${esc(d.query)}”.</div>`;
  const names = d.names || [];
  return `<div class="card" style="overflow:hidden">
    <div class="mcwrap">
      <div class="mcskin" id="skinbox">${d.skin ? `<div class="mc3d" data-skin="${d.skin}" data-slim="${d.model === "slim" ? 1 : 0}"${d.cape ? ` data-cape="${d.cape}"` : ""}></div>
        <div class="mcctl"><button class="on" data-k="walk" title="Walk">${ic("activity")}</button><button class="on" data-k="spin" title="Spin">${ic("refresh")}</button><button data-k="reset" title="Front view">${ic("user")}</button></div>
        <span class="hint">drag to turn · scroll to zoom</span>` : `<div class="empty">No skin</div>`}</div>
      <div><div class="row" style="gap:8px;color:#5fd068;font-weight:600;font-size:13px">${ic("cube")} Minecraft Java account</div>
        <div class="mcname">${d.skin ? `<canvas class="mchead" data-head="${d.skin}" width="8" height="8"></canvas>` : ""}${esc(d.name)}</div>
        <div class="mcfields">
          <div><div class="k">UUID</div><div class="v">${esc(d.uuid)}</div><button class="btn sm copy" onclick="copy('${esc(d.uuid)}')">${ic("copy")} Copy</button></div>
          <div><div class="k">Short UUID</div><div class="v">${esc(d.uuid_short)}</div><button class="btn sm copy" onclick="copy('${esc(d.uuid_short)}')">${ic("copy")} Copy</button></div>
          <div><div class="k">Skin model</div><div class="v">${d.model === "slim" ? "Slim (Alex)" : "Classic (Steve)"}</div></div>
          <div><div class="k">Names used</div><div class="v">${names.length}</div></div></div>
        <div class="row" style="margin-top:16px;flex-wrap:wrap">
          <button class="btn sm" onclick="openUrl('https://namemc.com/profile/${esc(d.uuid)}')">NameMC</button>
          <button class="btn sm" onclick="openUrl('https://laby.net/@${esc(d.name)}')">LABY</button>
          ${d.skin ? `<a class="btn sm" download="${esc(d.name)}-skin.png" href="${d.skin}">${ic("dl")} Download skin</a>` : ""}
          ${resActions(r)}</div></div></div>
    <div class="statsrow" style="padding:0 22px">
      <div class="card statbox"><b>${names.length}</b><small>username${names.length === 1 ? "" : "s"}</small></div>
      <div class="card statbox"><b>${d.cape ? "Yes" : "None"}</b><small>cape</small>${d.cape ? `<canvas data-cape="${d.cape}" width="10" height="16" style="float:right;width:30px;height:48px;image-rendering:pixelated;margin-top:-34px"></canvas>` : ""}</div>
      <div class="card statbox"><b>${d.model === "slim" ? "Slim" : "Classic"}</b><small>skin model</small></div></div>
    <div style="display:grid;grid-template-columns:1fr 1fr;gap:14px;padding:16px 22px 22px">
      <div class="card timeline"><b>Username history</b><div class="tl" style="margin-top:12px">${names.map((n, i) => `<div class="${i === 0 ? "cur" : ""}"><b>${esc(n.name)}</b><small>${i === 0 ? "Current" + (n.since ? " · since " + esc(n.since) : "") : n.since ? "since " + esc(n.since) : "Earlier name"}</small></div>`).join("")}</div>
        ${names.length <= 1 ? `<small style="color:var(--faint);display:block;margin-top:10px">Mojang no longer publishes name history; ReconX asks a public mirror, which knows this name only.</small>` : ""}</div>
      <div class="card timeline"><b>Skin</b><div style="margin-top:12px;display:flex;gap:14px;align-items:center">${d.skin ? `<img src="${d.skin}" style="width:128px;image-rendering:pixelated;background:#0b0b11;border-radius:8px;border:1px solid var(--line)">` : ""}
        <small style="color:var(--faint);word-break:break-all">${esc(d.skin_url || "Default skin")}</small></div></div></div></div>`;
}
function loadImg(src) { return new Promise((ok, no) => { const i = new Image(); i.onload = () => ok(i); i.onerror = no; i.src = src; }); }
async function drawHead(cv) { const im = await loadImg(cv.dataset.head); const c = cv.getContext("2d"); c.imageSmoothingEnabled = false; c.drawImage(im, 8, 8, 8, 8, 0, 0, 8, 8);
  const t = document.createElement("canvas"); t.width = 8; t.height = 8; const x = t.getContext("2d"); x.drawImage(im, 40, 8, 8, 8, 0, 0, 8, 8);
  const a = x.getImageData(0, 0, 8, 8).data; let clear = false; for (let i = 3; i < a.length; i += 4) if (a[i] < 128) clear = true;
  if (clear || im.height === 64) c.drawImage(t, 0, 0); }
async function drawCape(cv) { const im = await loadImg(cv.dataset.cape); const c = cv.getContext("2d"); c.imageSmoothingEnabled = false; c.drawImage(im, 1, 1, 10, 16, 0, 0, 10, 16); }
// The player as a real 3D model: every body part is a box whose six faces are cut from the skin
// texture (Minecraft's own UV layout), with the second layer (hat, jacket, sleeves, trousers) as a
// slightly bigger box around it. Drag to turn, scroll to zoom; the arms and legs swing as it walks.
const MCPX = 7;   // screen pixels per skin pixel
function legacyTo64(im) {   // 64×32 skins: build the left arm and leg by mirroring the right ones, as Minecraft does
  const c = document.createElement("canvas"); c.width = 64; c.height = 64; const x = c.getContext("2d"); x.imageSmoothingEnabled = false;
  x.drawImage(im, 0, 0);
  const flip = (sx, sy, w, h, dx, dy) => { x.save(); x.translate(dx + w, dy); x.scale(-1, 1); x.drawImage(im, sx, sy, w, h, 0, 0, w, h); x.restore(); };
  const limb = (u, v, w, h, d, du, dv) => {
    flip(u + d, v, w, d, du + d, dv); flip(u + d + w, v, w, d, du + d + w, dv);                         // top, bottom
    flip(u + d + w, v + d, d, h, du, dv + d); flip(u + d, v + d, w, h, du + d, dv + d);                 // left→right, front
    flip(u, v + d, d, h, du + d + w, dv + d); flip(u + 2 * d + w, v + d, w, h, du + 2 * d + w, dv + d); // right→left, back
  };
  limb(0, 16, 4, 12, 4, 16, 48);    // leg
  limb(40, 16, 4, 12, 4, 32, 48);   // arm
  return c.toDataURL();
}
function mcBox(tex, tw, th, u, v, w, h, d, grow, cls) {
  const S = MCPX, f = (fu, fv, fw, fh, tr) => `<i style="width:${fw*S}px;height:${fh*S}px;left:${-fw*S/2}px;top:${-fh*S/2}px;background-image:${tex};background-size:${tw*S}px ${th*S}px;background-position:${-fu*S}px ${-fv*S}px;transform:${tr}"></i>`;
  const g = grow ? `scale3d(${(w+grow)/w},${(h+grow)/h},${(d+grow)/d})` : "";
  return `<div class="cube${cls ? " " + cls : ""}" style="transform:${g}">` +
    f(u+d, v+d, w, h, `translateZ(${d*S/2}px)`) + f(u+2*d+w, v+d, w, h, `rotateY(180deg) translateZ(${d*S/2}px)`) +
    f(u, v+d, d, h, `rotateY(-90deg) translateZ(${w*S/2}px)`) + f(u+d+w, v+d, d, h, `rotateY(90deg) translateZ(${w*S/2}px)`) +
    f(u+d, v, w, d, `rotateX(90deg) translateZ(${h*S/2}px)`) + f(u+d+w, v, w, d, `rotateX(-90deg) translateZ(${h*S/2}px)`) + `</div>`;
}
async function skin3d(el) {
  let im = await loadImg(el.dataset.skin); const slim = el.dataset.slim === "1";
  let src = el.dataset.skin, hat = true;
  if (im.height === 32) {   // old skins: a fully opaque hat layer is ignored by the game too
    const t = document.createElement("canvas"); t.width = 32; t.height = 16; const x = t.getContext("2d"); x.drawImage(im, 32, 0, 32, 16, 0, 0, 32, 16);
    const a = x.getImageData(0, 0, 32, 16).data; hat = false; for (let i = 3; i < a.length; i += 4) if (a[i] < 128) { hat = true; break; }
    src = legacyTo64(im);
  }
  const T = `url('${src}')`, S = MCPX, aw = slim ? 3 : 4, B = (...a) => mcBox(T, 64, 64, ...a);
  // joints: [class, pivot x/y, box offset from the pivot, inner box, outer box]
  const part = (cls, px, py, ox, oy, inner, outer) => `<div class="joint ${cls}" style="--px:${px*S}px;--py:${py*S}px"><div class="off" style="transform:translate3d(${ox*S}px,${oy*S}px,0)">${inner}${outer || ""}</div></div>`;
  let cape = "";
  if (el.dataset.cape) cape = `<div class="joint cape" style="--px:0px;--py:${-8*S}px"><div class="off" style="transform:translate3d(0,${8*S}px,${-2.6*S}px) rotateY(180deg)">${mcBox(`url('${el.dataset.cape}')`, 64, 32, 0, 0, 10, 16, 1, 0)}</div></div>`;
  el.innerHTML = `<div class="scene">
    ${part("head", 0, -8, 0, -4, B(0, 0, 8, 8, 8, 0), hat ? B(32, 0, 8, 8, 8, 1, "outer") : "")}
    ${part("body", 0, -2, 0, 0, B(16, 16, 8, 12, 4, 0), B(16, 32, 8, 12, 4, .5, "outer"))}
    ${part("armR", -(4 + aw / 2), -7, 0, 5, B(40, 16, aw, 12, 4, 0), B(40, 32, aw, 12, 4, .5, "outer"))}
    ${part("armL", 4 + aw / 2, -7, 0, 5, B(32, 48, aw, 12, 4, 0), B(48, 48, aw, 12, 4, .5, "outer"))}
    ${part("legR", -2, 4, 0, 6, B(0, 16, 4, 12, 4, 0), B(0, 32, 4, 12, 4, .5, "outer"))}
    ${part("legL", 2, 4, 0, 6, B(16, 48, 4, 12, 4, 0), B(0, 48, 4, 12, 4, .5, "outer"))}
    ${cape}<div class="shadow"></div></div>`;
  const sc = $(".scene", el), J = k => $(".joint." + k, el), box = el.parentElement;
  const st = {yaw: -28, pitch: -8, zoom: 1, walk: true, spin: true, drag: null, vel: 0, t: 0};
  $$(".mcctl button", box).forEach(b => b.onclick = () => {
    const k = b.dataset.k;
    if (k === "reset") { st.yaw = 0; st.pitch = 0; st.zoom = 1; st.vel = 0; return; }
    st[k] = !st[k]; b.classList.toggle("on", st[k]);
  });
  el.onpointerdown = e => { st.drag = {x: e.clientX, y: e.clientY, yaw: st.yaw, pitch: st.pitch, lx: e.clientX, lt: performance.now()}; st.vel = 0; el.setPointerCapture(e.pointerId); el.classList.add("grab"); };
  el.onpointermove = e => { if (!st.drag) return; const D = st.drag, now = performance.now();
    st.yaw = D.yaw + (e.clientX - D.x) * .6; st.pitch = Math.max(-35, Math.min(35, D.pitch - (e.clientY - D.y) * .4));
    st.vel = (e.clientX - D.lx) * .6 / Math.max(8, now - D.lt) * 16; D.lx = e.clientX; D.lt = now; };
  el.onpointerup = el.onpointercancel = () => { st.drag = null; el.classList.remove("grab"); };
  el.onwheel = e => { e.preventDefault(); st.zoom = Math.max(.6, Math.min(1.7, st.zoom * (e.deltaY < 0 ? 1.08 : .93))); };
  let last = performance.now();
  const frame = now => {
    if (!document.body.contains(el)) return;
    const dt = Math.min(.05, (now - last) / 1000); last = now;
    if (!st.drag) { if (Math.abs(st.vel) > .05) { st.yaw += st.vel; st.vel *= .94; } else if (st.spin) st.yaw += dt * 22; }
    if (st.walk) st.t += dt * 6;
    const sw = st.walk ? Math.sin(st.t) : 0, bob = st.walk ? Math.abs(Math.cos(st.t)) * .5 * S : 0;
    sc.style.transform = `translateY(${18 - bob}px) scale(${st.zoom}) rotateX(${st.pitch}deg) rotateY(${st.yaw}deg)`;
    J("armR").style.transform = `translate3d(var(--px),var(--py),0) rotateX(${sw * 38}deg) rotateZ(${4}deg)`;
    J("armL").style.transform = `translate3d(var(--px),var(--py),0) rotateX(${-sw * 38}deg) rotateZ(${-4}deg)`;
    J("legR").style.transform = `translate3d(var(--px),var(--py),0) rotateX(${-sw * 34}deg)`;
    J("legL").style.transform = `translate3d(var(--px),var(--py),0) rotateX(${sw * 34}deg)`;
    J("head").style.transform = `translate3d(var(--px),var(--py),0) rotateY(${Math.sin(st.t * .25) * 10}deg)`;
    const c = J("cape"); if (c) c.style.transform = `translate3d(var(--px),var(--py),0) rotateX(${-(8 + (st.walk ? 14 + Math.sin(st.t * 2) * 4 : 0))}deg)`;
    requestAnimationFrame(frame);
  };
  requestAnimationFrame(frame);
}

/* minecraft server */
const MCC = {"0":"#000000","1":"#0000AA","2":"#00AA00","3":"#00AAAA","4":"#AA0000","5":"#AA00AA","6":"#FFAA00","7":"#AAAAAA","8":"#555555","9":"#5555FF","a":"#55FF55","b":"#55FFFF","c":"#FF5555","d":"#FF55FF","e":"#FFFF55","f":"#FFFFFF"};
function motdHtml(s) {
  let out = "", col = "#AAAAAA", b = false, it = false, u = false, st = false, ob = false, buf = "";
  const flush = () => { if (!buf) return; const css = `color:${col};${b ? "font-weight:800;" : ""}${it ? "font-style:italic;" : ""}${u || st ? `text-decoration:${u ? "underline " : ""}${st ? "line-through" : ""};` : ""}`;
    out += `<span style="${css}"${ob ? ' class="ob"' : ""}>${esc(buf)}</span>`; buf = ""; };
  for (let i = 0; i < s.length; i++) {
    if (s[i] === "§" && i + 1 < s.length) {
      flush(); const k = s[i + 1].toLowerCase();
      if (k === "#" && i + 7 < s.length) { col = "#" + s.substr(i + 2, 6); b = it = u = st = ob = false; i += 7; continue; }
      if (MCC[k]) { col = MCC[k]; b = it = u = st = ob = false; } else if (k === "l") b = true; else if (k === "o") it = true; else if (k === "n") u = true;
      else if (k === "m") st = true; else if (k === "k") ob = true; else if (k === "r") { col = "#AAAAAA"; b = it = u = st = ob = false; }
      i++; continue;
    }
    buf += s[i];
  }
  flush(); return out;
}
function renderServer(r) {
  const d = r.data;
  const pct = d.max > 0 ? Math.min(100, d.players / d.max * 100) : 0;
  const tiles = [["Version", d.version || "—"], ["Software", d.software || "unknown"], ["Ping", d.ping >= 0 ? d.ping + " ms" : "—"],
    ["Anticheat", d.anticheat ? d.anticheat : "not detected", d.anticheat_how], ["Edition", d.edition], ["IP", d.ip ? d.ip + ":" + d.port : "—"],
    ["SRV record", d.srv || "none"], ["Protocol", d.protocol >= 0 ? d.protocol : "—"],
    ["Location", d.geo ? `${d.geo.flag || ""} ${d.geo.city || ""}, ${d.geo.country || ""}` : "—"], ["Network", d.geo ? `${d.geo.org || d.geo.isp || ""} ${d.geo.asn ? "· AS" + d.geo.asn : ""}` : "—"],
    ["Secure chat", d.secure_chat ? "enforced" : "not enforced"], ["EULA blocked", d.eula_blocked ? "YES — blocked by Mojang" : "no"]];
  return `<div class="card srv">
    <div class="srv-top">${d.favicon ? `<img class="srv-ic" src="${d.favicon}">` : `<div class="srv-ic" style="display:grid;place-items:center;color:var(--faint)">${ic("server")}</div>`}
      <div class="grow"><div class="row" style="gap:10px"><b style="font-size:26px;font-weight:800">${esc(d.address)}</b>
        ${d.online ? `<span class="tag ok"><span class="live-dot"></span>ONLINE</span>` : `<span class="tag hot">OFFLINE</span>`}
        ${d.ip ? `<button class="btn sm" onclick="copy('${esc(d.address)}')">${ic("copy")} Copy IP</button>` : ""}</div>
        ${d.motd ? `<div class="motd">${motdHtml(d.motd)}</div>` : ""}
        ${d.players >= 0 ? `<div class="players spread"><span><b style="font-size:18px">${fmt(d.players)}</b> <span style="color:var(--faint)">/ ${fmt(d.max)} players online</span></span><span style="color:var(--faint)">${pct.toFixed(1)}%</span></div><div class="pbar"><i style="width:${pct}%"></i></div>` : ""}
      </div></div>
    <div class="srvgrid">${tiles.map(t => `<div class="card"><div class="k">${t[0]}</div><b ${t[0] === "Anticheat" && d.anticheat ? 'style="color:var(--warn)"' : ""}>${esc(t[1])}</b>${t[2] ? `<small style="color:var(--faint)">${esc(t[2])}</small>` : ""}</div>`).join("")}</div>
    ${d.plugins.length ? `<div style="padding:0 22px 18px"><div class="k" style="margin-bottom:8px">Plugins · ${d.plugins.length}</div><div class="chips">${d.plugins.map(p => `<span class="tag acc">${esc(p)}</span>`).join("")}</div></div>` : ""}
    ${d.mods.length ? `<div style="padding:0 22px 18px"><div class="k" style="margin-bottom:8px">Mods · ${d.mods.length}</div><div class="chips">${d.mods.map(p => `<span class="tag cy">${esc(p)}</span>`).join("")}</div></div>` : ""}
    ${d.sample.length ? `<div style="padding:0 22px 18px"><div class="k" style="margin-bottom:8px">Players online (sample)</div><div class="chips">${d.sample.map(p => `<span class="tag" style="cursor:pointer" onclick="go('m/minecraft');setTimeout(()=>{$('#modQ').value='${esc(p)}';modRun()},60)">${esc(p)}</span>`).join("")}</div></div>` : ""}
    <div style="padding:0 22px 22px" class="row">${resActions(r)}<button class="btn sm ghost" onclick="openUrl('https://mcsrvstat.us/server/${esc(d.address)}')">${ic("ext")} mcsrvstat</button></div></div>`;
}

/* breaches (result of a search) */
function renderBreaches(r) {
  const d = r.data;
  if (d.mode === "password") {
    const bad = d.password_count > 0;
    return `<div class="card pwbig" style="${bad ? "border-color:#ef444455;background:radial-gradient(ellipse at 50% 0%,#ef444422,transparent 70%)" : "border-color:#34d39944;background:radial-gradient(ellipse at 50% 0%,#34d3991a,transparent 70%)"}">
      <div style="color:${bad ? "var(--hot)" : "var(--ok)"};width:44px;margin:0 auto 10px">${ic(bad ? "warn" : "check")}</div>
      <b style="color:${bad ? "#f87171" : "var(--ok)"}">${d.password_count < 0 ? "No answer" : bad ? fmt(d.password_count) + " times" : "Not found"}</b>
      <div class="sub">${d.password_count < 0 ? "Pwned Passwords did not answer — try again." : bad ? "This password appears in known breaches. Don't use it anywhere." : "This password isn't in any known breach. That alone doesn't make it strong."}</div>
      <small style="display:block;margin-top:14px;color:var(--faint)">Only the first 5 characters of its SHA-1 hash left this computer (k-anonymity). Nothing was saved.</small></div>`;
  }
  const f = d.found || [], total = f.reduce((a, b) => a + (b.count || 0), 0);
  const classes = {}; f.forEach(b => (b.classes || []).forEach(c => classes[c] = (classes[c] || 0) + 1));
  const top = Object.entries(classes).sort((a, b) => b[1] - a[1]).slice(0, 10);
  return `<div class="bsum">
      <div class="card statbox" style="${f.length ? "border-color:#ef444444" : ""}"><b style="color:${f.length ? "#f87171" : "var(--ok)"}">${f.length}</b><small>breach${f.length === 1 ? "" : "es"} ${d.mode === "email" ? "with this email" : "of this site"}</small></div>
      <div class="card statbox"><b>${short(total)}</b><small>accounts exposed in them</small></div>
      <div class="card statbox"><b>${f.length ? esc((f.map(b => b.date).filter(Boolean).sort().pop() || "—").slice(0, 7)) : "—"}</b><small>most recent breach</small></div></div>
    ${top.length ? `<div class="card pad"><div class="k" style="margin-bottom:10px">What leaked</div><div class="chips">${top.map(([c, n]) => `<span class="tag ${/password/i.test(c) ? "hot" : ""}">${esc(c)} · ${n}</span>`).join("")}</div></div>` : ""}
    <div class="row" style="justify-content:space-between"><small style="color:var(--faint)">Sources: ${esc((d.sources || []).join(", ") || "—")}</small>${resActions(r)}</div>
    ${f.length ? `<div class="grid bgrid">${f.map(breachCard).join("")}</div>` : `<div class="card empty">${ic("check")}<b>No known breaches</b>Nothing in the public breach lists for ${esc(d.query)}.</div>`}`;
}
function breachCard(b) {
  const id = (S.bIdx = (S.bIdx || 0) + 1); (S.bMap ||= {})[id] = b;
  return `<div class="card bcard glowcard" onclick="breachInfo(${id})"><div class="top">
      ${b.logo ? `<img class="blogo" loading="lazy" src="${img(b.logo)}" data-fallback="${esc((b.title || b.name || "?")[0])}">` : `<div class="blogo none">${esc((b.title || b.name || "?")[0])}</div>`}
      <div class="grow"><b>${esc(b.title || b.name)}</b><small>${esc(b.domain || "")} ${b.date ? "· " + esc(b.date) : ""}</small></div>
      ${b.count ? `<span class="cnt">${short(b.count)}</span>` : ""}</div>
    ${b.desc ? `<p>${esc(b.desc)}</p>` : ""}
    <div class="cls">${(b.classes || []).slice(0, 5).map(c => `<span class="tag ${/password/i.test(c) ? "hot" : ""}">${esc(c)}</span>`).join("")}${(b.classes || []).length > 5 ? `<span class="tag">+${b.classes.length - 5}</span>` : ""}</div></div>`;
}
function breachInfo(id) {
  const b = S.bMap[id]; if (!b) return;
  drawer(`<div class="spread"><div class="row">${b.logo ? `<img class="blogo" src="${img(b.logo)}" data-fallback="${esc((b.title || "?")[0])}">` : ""}<div><h3 style="font-size:20px">${esc(b.title || b.name)}</h3><small style="color:var(--faint)">${esc(b.domain || "")}</small></div></div><button class="iconbtn" onclick="closeDrawer()">${ic("x")}</button></div>
    <div class="three" style="margin-top:18px"><div class="card statbox"><b style="font-size:20px">${short(b.count || 0)}</b><small>accounts</small></div><div class="card statbox"><b style="font-size:20px">${esc(b.date || "—")}</b><small>breached</small></div><div class="card statbox"><b style="font-size:20px">${esc(b.added || "—")}</b><small>added</small></div></div>
    <div class="chips" style="margin-top:14px">${b.verified ? '<span class="tag ok">verified</span>' : '<span class="tag warn">unverified</span>'}${b.sensitive ? '<span class="tag hot">sensitive</span>' : ""}${b.spam ? '<span class="tag">spam list</span>' : ""}${b.industry ? `<span class="tag">${esc(b.industry)}</span>` : ""}<span class="tag cy">${esc(b.source)}</span></div>
    <p style="margin-top:16px;color:#cfd1d8;line-height:1.6">${esc(b.desc || "No description.")}</p>
    <div class="k" style="margin:18px 0 8px">Data exposed</div><div class="chips">${(b.classes || []).map(c => `<span class="tag ${/password/i.test(c) ? "hot" : ""}">${esc(c)}</span>`).join("")}</div>
    ${b.domain ? `<div style="margin-top:20px" class="row"><button class="btn" onclick="openUrl('https://${esc(b.domain)}')">${ic("ext")} ${esc(b.domain)}</button><button class="btn" onclick="closeDrawer();go('breaches');setTimeout(()=>{S.brMode='domain';brSet();$('#brQ').value='${esc(b.domain)}';brRun()},80)">${ic("search")} Search this site</button></div>` : ""}`);
  hydrate($("#drawer"));
}

/* ══ BREACHES PAGE ═══════════════════════════════════════════════════ */
const BRMODES = [["auto","Auto Detect","wand"],["email","Email","mail"],["domain","Website","globe"],["password","Password","key"]];
function pBreaches(pg) {
  S.brMode ||= "auto";
  pg.className = "page";
  pg.innerHTML = `<div id="brTop" class="center-hero" style="min-height:${S.lastResults.breaches ? 0 : 340}px;padding-top:30px">
      <div class="mark">${LOGO(54)}</div><h1>What do you want to search?</h1>
      <div class="sub">Check an email address or website against every public breach, or see whether a password has leaked.</div>
      <div class="bigsearch"><div class="typesel"><button onclick="$('#brMenu').classList.toggle('on')"><span id="brLbl"></span>${ic("chev")}</button>
          <div class="menu" id="brMenu">${BRMODES.map(m => `<div data-m="${m[0]}" onclick="S.brMode='${m[0]}';brSet();$('#brMenu').classList.remove('on');$('#brQ').focus()">${ic(m[2])}${m[1]}</div>`).join("")}</div></div>
        <input id="brQ" onkeydown="if(event.key==='Enter')brRun()" autocomplete="off"><button class="go" id="brGo" onclick="brRun()">${ic("search")}</button></div>
      <div class="meta"><span class="counter"><i></i><span id="brCount">loading catalogue…</span></span></div></div>
    <div class="card progress" id="prog"></div><div id="modErr"></div><div class="results" id="modRes"></div>
    <div class="sec-h"><h2>All breaches<small id="catN"></small></h2>
      <div class="filters"><input class="input" id="catQ" placeholder="Filter by name, site or data" oninput="catDraw()" style="width:260px">
        <select class="input" id="catSort" onchange="catDraw()"><option value="date">Newest first</option><option value="count">Largest first</option><option value="name">A – Z</option><option value="added">Recently added</option></select>
        <select class="input" id="catCls" onchange="catDraw()"><option value="">Any data</option></select></div></div>
    <div class="grid bgrid" id="catGrid">${Array.from({length: 9}, () => `<div class="skel" style="height:150px"></div>`).join("")}</div>
    <div style="text-align:center;margin-top:18px"><button class="btn" id="catMore" style="display:none" onclick="S.catLimit+=60;catDraw()">Show more</button></div>`;
  brSet();
  const owner = {
    tick(j, log) { const p = $("#prog"); if (!p || j.kind !== "breaches") return; p.classList.add("on");
      p.innerHTML = `<div class="row"><div class="radar"></div><div class="grow"><div class="st">${esc(j.status || "Searching…")}</div><div class="el">${(j.elapsed || 0).toFixed(1)}s</div></div><button class="btn sm hot" onclick="stop()">${ic("stop")} Stop</button></div>`; },
    done(j) { if (j.kind !== "breaches") return; const p = $("#prog"); if (p) { p.classList.remove("on"); p.innerHTML = ""; } brShow(); }
  };
  window.brRun = () => { const q = $("#brQ").value.trim(); if (!q) return;
    const mode = S.brMode === "auto" ? "" : S.brMode + ":"; run("breaches", mode + q, owner);
    if (S.brMode === "password") $("#brQ").value = ""; };
  if (S.job && S.job.running && S.job.kind === "breaches") { S.owner = owner; owner.tick(S.job); }
  brShow(); loadCatalog();
}
function brSet() { const m = BRMODES.find(x => x[0] === S.brMode) || BRMODES[0]; const l = $("#brLbl"); if (!l) return;
  l.textContent = m[1]; $$("#brMenu div").forEach(d => d.classList.toggle("on", d.dataset.m === S.brMode));
  const q = $("#brQ"); q.type = S.brMode === "password" ? "password" : "text";
  q.placeholder = {auto:"Enter an email address or website…", email:"Enter an email address…", domain:"Enter a website, e.g. example.com…", password:"Enter a password (only a hash prefix is sent)…"}[S.brMode]; }
function brShow() { const r = S.lastResults.breaches; if (!r) return; const box = $("#modRes"); if (!box) return;
  $("#modErr").innerHTML = r.error ? `<div class="err">${esc(r.error)}</div>` : "";
  box.innerHTML = r.results.map(renderResult).join(""); hydrate(box); $("#brTop").style.minHeight = "0"; }
async function loadCatalog() {
  if (!S.catalog) { try { S.catalog = (await api("breach-catalog")).breaches || []; } catch (e) { $("#catGrid").innerHTML = `<div class="err">${esc(e.message)}</div>`; return; } }
  const cnt = $("#brCount"); if (!cnt) return;
  const total = S.catalog.reduce((a, b) => a + (b.count || 0), 0);
  cnt.textContent = `${fmt(S.catalog.length)} breaches · ${short(total)} accounts`;
  const cls = {}; S.catalog.forEach(b => (b.classes || []).forEach(c => cls[c] = (cls[c] || 0) + 1));
  $("#catCls").innerHTML = `<option value="">Any data</option>` + Object.entries(cls).sort((a, b) => b[1] - a[1]).slice(0, 60).map(([c, n]) => `<option>${esc(c)}</option>`).join("");
  S.catLimit = 60; catDraw();
}
function catDraw() {
  if (!S.catalog || !$("#catGrid")) return;
  const q = $("#catQ").value.toLowerCase(), so = $("#catSort").value, cl = $("#catCls").value;
  let L = S.catalog.filter(b => (!q || (b.title + " " + b.name + " " + b.domain + " " + (b.classes || []).join(" ")).toLowerCase().includes(q)) && (!cl || (b.classes || []).includes(cl)));
  L = L.slice().sort(so === "count" ? (a, b) => (b.count || 0) - (a.count || 0) : so === "name" ? (a, b) => (a.title || "").localeCompare(b.title || "") : so === "added" ? (a, b) => (b.added || "").localeCompare(a.added || "") : (a, b) => (b.date || "").localeCompare(a.date || ""));
  $("#catN").textContent = fmt(L.length);
  $("#catGrid").innerHTML = L.slice(0, S.catLimit).map(breachCard).join("") || `<div class="empty">No breach matches.</div>`;
  $("#catMore").style.display = L.length > S.catLimit ? "" : "none";
  hydrate($("#catGrid"));
}

/* ══ CASES ═══════════════════════════════════════════════════════════ */
const STAT = {open:{n:"Open",c:"#3b82f6",i:"folderplus"}, in_progress:{n:"In progress",c:"#a855f7",i:"doc"}, closed:{n:"Closed",c:"#22c55e",i:"check"},
              urgent:{n:"Urgent",c:"#ef4444",i:"warn"}, archived:{n:"Archived",c:"#f97316",i:"archive"}, all:{n:"All cases",c:"#5b8cff",i:"chart"}};
const CATN = {person:"Person",organization:"Organization",infrastructure:"Infrastructure",account:"Online account",incident:"Incident",gaming:"Gaming",other:"Other"};
async function loadCases() { try { S.cases = await api("cases"); } catch (e) { toast(e.message); S.cases = {cases: []}; } caseChip(); return S.cases; }
function caseChip() { let c = (S.cases?.cases || []).find(x => x.slug === S.cases.current);
  if (c && !c.searches && !c.notes && !c.description && (S.cases.cases || []).length === 1) c = null;   // the empty dated case the console makes
  $("#caseChip").innerHTML = `${ic("folder")}<span>${esc(c ? c.name : "No case")}</span>`; $("#caseChip").onclick = () => c ? go("case/" + c.slug) : go("cases"); }
async function pCases(pg) {
  pg.className = "page"; S.caseFilter ||= "all";
  pg.innerHTML = `<div class="spread"><div><h1 class="ttl">Cases</h1><div class="sub">Investigations, the evidence you found, and your notes on them.</div></div><button class="btn" onclick="newCaseModal()">New case</button></div>
    <div class="stack" id="stack"></div>
    <div class="filters" style="margin-top:22px"><input class="input grow" id="cq" placeholder="Search name, ID, evidence or notes" oninput="casesDraw()">
      <select class="input" id="cst" onchange="casesDraw()"><option value="">Any Status</option>${Object.entries(STAT).filter(([k]) => !["urgent","all"].includes(k)).map(([k, v]) => `<option value="${k}">${v.n}</option>`).join("")}</select>
      <select class="input" id="cpr" onchange="casesDraw()"><option value="">Any Priority</option><option value="low">Low</option><option value="medium">Medium</option><option value="high">High</option><option value="critical">Critical</option></select>
      <select class="input" id="cca" onchange="casesDraw()"><option value="">Any Category</option>${Object.entries(CATN).map(([k, v]) => `<option value="${k}">${v}</option>`).join("")}</select>
      <select class="input" id="cso" onchange="casesDraw()"><option value="act">Last Activity</option><option value="new">Newest</option><option value="name">Name</option><option value="hits">Most hits</option></select></div>
    <div id="cgrid"></div>`;
  await loadCases(); casesDraw();
}
function casesDraw() {
  const all = S.cases?.cases || []; if (!$("#cgrid")) return;
  const real = all.filter(c => c.searches || c.notes || c.description || c.slug !== S.cases.current || all.length > 1);
  const count = k => k === "all" ? real.length : k === "urgent" ? real.filter(c => ["high","critical"].includes(c.priority) && c.status !== "closed" && c.status !== "archived").length : real.filter(c => c.status === k).length;
  $("#stack").innerHTML = Object.entries(STAT).map(([k, v]) => `<div class="stk ${S.caseFilter === k ? "on" : ""}" onclick="S.caseFilter='${k}';casesDraw()"><div class="sq" style="--c:${v.c}">${ic(v.i)}${count(k) ? `<b>${count(k)}</b>` : ""}</div><small>${v.n}${S.caseFilter === k ? " · " + count(k) : ""}</small></div>`).join("");
  const q = $("#cq").value.toLowerCase(), st = $("#cst").value, pr = $("#cpr").value, ca = $("#cca").value, so = $("#cso").value;
  let L = real.filter(c => (S.caseFilter === "all" || (S.caseFilter === "urgent" ? ["high","critical"].includes(c.priority) && !["closed","archived"].includes(c.status) : c.status === S.caseFilter))
    && (!q || c.haystack.includes(q)) && (!st || c.status === st) && (!pr || c.priority === pr) && (!ca || c.category === ca));
  L.sort(so === "new" ? (a, b) => (b.created || "").localeCompare(a.created || "") : so === "name" ? (a, b) => a.name.localeCompare(b.name) : so === "hits" ? (a, b) => b.hits - a.hits : (a, b) => (b.updated || "").localeCompare(a.updated || ""));
  if (!real.length) {
    $("#cgrid").innerHTML = `<div class="grid cgrid"><div class="folder" onclick="newCaseModal()"><div class="tab"></div><div class="peek"></div><div class="fbody" style="justify-content:flex-end"><b>Your first case</b><small>Hover to see what goes in</small></div></div></div>
      <div class="cases-empty"><div class="card empty">${ic("file")}<b>No cases yet</b>Create a case, then add results from Search, Discord, Minecraft, Breaches and the other modules.<div style="margin-top:16px"><button class="btn" onclick="newCaseModal()">New case</button></div></div></div>`;
    return;
  }
  $("#cgrid").innerHTML = L.length ? `<div class="grid cgrid">${L.map(c => `
    <div class="folder" onclick="go('case/${c.slug}')"><div class="tab"></div><div class="peek"></div><div class="fbody">
      <div class="spread"><span class="tag" style="color:${STAT[c.status]?.c};border-color:${STAT[c.status]?.c}55">${STAT[c.status]?.n || c.status}</span>${c.slug === S.cases.current ? '<span class="tag ok">active</span>' : ""}</div>
      <b style="margin-top:10px">${esc(c.name)}</b><small>${CATN[c.category] || c.category} · <span class="prio-${c.priority}">● ${c.priority}</span></small>
      <div class="ev">${c.evidence.map(e => `<div>› ${esc(e)}</div>`).join("") || '<div style="color:var(--faint)">no evidence yet</div>'}</div><div class="grow"></div>
      <div class="spread" style="margin-top:10px"><small>${c.searches} searches · ${c.hits} hits · ${c.notes} notes</small><small>${ago(c.updated)}</small></div></div></div>`).join("")}</div>`
    : `<div class="card empty" style="margin-top:20px">${ic("search")}<b>No case matches</b>Try clearing the filters.</div>`;
}
function newCaseModal() {
  modal(`<h3>New case</h3><div class="sub">A case collects the results you add to it, plus your notes.</div>
    <div class="field"><label>Name</label><input class="input" id="ncName" placeholder="e.g. Suspicious Discord account" onkeydown="if(event.key==='Enter')newCase()"></div>
    <div class="three"><div class="field"><label>Status</label><select class="input" id="ncSt">${["open","in_progress","closed","archived"].map(k => `<option value="${k}">${STAT[k].n}</option>`).join("")}</select></div>
      <div class="field"><label>Priority</label><select class="input" id="ncPr"><option value="low">Low</option><option value="medium" selected>Medium</option><option value="high">High</option><option value="critical">Critical</option></select></div>
      <div class="field"><label>Category</label><select class="input" id="ncCa">${Object.entries(CATN).map(([k, v]) => `<option value="${k}" ${k === "other" ? "selected" : ""}>${v}</option>`).join("")}</select></div></div>
    <div class="field"><label>Description</label><textarea class="input" id="ncDe" placeholder="What is this investigation about?"></textarea></div>
    <div class="row" style="justify-content:flex-end;margin-top:16px"><button class="btn" onclick="closeModal()">Cancel</button><button class="btn pri" onclick="newCase()">Create case</button></div>`);
  setTimeout(() => $("#ncName").focus(), 40);
}
async function newCase() {
  try { const c = await api("case/create", {name: $("#ncName").value, status: $("#ncSt").value, priority: $("#ncPr").value, category: $("#ncCa").value, description: $("#ncDe").value});
    closeModal(); await loadCases(); toast("Case created — it is now your active case"); go("case/" + c.slug); sideList(); } catch (e) { toast(e.message); }
}
async function addToCase(index) {
  await loadCases();
  const cs = S.cases.cases || [];
  modal(`<h3>Add to case</h3><div class="sub">Pick the case this result belongs to.</div>
    <div style="margin-top:14px;max-height:320px;overflow:auto">${cs.map(c => `<div class="friend" onclick="doAdd('${c.slug}',${index})"><div class="fav" style="color:${STAT[c.status]?.c}">${ic("folder")}<i class="${c.slug === S.cases.current ? "hit" : ""}"></i></div><div class="grow"><b>${esc(c.name)}</b><small>${c.searches} searches · ${ago(c.updated)}</small></div></div>`).join("")}</div>
    <div class="row" style="justify-content:space-between;margin-top:14px"><button class="btn" onclick="newCaseModal()">${ic("plus")} New case</button><button class="btn ghost" onclick="closeModal()">Cancel</button></div>`);
}
async function doAdd(slug, index) { try { await api("case/add", {slug, index}); closeModal(); toast("Added to the case"); loadCases().then(sideList); } catch (e) { toast(e.message); } }
async function pCase(pg) {
  pg.className = "page"; const slug = S.param;
  pg.innerHTML = `<div class="skel" style="height:120px"></div>`;
  let c; try { c = await api("case?slug=" + encodeURIComponent(slug)); } catch (e) { pg.innerHTML = `<div class="err">${esc(e.message)}</div>`; return; }
  S.caseTab ||= "evidence";
  pg.innerHTML = `<div class="row" style="margin-bottom:14px"><button class="btn sm ghost" onclick="go('cases')">← Cases</button></div>
    <div class="casehead"><div class="tic" style="color:${STAT[c.status]?.c};width:58px;height:58px;border-radius:16px;display:grid;place-items:center;background:#ffffff08;flex:none">${ic("folder")}</div>
      <div class="grow"><input class="title" value="${esc(c.name)}" onchange="caseUp({name:this.value})">
        <div class="casemeta">
          <select class="input" onchange="caseUp({status:this.value})">${["open","in_progress","closed","archived"].map(k => `<option value="${k}" ${c.status === k ? "selected" : ""}>${STAT[k].n}</option>`).join("")}</select>
          <select class="input" onchange="caseUp({priority:this.value})">${["low","medium","high","critical"].map(k => `<option value="${k}" ${c.priority === k ? "selected" : ""}>Priority: ${k}</option>`).join("")}</select>
          <select class="input" onchange="caseUp({category:this.value})">${Object.entries(CATN).map(([k, v]) => `<option value="${k}" ${c.category === k ? "selected" : ""}>${v}</option>`).join("")}</select>
          ${c.current ? '<span class="tag ok" style="height:40px;padding:0 14px">● Active case</span>' : `<button class="btn" onclick="caseOpen()">Make active</button>`}
          <button class="btn ghost" onclick="caseDel()">${ic("trash")} Delete</button></div></div></div>
    <textarea class="input" style="width:100%;margin-top:16px" placeholder="Description — what is this case about?" onchange="caseUp({description:this.value})">${esc(c.description)}</textarea>
    <div class="grid stats" style="margin-top:16px"><div class="card stat"><b>${c.results.length}</b><small>pieces of evidence</small></div><div class="card stat"><b>${c.hits}</b><small>hits</small></div>
      <div class="card stat"><b>${c.notes.length}</b><small>notes</small></div><div class="card stat"><b style="font-size:18px;margin-top:8px">${ago(c.updated) || "—"}</b><small>last activity</small></div></div>
    <div class="tabsx"><button class="${S.caseTab === "evidence" ? "on" : ""}" onclick="S.caseTab='evidence';route()">Evidence · ${c.results.length}</button><button class="${S.caseTab === "notes" ? "on" : ""}" onclick="S.caseTab='notes';route()">Notes · ${c.notes.length}</button></div>
    <div id="caseBody" style="margin-top:16px"></div>`;
  window.CASE = c;
  const body = $("#caseBody");
  if (S.caseTab === "notes") {
    body.innerHTML = `<div class="row"><textarea class="input grow" id="noteIn" placeholder="Write a note…" style="min-height:60px"></textarea><button class="btn pri" onclick="caseNote()">Add note</button></div>
      ${c.notes.slice().reverse().map(n => `<div class="card note"><div class="spread"><small>${esc(n.time.slice(0, 16).replace("T", " "))}${n.node ? " · about " + esc(n.node) : ""}</small><button class="btn sm ghost" onclick="caseNoteDel(${n.index})">${ic("trash")}</button></div><p>${esc(n.text)}</p></div>`).join("") || `<div class="empty">No notes yet.</div>`}`;
  } else {
    body.innerHTML = c.results.length ? `<div class="card">${c.results.map((r, i) => `<div class="evi" onclick="caseEv(${i})"><div style="color:${M(r.type).c};width:34px;height:34px;display:grid;place-items:center;background:#ffffff08;border-radius:10px">${ic(M(r.type).i)}</div>
        <div class="grow"><b>${esc(r.target)}</b><small style="display:block;color:var(--faint)">${esc(r.title)} · ${esc((r.time || "").slice(0, 16).replace("T", " "))}</small></div>
        ${r.hits ? `<span class="tag ok">${r.hits} hits</span>` : ""}<button class="btn sm ghost" onclick="event.stopPropagation();caseResDel(${i})">${ic("trash")}</button></div>`).join("")}</div>`
      : `<div class="card empty">${ic("folderplus")}<b>No evidence yet</b>Run a search, then press <b style="display:inline">Add to case</b> on a result.</div>`;
  }
}
async function caseUp(o) { try { await api("case/update", Object.assign({slug: CASE.slug}, o)); toast("Saved"); loadCases().then(sideList); } catch (e) { toast(e.message); } }
async function caseOpen() { await api("case/open", {slug: CASE.slug}); await loadCases(); route(); toast("This is now your active case"); }
async function caseDel() { if (!confirm("Delete this case? It moves to the cases/deleted folder.")) return; await api("case/delete", {slug: CASE.slug}); await loadCases(); go("cases"); }
async function caseNote() { const t = $("#noteIn").value.trim(); if (!t) return; await api("case/note", {slug: CASE.slug, text: t}); route(); }
async function caseNoteDel(i) { await api("case/note-delete", {slug: CASE.slug, index: i}); route(); }
async function caseResDel(i) { await api("case/result-delete", {slug: CASE.slug, index: i}); route(); }
function caseEv(i) { const r = CASE.results[i]; r.index = -1; drawer(`<div class="spread"><h3 style="font-size:18px">${esc(r.title)}</h3><button class="iconbtn" onclick="closeDrawer()">${ic("x")}</button></div><div style="margin-top:14px">${renderResult(r)}</div>`); hydrate($("#drawer")); $$("#drawer .res-actions").forEach(e => e.remove()); }

/* ══ GRAPH (Maltego-style link graph) ════════════════════════════════ */
const GCOL = {username:"#a9c2ff",email:"#5b8cff",domain:"#5b8cff",ip:"#5b8cff",url:"#5b8cff",phone:"#34d399",profile:"#a9c2ff",person:"#fbbf24",name:"#fbbf24",image:"#a9c2ff",crypto:"#facc15",org:"#a9c2ff",place:"#4ade80",discord:"#7d87ff",minecraft:"#5fd068",server:"#e8b64c"};
let graphRAF = 0;
async function pGraph(pg) {
  pg.className = "page";
  pg.innerHTML = `<div class="spread"><div><h1 class="ttl">Link graph</h1><div class="sub">Everything this session found, as entities and the links between them. Drag to move, scroll to zoom.</div></div>
    <div class="row"><button class="btn" onclick="exportReport()">${ic("save")} Save report</button><button class="btn" onclick="exportMaltego()">${ic("graph")} Export to Maltego</button><button class="btn ghost" onclick="clearSession()">${ic("trash")} Clear session</button></div></div>
    <div class="card graphwrap"><canvas id="gcv"></canvas><div class="legend" id="glegend"></div><div class="card ginfo" id="ginfo"></div></div>`;
  let g; try { g = await api("graph"); } catch (e) { toast(e.message); return; }
  if (!g.nodes.length) { $(".graphwrap").innerHTML = `<div class="empty" style="padding-top:120px">${ic("graph")}<b>The graph is empty</b>Run a few searches — every lead lands here, linked to where it came from.</div>`; return; }
  graph($("#gcv"), g);
}
function graph(cv, g) {
  cancelAnimationFrame(graphRAF);
  const ctx = cv.getContext("2d"); let W, H, dpr; const fit = () => { dpr = Math.min(2, devicePixelRatio || 1); W = cv.clientWidth; H = cv.clientHeight; cv.width = W * dpr; cv.height = H * dpr; };
  fit(); new ResizeObserver(fit).observe(cv);
  const nodes = g.nodes.map((n, i) => Object.assign({}, n, {x: Math.cos(i) * 200 * Math.random(), y: Math.sin(i) * 200 * Math.random(), vx: 0, vy: 0, deg: 0}));
  const byId = Object.fromEntries(nodes.map(n => [n.id, n]));
  const edges = g.edges.map(e => ({a: byId[e.from], b: byId[e.to], label: e.label})).filter(e => e.a && e.b);
  edges.forEach(e => { e.a.deg++; e.b.deg++; });
  const types = [...new Set(nodes.map(n => n.type))];
  $("#glegend").innerHTML = types.map(t => `<span class="tag"><i style="width:8px;height:8px;border-radius:50%;background:${GCOL[t] || "#94a3b8"}"></i>${esc(t)} · ${nodes.filter(n => n.type === t).length}</span>`).join("");
  let cam = {x: 0, y: 0, k: 1}, drag = null, pan = null, hover = null, sel = null, t = 0;
  const toW = (px, py) => [(px - W / 2) / cam.k + cam.x, (py - H / 2) / cam.k + cam.y];
  const hit = (px, py) => { const [x, y] = toW(px, py); return nodes.find(n => Math.hypot(n.x - x, n.y - y) < 8 + Math.min(14, n.deg * 2)); };
  cv.onmousedown = e => { const n = hit(e.offsetX, e.offsetY); if (n) { drag = n; sel = n; info(n); } else pan = [e.offsetX, e.offsetY, cam.x, cam.y]; };
  cv.onmousemove = e => { if (drag) { const [x, y] = toW(e.offsetX, e.offsetY); drag.x = x; drag.y = y; drag.vx = drag.vy = 0; }
    else if (pan) { cam.x = pan[2] - (e.offsetX - pan[0]) / cam.k; cam.y = pan[3] - (e.offsetY - pan[1]) / cam.k; } hover = hit(e.offsetX, e.offsetY); cv.style.cursor = hover ? "pointer" : pan ? "grabbing" : "grab"; };
  window.onmouseup = () => { drag = null; pan = null; };
  cv.onwheel = e => { e.preventDefault(); const f = e.deltaY < 0 ? 1.12 : 1 / 1.12; cam.k = Math.max(.2, Math.min(4, cam.k * f)); };
  cv.ondblclick = e => { const n = hit(e.offsetX, e.offsetY); if (n && n.url) openUrl(n.url); };
  function info(n) { const el = $("#ginfo"); el.classList.add("on"); const links = edges.filter(e => e.a === n || e.b === n);
    el.innerHTML = `<div class="spread"><span class="tag" style="color:${GCOL[n.type] || "#94a3b8"}">${esc(n.type)}</span><button class="iconbtn" style="width:28px;height:28px" onclick="$('#ginfo').classList.remove('on')">${ic("x")}</button></div>
      <b style="display:block;margin-top:10px;word-break:break-word">${esc(n.label)}</b><small style="color:var(--faint)">${links.length} links</small>
      ${n.url ? `<div style="margin-top:10px"><button class="btn sm" onclick="openUrl('${esc(n.url)}')">${ic("ext")} Open</button></div>` : ""}
      <div style="margin-top:10px;max-height:200px;overflow:auto">${links.slice(0, 30).map(e => `<div style="font-size:12px;color:var(--dim);padding:3px 0">${esc(e.label || "linked")} → ${esc((e.a === n ? e.b : e.a).label)}</div>`).join("")}</div>`; }
  const step = () => {
    if (!document.body.contains(cv)) return;
    t++;
    const cool = Math.max(.02, 1 - t / 400);
    for (let i = 0; i < nodes.length; i++) { const a = nodes[i];
      for (let j = i + 1; j < nodes.length; j++) { const b = nodes[j]; let dx = a.x - b.x, dy = a.y - b.y, d2 = dx * dx + dy * dy + .01; if (d2 > 160000) continue;
        const f = 1400 / d2; dx *= f; dy *= f; a.vx += dx; a.vy += dy; b.vx -= dx; b.vy -= dy; } }
    for (const e of edges) { const dx = e.b.x - e.a.x, dy = e.b.y - e.a.y, d = Math.hypot(dx, dy) + .01, f = (d - 90) * .012; e.a.vx += dx / d * f; e.a.vy += dy / d * f; e.b.vx -= dx / d * f; e.b.vy -= dy / d * f; }
    for (const n of nodes) { n.vx -= n.x * .002; n.vy -= n.y * .002; if (n !== drag) { n.x += n.vx * cool; n.y += n.vy * cool; } n.vx *= .82; n.vy *= .82; }
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0); ctx.clearRect(0, 0, W, H);
    ctx.strokeStyle = "#ffffff07"; ctx.lineWidth = 1; const gs = 40 * cam.k, ox = (-cam.x * cam.k + W / 2) % gs, oy = (-cam.y * cam.k + H / 2) % gs;
    for (let x = ox; x < W; x += gs) { ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke(); }
    for (let y = oy; y < H; y += gs) { ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(W, y); ctx.stroke(); }
    ctx.setTransform(dpr * cam.k, 0, 0, dpr * cam.k, dpr * (W / 2 - cam.x * cam.k), dpr * (H / 2 - cam.y * cam.k));
    for (const e of edges) { const lit = sel && (e.a === sel || e.b === sel);
      ctx.strokeStyle = lit ? "#a9c2ffcc" : "#5b8cff33"; ctx.lineWidth = (lit ? 1.8 : 1) / cam.k; ctx.beginPath(); ctx.moveTo(e.a.x, e.a.y); ctx.lineTo(e.b.x, e.b.y); ctx.stroke();
      if (lit) { const p = (t % 60) / 60; ctx.fillStyle = "#fff"; ctx.beginPath(); ctx.arc(e.a.x + (e.b.x - e.a.x) * p, e.a.y + (e.b.y - e.a.y) * p, 2 / cam.k, 0, 7); ctx.fill(); } }
    for (const n of nodes) { const r = 6 + Math.min(12, n.deg * 1.6), c = GCOL[n.type] || "#94a3b8";
      ctx.shadowColor = c; ctx.shadowBlur = n === hover || n === sel ? 24 : 10; ctx.fillStyle = "#0b0b11"; ctx.beginPath(); ctx.arc(n.x, n.y, r, 0, 7); ctx.fill();
      ctx.shadowBlur = 0; ctx.strokeStyle = c; ctx.lineWidth = (n === sel ? 3 : 2) / cam.k; ctx.stroke();
      ctx.fillStyle = c; ctx.beginPath(); ctx.arc(n.x, n.y, r * .38, 0, 7); ctx.fill();
      if (cam.k > .55 || n === hover || n.deg > 3) { ctx.fillStyle = n === hover || n === sel ? "#fff" : "#c9c7dd"; ctx.font = `${12 / Math.max(.8, cam.k)}px Segoe UI, sans-serif`; ctx.textAlign = "center";
        const l = n.label.length > 28 ? n.label.slice(0, 27) + "…" : n.label; ctx.fillText(l, n.x, n.y + r + 13 / Math.max(.8, cam.k)); } }
    graphRAF = requestAnimationFrame(step);
  };
  graphRAF = requestAnimationFrame(step);
}
async function exportReport() { try { const r = await api("report", {}); toast("Report saved"); openUrl(r.html); } catch (e) { toast(e.message); } }
async function exportMaltego() { try { const r = await api("maltego", {}); toast("Exported " + (r.files || []).length + " files for Maltego"); } catch (e) { toast(e.message); } }
async function clearSession() { if (!confirm("Clear every result from this session?")) return; await api("clear", {}); S.recent = []; S.lastResults = {}; sideList(); route(); }

/* ══ LIBRARY ═════════════════════════════════════════════════════════ */
async function pLibrary(pg) {
  pg.className = "page";
  pg.innerHTML = `<div class="spread"><div><h1 class="ttl">Tool library</h1><div class="sub" id="libSub">Thousands of OSINT tools, searchable.</div></div>
    <div class="bigsearch" style="width:420px;height:48px"><span class="ic">${ic("search")}</span><input id="libQ" placeholder="Search tools, e.g. instagram, phone, telegram" oninput="libT()"></div></div>
    <div style="display:grid;grid-template-columns:240px 1fr;gap:18px;margin-top:20px"><div class="card" style="padding:8px;max-height:calc(100vh - 220px);overflow:auto" id="libG"></div><div class="card" id="libL" style="max-height:calc(100vh - 220px);overflow:auto"></div></div>`;
  S.libGroup = ""; libLoad();
}
let libTimer; function libT() { clearTimeout(libTimer); libTimer = setTimeout(libLoad, 200); }
async function libLoad() {
  const q = $("#libQ")?.value || ""; let r;
  try { r = await api("library?q=" + encodeURIComponent(q) + "&group=" + encodeURIComponent(S.libGroup || "")); } catch (e) { toast(e.message); return; }
  $("#libSub").textContent = `${fmt(r.count)} tools in ${r.groups.length} groups`;
  $("#libG").innerHTML = `<div class="friend ${!S.libGroup ? "on" : ""}" onclick="S.libGroup='';libLoad()"><b>Everything</b></div>` + r.groups.map(g => `<div class="friend" style="${S.libGroup === g.key ? "background:var(--panel3)" : ""}" onclick="S.libGroup='${esc(g.key)}';libLoad()"><div class="grow"><b style="font-weight:500">${esc(g.name)}</b></div><small>${g.count}</small></div>`).join("");
  $("#libL").innerHTML = r.tools.length ? r.tools.map(t => `<div class="libitem"><div class="spread"><b class="lnk" onclick="openUrl('${esc(t.url)}')">${esc(t.name)}</b>${t.cli ? '<span class="tag cy">CLI</span>' : ""}</div><p>${esc(t.desc)}</p></div>`).join("")
    : `<div class="empty">${ic("book")}<b>${q || S.libGroup ? "No tool matches" : "Search or pick a group"}</b></div>`;
}

/* ══ TOOLS & CONSOLES ════════════════════════════════════════════════ */
async function pTools(pg) {
  pg.className = "page";
  pg.innerHTML = `<h1 class="ttl">Tools & consoles</h1><div class="sub">The full-screen console views open in a terminal window of their own. External tools are found automatically once installed.</div>
    <div class="grid consoles" style="margin-top:20px">${[["map","globe","Live world map","Flights, ships, satellites, quakes — interactive"],["sat","image","Satellite view","Real aerial imagery of any place"],["board","graph","Case board","Your open case as a living graph"],["wire","activity","Wireshark live","Packet capture in the console"],["cli","terminal","Classic console","The whole ReconX console app"]].map(c => `
      <div class="card tile glowcard" style="color:#5b8cff" onclick="${c[0] === "sat" ? "satAsk()" : `launch('${c[0]}')`}"><div class="tic">${ic(c[1])}</div><div style="color:var(--text)"><b>${c[2]}</b><small>${c[3]}</small></div></div>`).join("")}</div>
    <div class="sec-h"><h2>External tools</h2><div class="row"><button class="btn" onclick="updData()">${ic("refresh")} Update databases</button><button class="btn pri" onclick="instAll()">${ic("dl")} Install all tools</button></div></div><div class="card" id="toolL"><div class="skel" style="height:200px"></div></div>`;
  try { const r = await api("tools"); $("#toolL").innerHTML = r.tools.map(t => `<div class="toolrow"><span class="tag ${t.path ? "ok" : ""}">${t.path ? "installed" : "missing"}</span><div class="grow"><b>${esc(t.name)}</b><small style="display:block;color:var(--faint);word-break:break-all">${esc(t.path || t.install)}</small></div>
      ${!t.path && t.install ? `<button class="btn sm" onclick="copy(${esc(JSON.stringify(t.install))})">${ic("copy")} Copy install command</button>` : ""}${t.homepage ? `<button class="btn sm ghost" onclick="openUrl('${esc(t.homepage)}')">${ic("ext")}</button>` : ""}</div>`).join(""); }
  catch (e) { $("#toolL").innerHTML = `<div class="err">${esc(e.message)}</div>`; }
}
function satAsk() { modal(`<h3>Satellite view</h3><div class="field"><label>Place, address or lat, lon</label><input class="input" id="satQ" onkeydown="if(event.key==='Enter'){launch('sat',this.value);closeModal()}"></div><div class="row" style="justify-content:flex-end;margin-top:14px"><button class="btn pri" onclick="launch('sat',$('#satQ').value);closeModal()">Open</button></div>`); setTimeout(() => $("#satQ").focus(), 40); }
async function instAll() { try { await api("install-tools", {}); toast("The installer is running in its own window"); } catch (e) { toast(e.message); } }
async function updData() { toast("Updating databases…"); try { const r = await api("update-data", {}); toast(r.messages.join(" · ")); } catch (e) { toast(e.message); } }

/* ══ SETTINGS ════════════════════════════════════════════════════════ */
const KEYS = [["discord_token","Discord bot token","Full profiles in Discord ID: name, avatar, banner, badges, Nitro perks. Create a bot at discord.com/developers."],
  ["hibp_key","Have I Been Pwned key","Email searches in Breaches and HIBP cover more breaches."],["shodan_key","Shodan API key","Exposed services and CVEs."],
  ["censys_token","Censys token","Hosts, services and certificates."],["virustotal_key","VirusTotal key","Threat intel."],["abuseipdb_key","AbuseIPDB key","IP reputation."],
  ["serpapi_key","SerpApi key","Reverse image results."],["wigle_key","WiGLE name:token","Wi-Fi locator."],["opensanctions_key","OpenSanctions key","Sanctions & PEP (optional)."],["mapillary_token","Mapillary token","Street-level photos."]];
async function pSettings(pg) {
  pg.className = "page";
  let s; try { s = S.settings = await api("settings"); } catch (e) { pg.innerHTML = `<div class="err">${esc(e.message)}</div>`; return; }
  const num = (k, lbl, min, max, sub) => `<div class="field"><label>${lbl}</label><input class="input" type="number" min="${min}" max="${max}" value="${s[k]}" onchange="setS('${k}',+this.value)">${sub ? `<small style="color:var(--faint)">${sub}</small>` : ""}</div>`;
  const tog = (k, lbl, sub) => `<div class="spread" style="margin-top:14px"><div><b style="font-size:13.5px">${lbl}</b><div class="sub" style="font-size:12.5px;margin:0">${sub}</div></div><label class="switch"><input type="checkbox" ${s[k] ? "checked" : ""} onchange="setS('${k}',this.checked)"><span></span></label></div>`;
  pg.innerHTML = `<h1 class="ttl">Settings</h1><div class="sub">Saved to data/config.json next to your ReconX data. Keys never leave this computer except to their own service.</div>
    <div class="grid setgrid" style="margin-top:20px">
      <div class="card setcard"><h3>Speed</h3><div class="sub">More parallel checks finish sooner; lower them on slow connections.</div>
        <div class="three">${num("threads","Threads",1,48)}${num("lookup_threads","Username checks",8,128)}${num("timeout","Timeout (s)",3,60)}</div></div>
      <div class="card setcard"><h3>Search everything</h3><div class="sub">How far ReconX follows leads from one search.</div>
        <div class="two">${num("bot_depth","Depth",0,3)}${num("bot_max","Max leads",1,60)}</div>${tog("bot_web","Web search for leads","Also search the web for each lead (slower)")}</div>
      <div class="card setcard"><h3>Usernames</h3>
        <div class="field"><label>Scope</label><select class="input" onchange="setS('scope',this.value)"><option value="fast" ${s.scope === "fast" ? "selected" : ""}>Fast — the sites that matter</option><option value="full" ${s.scope === "full" ? "selected" : ""}>Full — every site</option></select></div>
        ${tog("nsfw","Adult sites","Include adult sites in username searches")}</div>
      <div class="card setcard"><h3>Privacy & network</h3>
        <div class="field"><label>Proxy</label><input class="input" value="${esc(s.proxy)}" placeholder="http://127.0.0.1:8080 or socks5://…" onchange="setS('proxy',this.value)"></div>
        ${tog("mask_ip","Mask my IP","Hide the middle of your public IP in the top bar")}</div>
      <div class="card setcard" style="grid-column:1/-1"><h3>API keys</h3><div class="sub">All optional. Each one unlocks more results in a module.</div>
        <div class="grid" style="grid-template-columns:repeat(auto-fill,minmax(320px,1fr));margin-top:6px">${KEYS.map(k => `<div class="field"><label>${k[1]} ${s[k[0] + "_set"] ? '<span class="tag ok">set</span>' : ""}</label>
          <input class="input" type="password" placeholder="${s[k[0] + "_set"] ? "•••••••• (saved — type to replace)" : "paste key"}" onchange="setS('${k[0]}',this.value)"><small style="color:var(--faint)">${k[2]}</small></div>`).join("")}</div></div>
      <div class="card setcard"><h3>Reports</h3><div class="field"><label>Reports folder</label><input class="input" value="${esc(s.reports)}" onchange="setS('reports',this.value)"></div></div>
      <div class="card setcard"><h3>Updates</h3>${tog("auto_update","Check for updates","Look for a new ReconX version on start (Windows)")}
        <div class="row" style="margin-top:14px"><button class="btn" onclick="upgrade()">${ic("refresh")} Check now</button></div></div>
    </div>`;
}
async function setS(k, v) { try { S.settings = await api("settings", {[k]: v}); toast("Saved"); if (KEYS.some(x => x[0] === k)) route(); } catch (e) { toast(e.message); } }
async function upgrade() { try { const r = await api("upgrade", {}); toast(r.message); } catch (e) { toast(e.message); } }

/* ══ boot ════════════════════════════════════════════════════════════ */
async function boot() {
  rail();
  $("#sideBtn").innerHTML = ic("side"); $("#sideBtn").onclick = toggleSide;
  if (localStorage.getItem("rx_side") === "0") $("#side").classList.add("closed");
  try { S.info = await api("info"); } catch (e) { toast(e.message); S.info = {modules: []}; }
  $("#ipChip").innerHTML = `${ic("globe")}<span>${esc(S.info.ip || "")}</span>`;
  try { const s = await api("session"); S.recent = s.results || []; } catch {}
  side(); loadCases();
  window.addEventListener("hashchange", route); route();
  try { const j = await api("job?since=0"); if (j.running) { S.job = j; poll(); } } catch {}
  setInterval(async () => { try { const i = await api("info"); $("#ipChip").innerHTML = `${ic("globe")}<span>${esc(i.ip || "")}</span>`; } catch {} }, 30000);
}
boot();
</script>
</body>
</html>
)RECONXPAGE";
