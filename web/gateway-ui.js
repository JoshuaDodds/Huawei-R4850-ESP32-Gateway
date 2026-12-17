// Huawei R4850G2 gateway dashboard (companion to the iCharger 4010 DUO monitor: same look).
// Served by ESPHome's web_server as /0.js (js_include) and replaces the stock page. It talks only
// to the gateway's own REST API (/api/v1/...), so everything it shows is what API clients get.
// Self-contained: no external assets (the fallback hotspot has no internet).

// Project version, kept equal to ../VERSION by tools/bump_version.py.
const UI_VERSION = "0.5.1";
const POLL_MS = 1000;
const THEME_KEY = "r4850.theme";
const THEMES = ["auto", "light", "dark"];

// ---------------------------------------------------------------- style
const CSS = `
:root{--bg:#0f1115;--card:#171a21;--line:#262b36;--fg:#e8eaf0;--mute:#8a91a3;color-scheme:dark;
  --idle:#6b7385;--amber:#f5a524;--blue:#3b9eff;--green:#2fbf71;--red:#ff4d4f;--violet:#a78bfa;--offline:#4b5262}
@media (prefers-color-scheme: light){:root:not([data-theme=dark]){--bg:#f3f4f7;--card:#fff;--line:#e2e5ec;--fg:#151821;--mute:#646b7d;color-scheme:light;
  --red:#e5383b;--violet:#6d5bd0;--amber:#c77d00;--green:#1f9d5a}}
:root[data-theme=light]{--bg:#f3f4f7;--card:#fff;--line:#e2e5ec;--fg:#151821;--mute:#646b7d;color-scheme:light;
  --red:#e5383b;--violet:#6d5bd0;--amber:#c77d00;--green:#1f9d5a}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.35 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;-webkit-font-smoothing:antialiased}
.mono,.num,.kv dd,.tbl td{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-variant-numeric:tabular-nums}
header{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:12px 16px;position:sticky;top:0;background:var(--bg);z-index:2;border-bottom:1px solid var(--line);
  padding-top:max(12px,env(safe-area-inset-top))}
.brand{font-weight:700;letter-spacing:.02em;font-size:17px;white-space:nowrap}
.logo{color:var(--amber)}
.pills{display:flex;gap:8px;align-items:center}
.pill{font-size:12.5px;padding:5px 10px;border-radius:999px;border:1px solid var(--line);color:var(--mute);background:var(--card);white-space:nowrap;display:inline-flex;align-items:center;gap:6px}
.pill::before{content:"";width:7px;height:7px;border-radius:50%;background:currentColor}
.pill.btn::before{display:none}
.pill.ok{color:var(--green);border-color:color-mix(in srgb,var(--green) 40%,transparent)}
.pill.warn{color:var(--amber)}.pill.bad{color:var(--red);border-color:var(--red)}.pill.info{color:var(--blue)}
.btn{cursor:pointer;font:inherit;font-size:12.5px}
#theme{width:32px;height:32px;padding:0;justify-content:center;border-radius:9px}
#theme svg{width:16px;height:16px}
#toast{position:sticky;top:var(--hdr,58px);z-index:3;margin:10px auto 0;width:calc(100% - 28px);max-width:1072px;padding:11px 14px;border-radius:12px;font-weight:600;color:#fff;text-align:center}
#toast.ok{background:var(--green)}#toast.bad{background:var(--red)}#toast.info{background:color-mix(in srgb,var(--fg) 82%,var(--bg));color:var(--bg)}
main{display:grid;gap:14px;padding:14px;grid-template-columns:repeat(3,minmax(0,1fr));max-width:1100px;margin:0 auto}
.wide{grid-column:1/-1}
.card{--accent:var(--idle);background:var(--card);border:1px solid var(--line);border-radius:16px;padding:12px 16px;border-top:4px solid var(--accent);min-width:0}
.card.in{--accent:var(--blue)}.card.out{--accent:var(--green)}.card.psu{--accent:var(--violet)}.card.set{--accent:var(--amber)}
.card.dim{opacity:.6}
.titlebar{display:flex;align-items:center;gap:8px;padding-bottom:8px;margin-bottom:8px;border-bottom:1px solid var(--line)}
.title{font-weight:700;font-size:15px;flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.badge{font-size:12px;font-weight:600;padding:2px 9px;border-radius:999px;white-space:nowrap;color:var(--mute);background:color-mix(in srgb,var(--fg) 8%,transparent)}
.badge.ok{color:var(--green);background:color-mix(in srgb,var(--green) 15%,transparent)}
.badge.warn{color:var(--amber);background:color-mix(in srgb,var(--amber) 15%,transparent)}
.badge.bad{color:var(--red);background:color-mix(in srgb,var(--red) 15%,transparent)}
.hero{display:flex;align-items:baseline;gap:4px;margin:2px 0 6px}
.num{font-size:38px;font-weight:700;letter-spacing:-.02em;line-height:1.1}
.num.s{font-size:26px}
.u{font-size:15px;color:var(--mute);margin-left:2px;margin-right:10px}
.na{color:var(--mute)!important}
.high{color:var(--amber)!important}.over{color:var(--red)!important}
.kv{margin:0;display:grid;gap:2px;font-size:13px}
.kv div{display:flex;justify-content:space-between;gap:10px}
.kv dt{color:var(--mute)}.kv dd{margin:0;font-weight:600;white-space:nowrap;text-align:right}
.ctl{display:flex;align-items:center;gap:12px;flex-wrap:wrap}
#ctl-btn{display:flex;gap:8px}
#ctl-btn .act{flex:1 1 0;min-width:0;white-space:nowrap}
.act.off{background:none;border-color:var(--red);color:var(--red)}
.card.emg{--accent:var(--red)}
.emg .row{display:flex;gap:8px;margin-top:10px}.emg .row .act{flex:1 1 0;min-width:0;white-space:nowrap}
.emg p{margin:0 0 6px;font-size:13px;color:var(--mute)}
.emg #e-last{font-size:13px;margin-top:8px;font-weight:600}
.ctl .msg{flex:1 1 260px;font-size:13.5px}
.ctl .msg b{display:block;font-size:14.5px}
.ctl .msg span{color:var(--mute)}
.card.ctlc{--accent:var(--offline)}.card.ctlc.polling{--accent:var(--green)}.card.ctlc.problem{--accent:var(--amber)}
.card.ctlc.trip{--accent:var(--red);background:color-mix(in srgb,var(--red) 10%,var(--card))}
.act{font:inherit;font-weight:700;font-size:14px;padding:9px 14px;border-radius:10px;border:1px solid transparent;cursor:pointer;min-height:42px}
.act.go{background:var(--green);color:#fff}.act.stop{background:var(--red);color:#fff}
.act.ghost{background:none;border-color:var(--line);color:var(--fg);font-weight:600}
.act.small{font-size:13px;min-height:36px;padding:6px 12px}
.act:disabled{opacity:.35;cursor:not-allowed}
.act:focus-visible,.btn:focus-visible,input:focus-visible,summary:focus-visible{outline:2px solid var(--blue);outline-offset:2px}
.stbl{width:100%;border-collapse:collapse;table-layout:fixed}
.stbl th,.stbl td{padding:6px 4px;text-align:right;border-bottom:1px solid var(--line)}
.stbl thead th{font-size:12px;text-transform:uppercase;letter-spacing:.05em;color:var(--mute);font-weight:600;vertical-align:bottom}
.stbl thead th small{display:block;text-transform:none;letter-spacing:0;font-weight:400;font-size:11px}
.stbl tbody th{text-align:left;color:var(--mute);font-weight:500;font-size:13.5px;width:24%}
.stbl tbody tr:last-child th,.stbl tbody tr:last-child td{border-bottom:0}
.stbl td{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-variant-numeric:tabular-nums;font-size:22px;font-weight:700;white-space:nowrap}
.stbl td.eff{color:var(--green)}
.srcs{margin:4px 0 0;padding:0;list-style:none;font-size:11.5px;color:var(--mute);display:grid;gap:1px}
.srcs li:empty{display:none}
.adjust{margin-top:12px;padding-top:12px;border-top:1px solid var(--line);display:grid;gap:10px}
.adjust .line{display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.adjust label{color:var(--mute);font-size:13.5px;min-width:96px}
.adjust input{width:110px;font:inherit;font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-size:16px;padding:8px 10px;border-radius:10px;border:1px solid var(--line);background:var(--bg);color:var(--fg)}
.note{font-size:12px;color:var(--mute);margin:0}
details>summary.titlebar{border-bottom:0;padding-bottom:0;margin-bottom:0}
details>summary{list-style:none;cursor:pointer;display:flex;align-items:center;gap:8px;padding-bottom:0;margin-bottom:0;border-bottom:0}
details>summary::-webkit-details-marker{display:none}
details>summary .chev{transition:transform .2s;color:var(--mute)}
details[open]>summary.titlebar{padding-bottom:8px;margin-bottom:8px;border-bottom:1px solid var(--line)}
details[open]>summary .chev{transform:rotate(90deg)}
.sub{font-size:12px;text-transform:uppercase;letter-spacing:.06em;color:var(--mute);margin:14px 0 6px;font-weight:600}
.tblw{overflow-x:auto}
.tbl{width:100%;border-collapse:collapse;font-size:12px}
.tbl th,.tbl td{text-align:left;padding:4px 6px;border-bottom:1px solid var(--line);white-space:nowrap}
.tbl th{color:var(--mute);font-weight:600}
pre{font-size:11px;white-space:pre-wrap;word-break:break-all;background:var(--bg);border-radius:8px;padding:8px;margin:0}
dialog{border:1px solid var(--line);border-radius:16px;background:var(--card);color:var(--fg);padding:18px;width:min(92vw,440px)}
dialog::backdrop{background:rgba(0,0,0,.55)}
dialog h3{margin:0 0 10px;font-size:18px}
dialog .body{font-size:14px}
dialog .body p{margin:0 0 10px}
dialog .body ul{margin:0 0 10px;padding-left:18px;color:var(--mute);font-size:13px}
dialog .body b{color:var(--fg)}
.dlg-rows{display:grid;grid-template-columns:auto 1fr;gap:4px 14px;margin:0 0 12px;font-size:14px}
.dlg-rows dt{color:var(--mute)}.dlg-rows dd{margin:0;font-weight:600;font-family:ui-monospace,SFMono-Regular,Menlo,monospace}
label.ack{display:flex;gap:8px;align-items:flex-start;margin:4px 0 12px;font-weight:600;font-size:13.5px}
label.ack input{margin-top:3px;width:18px;height:18px;flex:none}
.dlg-actions{display:flex;gap:8px}.dlg-actions .act{flex:1}
.err{color:var(--red);font-size:13px;margin-top:2px}.err:empty{display:none}
footer{color:var(--mute);font-size:11px;text-align:center;padding:4px 16px 24px;max-width:700px;margin:0 auto;font-family:ui-monospace,SFMono-Regular,Menlo,monospace;
  padding-bottom:max(24px,env(safe-area-inset-bottom))}
footer .mismatch{color:var(--amber)}

@media (max-width: 860px){
main{grid-template-columns:minmax(0,1fr)}
}
@media (max-width: 600px){
header{padding:6px 12px;min-height:44px}
.brand{font-size:16px}
main{padding:8px 10px;gap:8px}
#toast{width:calc(100% - 20px);margin-top:6px}
.card{border-top:1px solid var(--line);border-left:4px solid var(--accent);border-radius:0 14px 14px 0;padding:9px 12px}
.titlebar{padding-bottom:6px;margin-bottom:6px}
.num{font-size:32px}.num.s{font-size:22px}
.u{font-size:13px;margin-right:8px}
.kv{font-size:12.5px}
.ctl{gap:8px}#ctl-btn{width:100%}
.stbl td{font-size:15.5px}.stbl tbody th{font-size:12.5px;width:22%}.stbl thead th{font-size:10.5px}
.adjust input{width:96px}
}
`;

// ---------------------------------------------------------------- icons / home screen
const THEME_ICON = {
  auto: '<svg viewBox="0 0 16 16" aria-hidden="true"><circle cx="8" cy="8" r="5.5" fill="none" stroke="currentColor" stroke-width="1.6"/><path d="M8 2.5a5.5 5.5 0 0 1 0 11z" fill="currentColor"/></svg>',
  light: '<svg viewBox="0 0 16 16" aria-hidden="true"><circle cx="8" cy="8" r="3" fill="currentColor"/><g stroke="currentColor" stroke-width="1.5" stroke-linecap="round"><path d="M8 1.5v1.6M8 12.9v1.6M1.5 8h1.6M12.9 8h1.6M3.4 3.4l1.1 1.1M11.5 11.5l1.1 1.1M3.4 12.6l1.1-1.1M11.5 4.5l1.1-1.1"/></g></svg>',
  dark: '<svg viewBox="0 0 16 16" aria-hidden="true"><path d="M13.5 10A6 6 0 0 1 6 2.5a6 6 0 1 0 7.5 7.5z" fill="currentColor"/></svg>',
};

function drawIcon(size) {
  const c = document.createElement("canvas");
  c.width = c.height = size;
  const g = c.getContext("2d");
  const u = size / 180;
  g.fillStyle = "#0f1115"; g.fillRect(0, 0, size, size);
  // rectifier: a box with a bolt
  g.beginPath(); g.roundRect(30 * u, 40 * u, 120 * u, 100 * u, 14 * u);
  g.lineWidth = 8 * u; g.strokeStyle = "#e8eaf0"; g.stroke();
  g.beginPath();
  [[98, 54], [64, 96], [86, 96], [76, 128], [116, 82], [94, 82], [104, 54]].forEach(([x, y], i) =>
    (i ? g.lineTo(x * u, y * u) : g.moveTo(x * u, y * u)));
  g.closePath(); g.fillStyle = "#f5a524"; g.fill();
  return c.toDataURL("image/png");
}

function headSetup() {
  const add = (tag, attrs) => { const e = document.createElement(tag); Object.assign(e, attrs); document.head.appendChild(e); };
  add("meta", { name: "viewport", content: "width=device-width,initial-scale=1,viewport-fit=cover" });
  add("meta", { name: "apple-mobile-web-app-capable", content: "yes" });
  add("meta", { name: "mobile-web-app-capable", content: "yes" });
  add("meta", { name: "apple-mobile-web-app-title", content: "R4850G2" });
  add("meta", { name: "theme-color", content: "#0f1115" });
  try {
    add("link", { rel: "apple-touch-icon", href: drawIcon(180) });
    add("link", { rel: "icon", href: drawIcon(64) });
  } catch { /* canvas unavailable */ }
  const style = document.createElement("style");
  style.textContent = CSS;
  document.head.appendChild(style);
  document.title = "R4850G2";
}

// ---------------------------------------------------------------- theme
function loadTheme() {
  try { const t = localStorage.getItem(THEME_KEY); return THEMES.includes(t) ? t : "auto"; } catch { return "auto"; }
}
function applyTheme(t) {
  if (t === "auto") document.documentElement.removeAttribute("data-theme");
  else document.documentElement.setAttribute("data-theme", t);
  const b = document.getElementById("theme");
  if (b) { b.innerHTML = THEME_ICON[t]; b.title = `Theme: ${t} (tap to change)`; }
}
applyTheme(loadTheme());

// ---------------------------------------------------------------- page
const kv = (rows) => `<dl class="kv">${rows.map(([l, id, u = ""]) =>
  `<div><dt>${l}</dt><dd><span id="${id}">—</span>${u ? ` ${u}` : ""}</dd></div>`).join("")}</dl>`;

function buildPage() {
  headSetup();
  document.body.innerHTML = `
<header>
  <div class="brand"><span class="logo">⚡</span> R4850G2</div>
  <div class="pills">
    <span id="state" class="pill">Connecting…</span>
    <button id="theme" class="pill btn" aria-label="Theme"></button>
  </div>
</header>
<div id="toast" hidden></div>
<main>
  <section id="ctl" class="card ctlc wide"><div class="ctl"><div class="msg" id="ctl-msg"><b>Connecting…</b></div>
    <div id="ctl-btn"></div></div></section>

  <section class="card emg wide" id="emg-card" hidden>
    <div class="titlebar"><div class="title">Emergency shutdown test (01 31)</div><span class="badge bad">test</span></div>
    <p>Test firmware only. Power the gateway from USB with the buck converter disconnected.</p>
    ${kv([["Output", "e-out", "V"], ["Ready", "e-ready"], ["Alarm word (bytes 4..7)", "e-bits"], ["Alarm bits set", "e-decode"]])}
    <div class="row"><button class="act ghost" id="b-e-clear">Send 00 (clear)</button>
      <button class="act off" id="b-e-off">Emergency off</button></div>
    <div id="e-last"></div>
  </section>

  <section class="card in">
    <div class="titlebar"><div class="title">Input</div><span class="badge" id="in-badge">AC</span></div>
    <div class="hero"><span class="num" id="t-input_voltage_v">—</span><span class="u">V</span></div>
    ${kv([["Current", "t-input_current_a", "A"], ["Power", "t-input_power_w", "W"],
          ["Frequency", "t-input_frequency_hz", "Hz"], ["Temperature", "t-input_temperature_c", "°C"]])}
  </section>

  <section class="card out" id="out-card">
    <div class="titlebar"><div class="title">Output</div><span class="badge" id="out-badge">DC</span></div>
    <div class="hero"><span class="num" id="t-output_voltage_v">—</span><span class="u">V</span>
      <span class="num s" id="t-output_current_a">—</span><span class="u">A</span></div>
    ${kv([["Power", "t-output_power_w", "W"], ["Current (filtered)", "t-output_current_filtered_a", "A"],
          ["Charge since boot", "t-output_ah", "Ah"], ["Energy since boot", "t-output_wh", "Wh"]])}
  </section>

  <section class="card psu">
    <div class="titlebar"><div class="title" id="model">Rectifier</div><span class="badge" id="ready-badge">—</span></div>
    <div class="hero"><span class="num s" id="t-efficiency_pct">—</span><span class="u">% eff.</span>
      <span class="num s" id="t-output_temperature_c">—</span><span class="u">°C out</span></div>
    ${kv([["Current limit in effect", "t-max_output_current_a", "A"], ["Operating hours (reported)", "t-operating_hours", "h"],
          ["Serial / barcode", "i-serial"], ["Telemetry age", "t-age"]])}
  </section>

  <section class="card set wide" id="set-card">
    <div class="titlebar"><div class="title">Settings</div><span class="badge" id="set-badge">—</span></div>
    <table class="stbl"><thead><tr><th></th><th>Offline<small>stored</small></th><th>Online<small>live</small></th>
      <th>In effect<small>read back</small></th></tr></thead><tbody>
      <tr><th>Voltage</th><td id="s-off-v">—</td><td id="s-on-v">—</td><td id="s-eff-v">—</td></tr>
      <tr><th>Current</th><td id="s-off-c">—</td><td id="s-on-c">—</td><td id="s-eff-c">—</td></tr>
    </tbody></table>
    <ul class="srcs"><li id="s-src-v"></li><li id="s-src-c"></li><li id="s-src-e"></li></ul>
    <div class="adjust">
      <div class="line"><label for="cur-in">Current limit</label>
        <input id="cur-in" type="number" inputmode="decimal" min="0" step="0.5" placeholder="A"> <span class="na">A</span>
        <button class="act go small" id="cur-apply">Apply</button></div>
      <div class="line"><label>Voltage</label><span class="mono" style="font-weight:700">48.00 V</span>
        <button class="act ghost small" id="volt-apply">Write 48.00 V</button></div>
      <p class="note">Every change is written to the offline (stored) setting and then to the online
        setting, so both stay equal. Voltage is fixed at 48.00 V: the firmware cannot send more (hard
        limit) and the rectifier accepts no offline value below 48.0 V. Current: 20 per amp, as in r4850.c.</p>
      <div class="err" id="set-err"></div>
    </div>
  </section>

  <section class="card wide"><details id="can-det">
    <summary class="titlebar"><span class="chev">▶</span><div class="title">CAN bus &amp; diagnostics</div><span class="badge" id="can-badge">—</span></summary>
    <div id="can-kv"></div>
    <div class="sub">IDs seen since boot</div>
    <div class="tblw"><table class="tbl"><thead><tr><th>ID</th><th>Meaning</th><th>Count</th><th>Last</th><th>Data</th></tr></thead>
      <tbody id="ids"></tbody></table></div>
    <div class="sub">Rectifier</div>
    <div id="info-kv"></div>
    <div class="sub">Settings read-back probe (0x82)</div>
    <p class="note">Asks the rectifier to read registers 01 00/01/03/04 (references say only status registers answer).
      Read-only.</p>
    <div style="margin:8px 0"><button class="act ghost small" id="probe">Run probe</button></div>
    <div class="tblw"><table class="tbl"><thead><tr><th>Register</th><th>Sent</th><th>Answer</th></tr></thead>
      <tbody id="probe-rows"></tbody></table></div>
    <div class="sub">E-label</div>
    <pre id="elabel">—</pre>
  </details></section>
</main>
<footer id="footer">UI v${UI_VERSION}</footer>
<dialog id="dlg"><form method="dialog">
  <h3 id="dlg-title"></h3><div class="body" id="dlg-body"></div>
  <div class="dlg-actions"><button value="cancel" class="act ghost">Cancel</button>
    <button value="ok" class="act go" id="dlg-ok">OK</button></div></form></dialog>`;

  $("theme").addEventListener("click", () => {
    const t = THEMES[(THEMES.indexOf(loadTheme()) + 1) % THEMES.length];
    try { localStorage.setItem(THEME_KEY, t); } catch { /* private mode */ }
    applyTheme(t);
  });
  applyTheme(loadTheme());
  $("cur-apply").addEventListener("click", applyCurrent);
  $("cur-in").addEventListener("keydown", (e) => { if (e.key === "Enter") applyCurrent(); });
  $("volt-apply").addEventListener("click", applyVoltage);
  $("probe").addEventListener("click", runProbe);
  const hdr = document.querySelector("header");
  const setHdr = () => document.documentElement.style.setProperty("--hdr", `${hdr.offsetHeight}px`);
  if (window.ResizeObserver) new ResizeObserver(setHdr).observe(hdr);
  setHdr();
}

// ---------------------------------------------------------------- helpers
const $ = (id) => document.getElementById(id);
const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
const ok = (v) => v !== null && v !== undefined && Number.isFinite(v);
const fmt = (v, d) => ok(v) ? v.toFixed(d) : "—";
const fmtAge = (ms) => {
  if (!ok(ms)) return "—";
  if (ms < 1000) return `${ms} ms`;
  const s = ms / 1000;
  if (s < 120) return `${s.toFixed(1)} s`;
  if (s < 7200) return `${Math.round(s / 60)} min`;
  return `${(s / 3600).toFixed(1)} h`;
};
const fmtUptime = (s) => {
  const d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
  return d ? `${d}d ${h}h ${m}m` : h ? `${h}h ${m}m` : `${m}m ${s % 60}s`;
};
function setText(id, text, na = false) {
  const el = $(id);
  if (!el) return;
  if (el.textContent !== text) el.textContent = text;
  el.classList.toggle("na", na);
}
function setBadge(id, text, cls = "") {
  const el = $(id);
  el.textContent = text;
  el.className = `badge${cls ? ` ${cls}` : ""}`;
}

let toastTimer = 0;
function toast(msg, cls = "info", ms = 5000) {
  const t = $("toast");
  t.textContent = msg;
  t.className = cls;
  t.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { t.hidden = true; }, ms);
}

async function api(path, opts = {}) {
  const r = await fetch(path, { cache: "no-store", ...opts });
  let body = null;
  try { body = await r.json(); } catch { /* non-JSON */ }
  if (!r.ok) {
    const e = new Error(body?.message || body?.error || `HTTP ${r.status}`);
    e.status = r.status;
    e.body = body;
    throw e;
  }
  return body;
}
const post = (path, obj) => api(path, {
  method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(obj ?? {}),
});

// Generic confirm dialog. opts: {title, body (html), ok, okClass, ack (html: required checkbox)}
function confirmDlg(opts) {
  return new Promise((resolve) => {
    const d = $("dlg");
    $("dlg-title").textContent = opts.title;
    $("dlg-body").innerHTML = opts.body + (opts.ack ? `<label class="ack"><input type="checkbox" id="dlg-ack"> ${opts.ack}</label>` : "");
    const okb = $("dlg-ok");
    okb.textContent = opts.ok || "OK";
    okb.className = `act ${opts.okClass || "go"}`;
    okb.disabled = !!opts.ack;
    $("dlg-ack")?.addEventListener("change", (e) => { okb.disabled = !e.target.checked; });
    d.returnValue = "";
    d.addEventListener("close", () => resolve(d.returnValue === "ok"), { once: true });
    d.showModal();
  });
}

// ---------------------------------------------------------------- render
const STATE = {
  released: ["Released", ""], holdoff: ["Waiting", "info"], starting: ["Starting", "info"], online: ["Online", "ok"],
  stale: ["Stale", "warn"], bus_off: ["Bus-off", "bad"], trip: ["OV TRIP", "bad"],
  offline: ["No connection", "bad"], error: ["API error", "bad"],
};
function setState(key) {
  const [t, c] = STATE[key] || [key, ""];
  const el = $("state");
  el.textContent = t;
  el.className = `pill${c ? ` ${c}` : ""}`;
}

let ctlKey = "";
function renderControl(st) {
  const can = st.can, c = st.control;
  let key, cls, msg, btn;
  if (c.overvoltage_trip) {
    key = "trip"; cls = "trip";
    msg = `<b>⚠ Over-voltage trip: output read ${fmt(c.overvoltage_trip_v, 2)} V (trip above ${fmt(c.overvoltage_trip_threshold_v, 1)} V)</b>
      <span>The gateway released at once and transmits nothing; the rectifier returns to its offline values. Check the output with a meter and find the cause before clearing.</span>`;
    btn = `<button class="act stop" id="b-clear">Clear trip</button>`;
  } else if (c.release_latched) {
    key = "released"; cls = "";
    msg = `<b>Released: the gateway transmits nothing on CAN</b>
      <span>The rectifier runs on its stored offline settings. ${can.rectifier_seen ? `Broadcasts seen, last ${fmtAge(can.last_rx_age_ms)} ago.` : "No rectifier frames seen yet."}</span>`;
    btn = `<button class="act go" id="b-rearm">Start polling</button>`;
  } else {
    key = `polling-${can.state}`;
    cls = can.state === "online" || can.state === "holdoff" ? "polling" : "problem";
    const h = can.startup_holdoff || {};
    const why = {
      holdoff: `Start-up hold-off: nothing is sent until the rectifier has been heard for ${(h.required_ms || 0) / 1000} s` +
        (h.heard_ms == null ? " (not heard yet)." : ` (${Math.floor(h.heard_ms / 1000)} s so far).`),
      starting: "Waiting for the first telemetry.",
      online: "Telemetry is current.",
      stale: `No complete telemetry for over ${can.stale_ms / 1000} s: check wiring, termination and rectifier power.`,
      bus_off: "CAN controller bus-off: it recovers by itself; check wiring and termination.",
    }[can.state] || "";
    msg = can.state === "holdoff"
      ? `<b>Waiting for the rectifier to finish starting</b><span>${why}</span>`
      : `<b>Polling every ${can.poll_interval_ms / 1000} s</b><span>${why}</span>`;
    btn = `<button class="act stop" id="b-release">Release</button>`;
  }
  if (c.standby === "enabled") {  // experimental: needs polling with live telemetry
    const ok = !c.release_latched && !c.overvoltage_trip && can.state === "online";
    btn += `<button class="act off" id="b-standby" ${ok ? "" : "disabled"}
      title="${ok ? "Switch the rectifier output off (experimental)" : "Needs polling with live telemetry"}">Power off</button>`;
  }
  $("ctl").className = `card ctlc wide ${cls}`;
  $("ctl-msg").innerHTML = msg;
  if (key !== ctlKey) {
    ctlKey = key;
    $("ctl-btn").innerHTML = btn;
    $("b-rearm")?.addEventListener("click", doRearm);
    $("b-release")?.addEventListener("click", doRelease);
    $("b-clear")?.addEventListener("click", doClearTrip);
    $("b-standby")?.addEventListener("click", doStandby);
  }
}

// Alarm word bits (Huawei CAN protocol guide, Appendix A) seen on my unit so far.
const ALARM_BITS = { 3: "protection shutdown", 9: "module shut down", 15: "CAN quality poor",
  17: "input undervoltage", 29: "input power failure" };
function renderEmergency(st, t) {
  const card = $("emg-card"), c = st.control, can = st.can;
  card.hidden = c.emergency_test !== "enabled";
  if (card.hidden) return;
  const polling = !c.release_latched && !c.overvoltage_trip;
  $("b-e-clear").disabled = !polling;
  $("b-e-off").disabled = !(polling && can.state === "online");
  $("e-out").textContent = t?.output_voltage_v == null ? "—" : fmt(t.output_voltage_v, 2);
  $("e-ready").textContent = t?.ready === true ? "yes" : t?.ready === false ? "no" : "—";
  const sb = t?.status_bits;
  if (sb) {
    const w = parseInt(sb.slice(-8), 16);
    const set = [];
    for (let b = 0; b < 32; b++) if (w & (1 << b)) set.push(ALARM_BITS[b] ? `${b} ${ALARM_BITS[b]}` : `${b}`);
    $("e-bits").textContent = sb.slice(-8);
    $("e-decode").textContent = set.length ? set.join(", ") : "none";
  } else {
    $("e-bits").textContent = "—";
    $("e-decode").textContent = "—";
  }
}

const T_DEC = {
  input_voltage_v: 1, input_current_a: 2, input_power_w: 0, input_frequency_hz: 2, input_temperature_c: 1,
  output_voltage_v: 2, output_current_a: 2, output_current_filtered_a: 2, output_power_w: 1, max_output_current_a: 2, output_ah: 3, output_wh: 1,
  efficiency_pct: 1, output_temperature_c: 1, operating_hours: 0,
};
function renderTelemetry(t, st) {
  for (const [k, d] of Object.entries(T_DEC)) {
    const v = t ? t[k] : null;
    setText(`t-${k}`, fmt(v, d), !ok(v));
  }
  const vo = $("t-output_voltage_v"), v = t?.output_voltage_v;
  const vmax = st?.control.voltage_hard_max_v ?? 48, vtrip = st?.control.overvoltage_trip_threshold_v ?? 48.8;
  vo.classList.toggle("over", ok(v) && v > vtrip);
  vo.classList.toggle("high", ok(v) && v > vmax + 0.25 && v <= vtrip);
  setText("t-age", t && ok(t.age_ms) ? fmtAge(t.age_ms) : "—", !(t && ok(t.age_ms)));
  const valid = !!t?.valid;
  for (const c of document.querySelectorAll(".card.in,.card.out,.card.psu")) c.classList.toggle("dim", !valid);
  setBadge("ready-badge", t?.ready === true ? "ready" : t?.ready === false ? "not ready" : "—",
    t?.ready === true ? "ok" : t?.ready === false ? "warn" : "");
  const w = t?.output_power_w;
  setBadge("out-badge", !valid ? "no data" : ok(w) && w > 5 ? "delivering" : "idle", valid && ok(w) && w > 5 ? "ok" : "");
  setBadge("in-badge", !valid ? "no data" : "AC", valid ? "ok" : "");
}

function srcText(s) {
  if (!s || s.value === null) return "unknown (not set via this gateway)";
  if (s.source === "acknowledged") return `acknowledged ${s.age_s < 60 ? `${s.age_s} s` : fmtAge(s.age_s * 1000)} ago`;
  return "acknowledged earlier (remembered)";
}

let curPrefilled = false;
function renderSettings(s) {
  const val = (x, d, u) => (x && x.value !== null ? `${x.value.toFixed(d)} ${u}` : "—");
  setText("s-off-v", val(s.offline.voltage_v, 2, "V"), s.offline.voltage_v.value === null);
  setText("s-off-c", val(s.offline.current_a, 2, "A"), s.offline.current_a.value === null);
  setText("s-on-v", val(s.online.voltage_v, 2, "V"), s.online.voltage_v.value === null);
  setText("s-on-c", val(s.online.current_a, 2, "A"), s.online.current_a.value === null);
  const e = s.in_effect;
  setText("s-eff-v", ok(e.output_voltage_v) ? `${e.output_voltage_v.toFixed(2)} V` : "—", !ok(e.output_voltage_v));
  setText("s-eff-c", ok(e.current_limit_a) ? `${e.current_limit_a.toFixed(2)} A` : "—", !ok(e.current_limit_a));
  $("s-eff-c").classList.toggle("eff", e.current_matches_setting === true);
  const line = (name, off, on) => `${name}: offline ${srcText(off)}; online ${on.value === null ? "not set (rectifier starts online from offline)" : srcText(on)}.`;
  setText("s-src-v", line("Voltage", s.offline.voltage_v, s.online.voltage_v));
  setText("s-src-c", line("Current", s.offline.current_a, s.online.current_a));
  setText("s-src-e", `In effect: measured output voltage; current limit from register 0x76${e.current_matches_setting === true ? ", matches the setting ✓"
    : e.current_matches_setting === false ? ", differs from the setting (derating, or set elsewhere)" : ""}.`);
  let badge = ["read-only", ""];
  if (!s.writes_enabled) badge = ["writes disabled", ""];
  else if (s.command.unresolved) badge = ["unknown outcome", "bad"];
  else if (s.writable) badge = ["adjustable", "ok"];
  else badge = ["start polling to adjust", "warn"];
  setBadge("set-badge", ...badge);
  const busy = s.command.state === "queued" || s.command.state === "sent";
  $("cur-apply").disabled = !s.writable || busy || pending;
  $("volt-apply").disabled = !s.writable || busy || pending;
  $("cur-in").max = s.limits.current_max_a;
  if (!curPrefilled && document.activeElement !== $("cur-in")) {
    const pre = s.offline.current_a.value ?? e.current_limit_a;
    if (ok(pre)) { $("cur-in").value = pre.toFixed(2).replace(/\.?0+$/, ""); curPrefilled = true; }
  }
  if (s.command.unresolved) {
    $("set-err").innerHTML = `The last command (${esc(s.command.setting)} = ${s.command.requested}) got no clear answer: its outcome is unknown.
      Check the current limit in effect, then <button class="act ghost small" id="b-unres">Acknowledge</button>`;
    $("b-unres").onclick = clearUnresolved;
  } else if ($("b-unres")) {
    $("set-err").textContent = "";
  }
}

const ID_NAMES = {
  "0x1081407F": "telemetry", "0x1081407E": "telemetry end / alarms", "0x1081807E": "set ACK",
  "0x1081827E": "get answer", "0x1081507F": "info", "0x1081507E": "info end", "0x1081D27F": "E-label",
  "0x1081D27E": "E-label end", "0x1001117E": "ready / load (broadcast)", "0x108111FE": "status",
  "0x100011FE": "load (PSU to PSU)", "0x108081FE": "status",
};
function renderCan(st) {
  const c = st.can, n = c.counters;
  const [txt, cls] = STATE[c.state] || [c.state, ""];
  setBadge("can-badge", `${txt} · ${n.frames_rx} frames`, cls);
  if (!$("can-det").open) return;
  const rows = [
    ["Controller", c.controller === "listen_only" ? "listen-only (no TX, no ACK)" : c.controller === "normal" ? "normal" : esc(c.controller) + (c.controller_failed ? " (setup failed)" : "")],
    ["Error state / TEC / REC", `${esc(c.error_state)} / ${c.tx_error_counter} / ${c.rx_error_counter}`],
    ["Bus errors / TX failed / RX dropped", `${c.bus_errors} / ${c.tx_failed} / ${c.rx_dropped}`],
    ["Bus-off recoveries", `${c.bus_off_recoveries}`],
    ["Start-up hold-off", c.startup_holdoff ? (c.startup_holdoff.active
      ? `active, heard ${c.startup_holdoff.heard_ms == null ? "–" : Math.floor(c.startup_holdoff.heard_ms / 1000) + " s"} of ${c.startup_holdoff.required_ms / 1000} s`
      : `done (${c.startup_holdoff.required_ms / 1000} s)`) : "–"],
    ["Polls sent / failed", `${n.polls_sent} / ${n.poll_failures}`],
    ["Reads / commands sent", `${n.reads_sent} / ${n.commands_sent}`],
    ["Telemetry / broadcast frames", `${n.telemetry_frames} / ${n.unsolicited_rx}`],
    ["ACKs / stray ACKs", `${n.acks_rx} / ${n.stray_acks}`],
    ["Unknown IDs / fields / invalid", `${n.unknown_ids} / ${n.unknown_fields} / ${n.invalid_frames}`],
    ["Frames with our TX IDs", `${n.foreign_tx_ids}`],
    ["Last frame from rectifier", c.rectifier_seen ? `${fmtAge(c.last_rx_age_ms)} ago` : "none since boot"],
  ];
  $("can-kv").innerHTML = `<dl class="kv">${rows.map(([l, v]) => `<div><dt>${l}</dt><dd>${v}</dd></div>`).join("")}</dl>`;
  const ids = [...c.ids].sort((a, b) => a.id.localeCompare(b.id));
  $("ids").innerHTML = ids.length ? ids.map((i) => `<tr><td>${esc(i.id)}</td><td style="font-family:inherit">${esc(ID_NAMES[i.id] || "unknown")}</td>
    <td>${i.count}</td><td>${fmtAge(i.age_ms)}</td><td>${esc(i.data)}</td></tr>`).join("")
    : `<tr><td colspan="5" class="na">none yet</td></tr>`;
}

function renderInfo(info) {
  const el = info.elabel || {};
  const model = el.model || (/\bR4\d{3}[A-Z]\d?\b/.exec(el.description || "") || [])[0];
  setText("model", model || "Rectifier");
  setText("i-serial", el.bar_code || info.barcode || info.serial || "—", !(el.bar_code || info.barcode || info.serial));
  const v = info.versions;
  const rows = [
    ["Description", esc(el.description || "—")], ["Board / item", `${esc(el.board_type || "—")} / ${esc(el.item || "—")}`],
    ["Manufactured", esc(el.manufactured || "—")], ["Serial (info)", esc(info.serial || "—")],
    ["Versions HW / DC-DC / PFC", v ? `${v.hardware} / ${v.dcdc_software} / ${v.pfc_software}` : "—"],
    ["Nominal current (reported, not used)", ok(info.nominal_current_a) ? `${info.nominal_current_a} A` : "—"],
  ];
  $("info-kv").innerHTML = `<dl class="kv">${rows.map(([l, x]) => `<div><dt>${l}</dt><dd style="white-space:normal">${x}</dd></div>`).join("")}</dl>`;
  $("elabel").textContent = info.elabel_text || "—";
  $("probe-rows").innerHTML = info.register_get_probe.map((p) => `<tr><td>${esc(p.register)}</td><td>${p.sent ? "yes" : "—"}</td>
    <td>${p.answered ? `status ${p.status}: ${esc(p.value)}` : p.sent ? "no answer" : "—"}</td></tr>`).join("");
}

function renderFooter(st) {
  const w = st.wifi;
  const parts = [`firmware v${esc(st.firmware.version)}`, `UI v${UI_VERSION}`, `ESP32 uptime ${fmtUptime(st.uptime_s)}`,
    `ESPHome ${esc(st.firmware.esphome)}`];
  if (w) parts.push(`${esc(w.ssid)} ${w.rssi_dbm} dBm · ${esc(w.ip)}`);
  let html = parts.join(" · ");
  if (st.firmware.version !== UI_VERSION) html += ` · <span class="mismatch">⚠ UI and firmware differ: reload</span>`;
  $("footer").innerHTML = html;
}

let lastStatus = null, infoAt = 0, infoDone = false;
async function refresh() {
  try {
    const [st, t, s] = await Promise.all([api("/api/v1/status"), api("/api/v1/telemetry"), api("/api/v1/settings")]);
    lastStatus = st;
    setState(st.control.overvoltage_trip ? "trip" : st.can.state);
    renderControl(st);
    renderEmergency(st, t);
    renderTelemetry(t, st);
    renderSettings(s);
    renderCan(st);
    renderFooter(st);
    if (Date.now() - infoAt > (infoDone ? 60000 : 4000) || $("can-det").open && Date.now() - infoAt > 3000) {
      infoAt = Date.now();
      const info = await api("/api/v1/info");
      infoDone = info.info_complete && info.elabel_complete;
      renderInfo(info);
    }
  } catch (e) {
    setState(e.status ? "error" : "offline");
    renderTelemetry(null, lastStatus);
  } finally {
    setTimeout(refresh, POLL_MS);
  }
}

// ---------------------------------------------------------------- actions
let pending = false;
async function writeSetting(body, label) {
  pending = true;
  $("set-err").textContent = "";
  toast(`Writing ${label}…`, "info", 8000);
  try {
    const r = await post("/api/v1/settings", { ...body, confirm: true });
    toast(`${label}: offline and online acknowledged`, "ok");
    curPrefilled = false;
    return r;
  } catch (e) {
    const b = e.body || {};
    const detail = b.offline ? ` (offline: ${b.offline.result}${b.online ? `, online: ${b.online.result}` : ""})` : "";
    $("set-err").textContent = `${label} not confirmed: ${e.message}${detail}`;
    toast(`${label}: ${e.message}`, "bad", 8000);
  } finally {
    pending = false;
  }
}

async function applyCurrent() {
  const a = Number($("cur-in").value);
  const max = Number($("cur-in").max) || 62.5;
  if (!($("cur-in").value !== "" && Number.isFinite(a) && a >= 0 && a <= max)) {
    $("set-err").textContent = `Enter a current between 0 and ${max} A.`;
    return;
  }
  const raw = Math.floor(a * 20 + 1e-6);
  const okd = await confirmDlg({
    title: "Set the current limit?",
    body: `<dl class="dlg-rows"><dt>Current limit</dt><dd>${(raw / 20).toFixed(2)} A</dd>
      <dt>Offline (stored)</dt><dd>01 04 · raw ${raw}</dd><dt>Online (live)</dt><dd>01 03 · raw ${raw}</dd></dl>
      <p>The offline value is written to the rectifier's memory and stays after power loss. The online value applies at once.</p>`,
    ok: "Write", okClass: "go",
  });
  if (okd) await writeSetting({ current_a: a }, `Current limit ${(raw / 20).toFixed(2)} A`);
}

async function applyVoltage() {
  const okd = await confirmDlg({
    title: "Write the voltage?",
    body: `<dl class="dlg-rows"><dt>Voltage</dt><dd>48.00 V</dd><dt>Offline (stored)</dt><dd>01 01 · raw 49152</dd>
      <dt>Online (live)</dt><dd>01 00 · raw 49152</dd></dl>
      <p>48.00 V is the only value allowed: the firmware's hard limit and the rectifier's offline minimum.
      Useful to provision a new unit; on yours it is already 48 V.</p>`,
    ok: "Write 48.00 V", okClass: "go",
  });
  if (okd) await writeSetting({ voltage_v: 48.0 }, "Voltage 48.00 V");
}

async function clearUnresolved() {
  try { await post("/api/v1/settings/clear-unresolved", { confirm: true }); $("set-err").textContent = ""; } catch (e) { toast(e.message, "bad"); }
}

async function runProbe() {
  try {
    await post("/api/v1/diag/probe-settings", { confirm: true });
    toast("Probe sent: results appear below in a few seconds", "info");
    infoAt = 0;
  } catch (e) { toast(`Probe: ${e.message}`, "bad"); }
}

async function doRearm() {
  const okd = await confirmDlg({
    title: "Start polling the rectifier?",
    body: `<p>The gateway requests telemetry once per second. This puts the rectifier in <b>online mode</b>.</p>
      <ul><li>The references say online values start from the stored defaults; on this unit, entry was measured with no
      voltage change (48.1 V).</li>
      <li>If the output reads above 48.8 V the gateway releases at once and latches a trip. That is a last line of
      defence, not protection.</li></ul>`,
    ack: "I know what is connected to the rectifier output.", ok: "Start polling",
  });
  if (!okd) return;
  try { await post("/api/v1/control/rearm", { confirm: true }); toast("Polling started", "ok"); }
  catch (e) { toast(`Not started: ${e.message}`, "bad"); }
}

async function doRelease() {
  try { await post("/api/v1/control/release"); toast("Released: CAN transmissions stopped", "info"); }
  catch (e) { toast(`Release failed: ${e.message}`, "bad", 10000); }
}

async function doStandby() {
  const okd = await confirmDlg({
    title: "Power off the rectifier?",
    body: `<p><b>Experimental.</b> The gateway sends standby (register 01 32). The rectifier output switches off.</p>
      <ul><li>This gateway runs from that output, so it switches off too and cannot switch the rectifier back on.</li>
      <li>A mains power cycle of the rectifier brings both back.</li></ul>`,
    ack: "Everything on the rectifier output may lose power now.", ok: "Power off", okClass: "stop",
  });
  if (!okd) return;
  try { await post("/api/v1/control/standby", { confirm: true }); toast("Standby acknowledged: the output switches off", "info", 10000); }
  catch (e) { toast(`Standby: ${e.message}`, "bad", 10000); }
}

async function doEmergency(off) {
  const okd = await confirmDlg(off ? {
    title: "Emergency shutdown (01 31 = 01)?",
    body: `<p><b>Test only.</b> The rectifier output should switch off. Nobody documents how long it stays off on an R4850G2.</p>
      <ul><li>If this gateway runs from the rectifier output, it switches off too and cannot send 01 31 = 00.</li>
      <li>The way back: Send 00 (clear) from here, or a mains power cycle.</li></ul>`,
    ack: "The gateway runs from USB and nothing important is on the output.", ok: "Emergency off", okClass: "stop",
  } : {
    title: "Send 01 31 = 00?",
    body: `<p><b>Test only.</b> 00 is the default value.</p>
      <ul><li>On a running rectifier it should change nothing. A refusal means my unit doesn't support 01 31.</li>
      <li>After an emergency shutdown it should switch the output back on, at the stored offline voltage.</li>
      <li>During the start-up hold-off this ends the hold-off and starts polling first.</li></ul>`,
    ack: "I know what is connected to the rectifier output.", ok: "Send 00",
  });
  if (!okd) return;
  const name = off ? "Emergency off" : "01 31 = 00";
  const stamp = new Date().toLocaleTimeString();
  toast(`Sending ${name}…`, "info", 8000);
  try {
    const r = await post(`/api/v1/control/emergency-${off ? "off" : "clear"}`, { confirm: true });
    toast(`${name}: ${r.message}`, "ok", 10000);
    $("e-last").textContent = `${stamp} ${name}: ${r.result}, ACK byte 0 = ${r.ack_byte0 ?? "—"}`;
  } catch (e) {
    toast(`${name}: ${e.message}`, "bad", 10000);
    $("e-last").textContent = `${stamp} ${name}: ${e.body?.result ?? e.status ?? "error"}` +
      (e.body?.ack_byte0 ? `, ACK byte 0 = ${e.body.ack_byte0}` : "") + ` (${e.message})`;
  }
}

async function doClearTrip() {
  const okd = await confirmDlg({
    title: "Clear the over-voltage trip?",
    body: "<p>The gateway stays released. Polling needs a separate Start.</p>", ok: "Clear trip", okClass: "stop",
  });
  if (!okd) return;
  try { await post("/api/v1/control/clear-trip", { confirm: true }); } catch (e) { toast(`Not cleared: ${e.message}`, "bad"); }
}

buildPage();
$("can-det").addEventListener("toggle", () => { if (lastStatus) renderCan(lastStatus); });
$("b-e-clear").addEventListener("click", () => doEmergency(false));
$("b-e-off").addEventListener("click", () => doEmergency(true));
refresh();
