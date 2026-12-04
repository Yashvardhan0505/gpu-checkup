// CSS and JavaScript embedded in the HTML report. Each string literal piece stays
// under 16 KB because MSVC limits the size of a single literal; adjacent pieces
// are joined by the compiler. The GPU drawing comes from tools/report-art/.
#pragma once

namespace gc {

static const char kReportCss1[] = R"CSS(
:root {
  color-scheme: light;
  --page: #ffffff;
  --surface-1: #ffffff;
  --surface-2: #f3f5f7;
  --text-primary: #1b2126;
  --text-secondary: #5b6670;
  --grid: #e3e7eb;
  --axis: #c3cad1;
  --border: rgba(27, 33, 38, 0.12);
  --series-1: #257de0;
  --series-2: #d9541a;
  --series-3: #7b52d6;
  --good: #0aac23;
  --warning: #fbb315;
  --serious: #f18a59;
  --critical: #dc3c3d;
  --good-wash: rgba(10, 172, 35, 0.12);
  --warning-wash: rgba(251, 179, 21, 0.20);
  --serious-wash: rgba(241, 138, 89, 0.18);
  --critical-wash: rgba(220, 60, 61, 0.12);
  --neutral-wash: rgba(27, 33, 38, 0.05);
  --shadow: 0 8px 28px rgba(16, 22, 28, 0.14);
  --studio-1: #ffffff;
  --studio-2: #edf1f4;
  --studio-3: #dfe5ea;
  /* DIN-style faces for headings and numbers: Bahnschrift ships with Windows, DIN Alternate with macOS. */
  --font-display: "Bahnschrift", "DIN Alternate", "DIN 2014", "D-DIN", "Segoe UI Variable Display", system-ui, sans-serif;
  --font-text: "Segoe UI Variable Text", "Segoe UI", system-ui, -apple-system, "Helvetica Neue", Arial, sans-serif;
  /* Status symbols are drawn, not typed, so they sit centered whatever fonts the viewer has. */
  --icon-check: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='white' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M5 12.5l4.5 4.5L19 7.5'/%3E%3C/svg%3E");
  --icon-cross: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='white' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M7 7l10 10M17 7L7 17'/%3E%3C/svg%3E");
  --icon-bang: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='%231b2126' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M12 5.5v8.5'/%3E%3Ccircle cx='12' cy='18.6' r='1.9' fill='%231b2126' stroke='none'/%3E%3C/svg%3E");
  --icon-question: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='white' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M8.6 9.2a3.4 3.4 0 1 1 4.9 3.1c-1 .5-1.5 1.1-1.5 2.1v.4' stroke-width='2.7'/%3E%3Ccircle cx='12' cy='18.8' r='1.8' fill='white' stroke='none'/%3E%3C/svg%3E");
  --icon-info: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='white' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'%3E%3Ccircle cx='12' cy='6.4' r='1.9' fill='white' stroke='none'/%3E%3Cpath d='M12 11v7.5'/%3E%3C/svg%3E");
  --icon-dash: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='white' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M7 12h10'/%3E%3C/svg%3E");
}
@media (prefers-color-scheme: dark) {
  :root:where(:not([data-theme="light"])) {
    color-scheme: dark;
    --page: #14181c;
    --surface-1: #1b2025;
    --surface-2: #20262c;
    --text-primary: #e8ecef;
    --text-secondary: #9aa5af;
    --grid: #2a3137;
    --axis: #434c54;
    --border: rgba(255, 255, 255, 0.10);
    --series-1: #338ced;
    --series-2: #f0884a;
    --series-3: #a58bf2;
    --good-wash: rgba(10, 172, 35, 0.20);
    --warning-wash: rgba(251, 179, 21, 0.16);
    --serious-wash: rgba(241, 138, 89, 0.18);
    --critical-wash: rgba(220, 60, 61, 0.22);
    --neutral-wash: rgba(255, 255, 255, 0.06);
    --shadow: 0 8px 28px rgba(0, 0, 0, 0.5);
    --studio-1: #2e363d;
    --studio-2: #20262b;
    --studio-3: #181c20;
  }
}
:root[data-theme="dark"] {
  color-scheme: dark;
  --page: #14181c;
  --surface-1: #1b2025;
  --surface-2: #20262c;
  --text-primary: #e8ecef;
  --text-secondary: #9aa5af;
  --grid: #2a3137;
  --axis: #434c54;
  --border: rgba(255, 255, 255, 0.10);
  --series-1: #338ced;
  --series-2: #f0884a;
  --series-3: #a58bf2;
  --good-wash: rgba(10, 172, 35, 0.20);
  --warning-wash: rgba(251, 179, 21, 0.16);
  --serious-wash: rgba(241, 138, 89, 0.18);
  --critical-wash: rgba(220, 60, 61, 0.22);
  --neutral-wash: rgba(255, 255, 255, 0.06);
  --shadow: 0 8px 28px rgba(0, 0, 0, 0.5);
  --studio-1: #2e363d;
  --studio-2: #20262b;
  --studio-3: #181c20;
}
* { box-sizing: border-box; }
html { background: var(--page); }
body {
  margin: 0;
  background: var(--page);
  color: var(--text-primary);
  font-family: var(--font-text);
  font-size: 15px;
  line-height: 1.55;
  -webkit-font-smoothing: antialiased;
}
.page { max-width: 1000px; margin: 0 auto; padding: 32px 24px 64px; }
code { font-family: ui-monospace, "Cascadia Mono", Consolas, monospace; font-size: 0.92em; white-space: nowrap; }
h1, h2, .verdict-word, .tile-value { font-family: var(--font-display); font-variant-numeric: tabular-nums; }

/* ---- hero: the tested GPU as a drawing; fan speed follows the heat test, the light follows the verdict */
.top {
  --art-w: clamp(280px, 42vw, 440px);
  --art-h: calc(var(--art-w) * 230 / 560);
  --art-left: calc(100% - 32px - var(--art-w));
  --art-top: calc(50% - var(--art-h) / 2 - 8px);
  --fan: calc(var(--art-w) * 128 / 560);
  position: relative;
  isolation: isolate;
  display: flex;
  flex-direction: column;
  justify-content: center;
  min-height: calc(var(--art-h) + 96px);
  padding: 30px calc(var(--art-w) + 64px) 30px 32px;
  border: 1px solid var(--border);
  border-radius: 20px;
  background: radial-gradient(90% 120% at 76% 42%, var(--studio-1) 0%, var(--studio-2) 52%, var(--studio-3) 100%);
}
.top::before, .top h1::after, .top .sub::after, .top::after {
  content: "";
  position: absolute;
  pointer-events: none;
}
.top::before {
  z-index: 0;
  left: var(--art-left);
  top: var(--art-top);
  width: var(--art-w);
  height: var(--art-h);
  background: var(--art-card) center / 100% 100% no-repeat;
}
.top h1::after, .top .sub::after {
  z-index: 1;
  top: calc(var(--art-top) + var(--art-h) * 109 / 230 - var(--fan) / 2);
  width: var(--fan);
  height: var(--fan);
  background: var(--art-fan) center / 100% 100% no-repeat;
  animation: gc-fan var(--fan-time, 1.8s) linear infinite;
}
.top h1::after { left: calc(var(--art-left) + var(--art-w) * 190 / 560 - var(--fan) / 2); }
.top .sub::after { left: calc(var(--art-left) + var(--art-w) * 380 / 560 - var(--fan) / 2); animation-delay: -0.37s; }
@keyframes gc-fan { to { transform: rotate(360deg); } }
.top::after {
  z-index: 2;
  left: calc(var(--art-left) + var(--art-w) * 64 / 560);
  top: calc(var(--art-top) + var(--art-h) * 32 / 230 - 1.5px);
  width: calc(var(--art-w) * 210 / 560);
  height: 3px;
  border-radius: 2px;
  background: var(--lamp, var(--series-1));
  box-shadow: 0 0 12px 1px var(--lamp, var(--series-1));
}
main:has(> .verdict.pass) > .top::after { --lamp: var(--good); }
main:has(> .verdict.warn) > .top::after { --lamp: var(--warning); }
main:has(> .verdict.fail) > .top::after { --lamp: var(--critical); }
main:has(> .verdict.error) > .top::after { --lamp: var(--serious); }
.eyebrow { margin: 0; font-size: 13px; color: var(--text-secondary); }
.top h1 { margin: 6px 0 0; font-size: 34px; line-height: 1.12; font-weight: 600; text-wrap: balance; }
.sub { margin: 14px 0 0; font-size: 14px; color: var(--text-secondary); }
.art-caption {
  position: absolute;
  z-index: 1;
  margin: 0;
  left: var(--art-left);
  width: var(--art-w);
  top: calc(var(--art-top) + var(--art-h) + 4px);
  text-align: center;
  font-size: 12px;
  color: var(--text-secondary);
}
h2 { margin: 0; font-size: 21px; line-height: 1.25; font-weight: 600; }
.banner {
  margin: 16px 0 0;
  padding: 12px 16px 12px 18px;
  border-radius: 12px;
  border-left: 4px solid var(--warning);
  background: var(--warning-wash);
  font-size: 14px;
}

/* ---- verdict: joins the hero as its bottom band */
.verdict {
  display: flex;
  align-items: center;
  gap: 16px;
  margin: 16px 0 0;
  padding: 18px 32px;
  border: 1px solid var(--border);
  border-radius: 20px;
  background-color: var(--surface-1);
}
.verdict.pass { background-image: linear-gradient(var(--good-wash), var(--good-wash)); }
.verdict.warn { background-image: linear-gradient(var(--warning-wash), var(--warning-wash)); }
.verdict.fail { background-image: linear-gradient(var(--critical-wash), var(--critical-wash)); }
.verdict.error { background-image: linear-gradient(var(--serious-wash), var(--serious-wash)); }
.top:has(+ .verdict) { border-bottom-left-radius: 0; border-bottom-right-radius: 0; }
.top + .verdict { margin-top: 0; border-top: 0; border-top-left-radius: 0; border-top-right-radius: 0; }
.verdict-icon {
  flex: none;
  width: 44px;
  height: 44px;
  border-radius: 50%;
  font-size: 0;
  background: var(--text-secondary) var(--icon-dash) center / 24px no-repeat;
}
.verdict.pass .verdict-icon { background-color: var(--good); background-image: var(--icon-check); }
.verdict.warn .verdict-icon { background-color: var(--warning); background-image: var(--icon-bang); }
.verdict.fail .verdict-icon { background-color: var(--critical); background-image: var(--icon-cross); }
.verdict.error .verdict-icon { background-color: var(--serious); background-image: var(--icon-question); }
.verdict > div { display: flex; flex-wrap: wrap; align-items: baseline; column-gap: 14px; row-gap: 2px; }
.verdict-word { margin: 0; font-size: 28px; line-height: 1.15; font-weight: 600; }
.verdict-text { margin: 0; font-size: 16px; }
.counts { flex-basis: 100%; margin: 0; font-size: 14px; color: var(--text-secondary); }

/* ---- key numbers: one strip with hairline dividers that survive wrapping */
.tiles {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(140px, 1fr));
  margin: 28px 0 0;
  border-top: 1px solid var(--grid);
  border-bottom: 1px solid var(--grid);
  overflow: hidden;
}
.tile {
  /* subgrid lines up labels, numbers and notes across the strip even when a label wraps */
  display: grid;
  grid-row: span 3;
  grid-template-rows: subgrid;
  align-content: start;
  margin: -1px 0 0 -1px;
  padding: 16px 18px 15px;
  border-left: 1px solid var(--grid);
  border-top: 1px solid var(--grid);
}
.tile-label { margin: 0; font-size: 13px; color: var(--text-secondary); }
.tile-value { margin: 4px 0 0; font-size: clamp(24px, 2.9vw, 30px); line-height: 1.1; font-weight: 600; }
.tile-unit { margin-left: 5px; font-family: var(--font-text); font-size: 14px; font-weight: 500; color: var(--text-secondary); }
.tile-sub { margin: 4px 0 0; font-size: 12.5px; color: var(--text-secondary); }
)CSS"
    R"CSS(
.top {
  --art-card: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 560 230'%3E%3Cdefs%3E%3ClinearGradient id='sh' x1='0' y1='0' x2='0' y2='1'%3E%3Cstop offset='0' stop-color='%234d565f'/%3E%3Cstop offset='.07' stop-color='%233a424a'/%3E%3Cstop offset='.6' stop-color='%232b3137'/%3E%3Cstop offset='1' stop-color='%231e2226'/%3E%3C/linearGradient%3E%3ClinearGradient id='face' x1='0' y1='0' x2='1' y2='0'%3E%3Cstop offset='0' stop-color='%23ffffff' stop-opacity='.07'/%3E%3Cstop offset='.5' stop-color='%23ffffff' stop-opacity='0'/%3E%3Cstop offset='1' stop-color='%23ffffff' stop-opacity='.05'/%3E%3C/linearGradient%3E%3ClinearGradient id='br' x1='0' y1='0' x2='1' y2='0'%3E%3Cstop offset='0' stop-color='%23e3e7eb'/%3E%3Cstop offset='.5' stop-color='%23c2c9cf'/%3E%3Cstop offset='1' stop-color='%2398a2ab'/%3E%3C/linearGradient%3E%3ClinearGradient id='au' x1='0' y1='0' x2='0' y2='1'%3E%3Cstop offset='0' stop-color='%23f3d98a'/%3E%3Cstop offset='1' stop-color='%23b88f2c'/%3E%3C/linearGradient%3E%3CradialGradient id='well' cx='.5' cy='.5' r='.5'%3E%3Cstop offset='.8' stop-color='%230c0e10'/%3E%3Cstop offset='1' stop-color='%231b1f23'/%3E%3C/radialGradient%3E%3Cfilter id='soft' x='-.1' y='-2' width='1.2' height='5'%3E%3CfeGaussianBlur stdDeviation='7'/%3E%3C/filter%3E%3C/defs%3E%3Cellipse cx='290' cy='212' rx='236' ry='8' fill='%230b1014' opacity='.28' filter='url(%23soft)'/%3E%3Crect x='40' y='176' width='474' height='17' rx='2' fill='%231f2c26'/%3E%3Crect x='40' y='176' width='474' height='2' fill='%232f4238'/%3E%3Cg fill='url(%23au)'%3E%3Crect x='132.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='136.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='141.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='145.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='150.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='155.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='159.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='164.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='168.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='173.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='178.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='189.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='194.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='198.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='203.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='208.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='212.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='217.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='221.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='226.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='231.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='235.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='240.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='244.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='249.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='254.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='258.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='263.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='267.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='272.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='277.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='281.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='286.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='290.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='295.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='300.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='304.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='309.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='313.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='318.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='323.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='327.6' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='332.2' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='336.8' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='341.4' y='193' width='3.2' height='11' rx='0.8'/%3E%3Crect x='346.0' y='193' width='3.2' height='11' rx='0.8'/%3E%3C/g%3E%3Cpath d='M8 16 H40 V26 H34 V202 H14 V26 H8 Z' fill='url(%23br)'/%3E%3Cg fill='%232a3037'%3E%3Crect x='17' y='44' width='12' height='22' rx='2'/%3E%3Crect x='17' y='74' width='12' height='22' rx='2'/%3E%3Crect x='17' y='104' width='12' height='22' rx='2'/%3E%3Crect x='17' y='134' width='12' height='16' rx='2'/%3E%3C/g%3E%3Cpath d='M40 32 H524 L540 48 V170 L524 186 H56 L40 170 Z' fill='url(%23sh)'/%3E%3Cpath d='M40 32 H524 L540 48 V170 L524 186 H56 L40 170 Z' fill='url(%23face)'/%3E%3Cpath d='M41 33.5 H523.5' stroke='%238a96a1' stroke-opacity='.55' stroke-width='1.2'/%3E%3Cpath d='M40 32 H524 L540 48 V170 L524 186 H56 L40 170 Z' fill='none' stroke='%230f1214' stroke-opacity='.6'/%3E%3Cpath d='M285 46 V174' stroke='%2315191c' stroke-opacity='.55' stroke-width='2'/%3E%3Cpath d='M286.5 46 V174' stroke='%236b7680' stroke-opacity='.25'/%3E%3Cg fill='%2314181b'%3E%3Crect x='486' y='58' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='58' width='16' height='5' rx='2.5'/%3E%3Crect x='486' y='72' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='72' width='16' height='5' rx='2.5'/%3E%3Crect x='486' y='86' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='86' width='16' height='5' rx='2.5'/%3E%3Crect x='486' y='100' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='100' width='16' height='5' rx='2.5'/%3E%3Crect x='486' y='114' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='114' width='16' height='5' rx='2.5'/%3E%3Crect x='486' y='128' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='128' width='16' height='5' rx='2.5'/%3E%3Crect x='486' y='142' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='142' width='16' height='5' rx='2.5'/%3E%3Crect x='486' y='156' width='16' height='5' rx='2.5'/%3E%3Crect x='508' y='156' width='16' height='5' rx='2.5'/%3E%3C/g%3E%3Crect x='456' y='23' width='44' height='11' rx='2' fill='%2314181b'/%3E%3Crect x='460' y='26' width='36' height='3' rx='1.5' fill='%232d343b'/%3E%3Ccircle cx='190' cy='109' r='69' fill='%2323292e'/%3E%3Ccircle cx='190' cy='109' r='69' fill='none' stroke='%2359646e' stroke-opacity='.55' stroke-width='1.2'/%3E%3Ccircle cx='190' cy='109' r='63' fill='url(%23well)'/%3E%3Ccircle cx='380' cy='109' r='69' fill='%2323292e'/%3E%3Ccircle cx='380' cy='109' r='69' fill='none' stroke='%2359646e' stroke-opacity='.55' stroke-width='1.2'/%3E%3Ccircle cx='380' cy='109' r='63' fill='url(%23well)'/%3E%3C/svg%3E");
  --art-fan: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='-64 -64 128 128'%3E%3Cdefs%3E%3ClinearGradient id='g' x1='0' y1='0' x2='1' y2='1'%3E%3Cstop offset='0' stop-color='%235d6771'/%3E%3Cstop offset='.55' stop-color='%23353c43'/%3E%3Cstop offset='1' stop-color='%2322272c'/%3E%3C/linearGradient%3E%3CradialGradient id='h' cx='.38' cy='.32' r='.75'%3E%3Cstop offset='0' stop-color='%2386929c'/%3E%3Cstop offset='.55' stop-color='%23454d55'/%3E%3Cstop offset='1' stop-color='%23262b30'/%3E%3C/radialGradient%3E%3C/defs%3E%3Cg fill='url(%23g)' stroke='%230b0d0f' stroke-opacity='.55' stroke-width='.6'%3E%3Cpath id='b' d='M-1.62 -15.42 Q-4.60 -43.76 16.12 -56.23 A58.5 58.5 0 0 1 34.39 -47.33 Q24.43 -29.11 4.79 -14.74 A15.5 15.5 0 0 0 -1.62 -15.42Z'/%3E%3Cuse href='%23b' transform='rotate(32.73)'/%3E%3Cuse href='%23b' transform='rotate(65.45)'/%3E%3Cuse href='%23b' transform='rotate(98.18)'/%3E%3Cuse href='%23b' transform='rotate(130.91)'/%3E%3Cuse href='%23b' transform='rotate(163.64)'/%3E%3Cuse href='%23b' transform='rotate(196.36)'/%3E%3Cuse href='%23b' transform='rotate(229.09)'/%3E%3Cuse href='%23b' transform='rotate(261.82)'/%3E%3Cuse href='%23b' transform='rotate(294.55)'/%3E%3Cuse href='%23b' transform='rotate(327.27)'/%3E%3C/g%3E%3Ccircle r='59.5' fill='none' stroke='%233b434a' stroke-width='2.2'/%3E%3Ccircle r='60.8' fill='none' stroke='%238e99a3' stroke-opacity='.25' stroke-width='.6'/%3E%3Ccircle r='18' fill='%2316191c'/%3E%3Ccircle r='14' fill='url(%23h)'/%3E%3Ccircle r='14' fill='none' stroke='%23a3aeb7' stroke-opacity='.35' stroke-width='.8'/%3E%3Ccircle r='4.5' fill='%231b1f23'/%3E%3C/svg%3E");
}
)CSS";

static const char kReportCss2[] = R"CSS(
/* ---- sections read as a report: open blocks under ruled headings */
.card { margin: 48px 0 0; padding: 0; background: none; border: 0; }
.card > h2 { padding-bottom: 10px; margin-bottom: 6px; border-bottom: 2px solid var(--text-primary); }
.checks { list-style: none; margin: 0; padding: 0; }
.check { border-top: 1px solid var(--grid); }
.check:first-child { border-top: none; }
.check summary, .check .row {
  display: grid;
  grid-template-columns: 84px minmax(160px, 260px) 1fr 16px;
  gap: 14px;
  align-items: baseline;
  padding: 13px 10px;
  border-radius: 8px;
}
.check summary { cursor: pointer; list-style: none; }
.check summary:hover { background: var(--surface-2); }
.check summary::-webkit-details-marker { display: none; }
.check summary::after {
  content: "";
  justify-self: end;
  align-self: center;
  width: 7px;
  height: 7px;
  margin-right: 3px;
  border-right: 2px solid var(--text-secondary);
  border-bottom: 2px solid var(--text-secondary);
  transform: rotate(-45deg);
  transition: transform 0.15s ease;
}
.check details[open] > summary::after { transform: rotate(45deg); }
.check summary:focus-visible { outline: 2px solid var(--series-1); outline-offset: 2px; }
.check-title { font-weight: 600; }
.check-summary { font-size: 14px; }
.pill {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  justify-self: start;
  padding: 2px 9px 2px 3px;
  border-radius: 999px;
  font-size: 11.5px;
  font-weight: 650;
  letter-spacing: 0.06em;
  white-space: nowrap;
  background: var(--neutral-wash);
  color: var(--text-primary);
}
.pill .glyph {
  flex: none;
  width: 17px;
  height: 17px;
  border-radius: 50%;
  /* The typed symbol stays (invisible, centered as before) so the badge keeps its text baseline
     and lines up with its row. */
  display: inline-flex;
  align-items: center;
  justify-content: center;
  font-size: 10.5px;
  font-weight: 700;
  color: transparent;
  overflow: hidden;
  background: var(--text-secondary) var(--icon-dash) center / 11px no-repeat;
}
.pill.pass { background: var(--good-wash); }
.pill.pass .glyph { background-color: var(--good); background-image: var(--icon-check); }
.pill.warn { background: var(--warning-wash); }
.pill.warn .glyph { background-color: var(--warning); background-image: var(--icon-bang); }
.pill.fail { background: var(--critical-wash); }
.pill.fail .glyph { background-color: var(--critical); background-image: var(--icon-cross); }
.pill.error { background: var(--serious-wash); }
.pill.error .glyph { background-color: var(--serious); background-image: var(--icon-question); }
.pill.info .glyph { background-image: var(--icon-info); }
.detail { padding: 0 10px 18px 108px; }
.notes { margin: 4px 0 12px; padding-left: 18px; font-size: 14px; max-width: 76ch; }
.notes li { margin: 5px 0; }
.notes li::marker { color: var(--text-secondary); }
table { border-collapse: collapse; }
.facts { width: 100%; font-size: 13.5px; font-variant-numeric: tabular-nums; }
.facts th {
  width: 44%;
  padding: 7px 16px 7px 0;
  text-align: left;
  vertical-align: top;
  font-weight: 400;
  color: var(--text-secondary);
  border-bottom: 1px solid var(--grid);
}
.facts td { padding: 7px 0; border-bottom: 1px solid var(--grid); }
.facts tr:last-child th, .facts tr:last-child td { border-bottom: none; }
.took { margin: 8px 0 0; font-size: 12px; color: var(--text-secondary); }
.hint { margin: 10px 0 4px; font-size: 13px; color: var(--text-secondary); }
.chart { position: relative; height: 176px; margin: 14px 0 2px; border-radius: 8px; }
.chart:focus-visible { outline: 2px solid var(--series-1); outline-offset: 4px; }
.chart svg { display: block; overflow: visible; }
.chart text { font-family: var(--font-text); font-size: 11px; fill: var(--text-secondary); }
.chart .chart-title { font-family: var(--font-display); font-size: 14px; font-weight: 600; fill: var(--text-primary); }
.chart .end-label { font-size: 12px; font-weight: 600; fill: var(--text-primary); }
.chart .tick { font-variant-numeric: tabular-nums; }
.g-grid { stroke: var(--grid); stroke-width: 1; }
.g-axis { stroke: var(--axis); stroke-width: 1; }
.g-area { fill: var(--series-1); fill-opacity: 0.10; stroke: none; }
.g-line { fill: none; stroke: var(--series-1); stroke-width: 2; stroke-linejoin: round; stroke-linecap: round; }
.g-dot { fill: var(--series-1); stroke: var(--surface-1); stroke-width: 2; }
.g-line.s2 { stroke: var(--series-2); }
.g-line.s3 { stroke: var(--series-3); stroke-dasharray: 5 3; }
.g-dot.s2 { fill: var(--series-2); }
.g-dot.s3 { fill: var(--series-3); }
.chart .legend { font-size: 12px; fill: var(--text-secondary); }
.chart .halo { paint-order: stroke; stroke: var(--surface-1); stroke-width: 4px; stroke-linejoin: round; }
.g-ref { stroke: var(--axis); stroke-width: 1.5; }
.g-ref-warn { stroke: var(--warning); stroke-width: 1.5; }
.g-cross { stroke: var(--text-secondary); stroke-width: 1; }
.tooltip {
  position: fixed;
  z-index: 20;
  pointer-events: none;
  min-width: 168px;
  padding: 8px 12px;
  border-radius: 10px;
  background: var(--surface-1);
  color: var(--text-primary);
  border: 1px solid var(--border);
  box-shadow: var(--shadow);
  font-size: 13px;
}
.tooltip .tt-time { color: var(--text-secondary); font-size: 12px; margin-bottom: 4px; }
.tooltip .tt-row { display: flex; gap: 10px; align-items: baseline; padding: 1px 0; }
.tooltip .tt-row strong { font-weight: 650; min-width: 64px; font-variant-numeric: tabular-nums; }
.tooltip .tt-row span { color: var(--text-secondary); }
.table-view { margin-top: 14px; }
.table-view summary { cursor: pointer; font-size: 14px; color: var(--text-secondary); }
.scroll { max-height: 360px; overflow: auto; margin-top: 8px; border: 1px solid var(--grid); border-radius: 8px; }
.data { width: 100%; font-size: 12.5px; font-variant-numeric: tabular-nums; }
.data th {
  position: sticky;
  top: 0;
  background: var(--surface-1);
  text-align: left;
  font-weight: 600;
  padding: 6px 10px;
  border-bottom: 1px solid var(--grid);
}
.data td { padding: 4px 10px; border-bottom: 1px solid var(--grid); white-space: nowrap; }
/* ---- --compare: before / after */
.cmp { display: inline-block; padding: 1px 9px; border-radius: 999px; font-size: 12.5px; font-weight: 600; }
.cmp.worse { background: var(--critical-wash); }
.cmp.better { background: var(--good-wash); }
.cmp.same { color: var(--text-secondary); padding-left: 0; }
.cmp-counts { margin: 6px 0 10px; font-size: 14px; color: var(--text-secondary); }
.cmp-counts .cmp { color: var(--text-primary); }
.cmp-status { list-style: none; padding: 0; margin: 8px 0 12px; }
.cmp-status li { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; padding: 6px 0; border-bottom: 1px solid var(--grid); }
.cmp-status .check-title { min-width: 220px; }
#compare .scroll { max-height: none; }
.cmp-table tbody th { position: static; background: none; font-weight: 500; border-bottom: 1px solid var(--grid); }
.cmp-table tr.worse th { box-shadow: inset 3px 0 0 var(--critical); }
.cmp-table tr.better th { box-shadow: inset 3px 0 0 var(--good); }
footer { margin-top: 56px; padding-top: 16px; border-top: 1px solid var(--grid); font-size: 13px; color: var(--text-secondary); }
footer p { margin: 4px 0; max-width: 80ch; }
@media (min-width: 761px) {
  /* GPU details: two columns of label/value pairs */
  .card > .facts tbody { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); column-gap: 40px; }
  .card > .facts tr { display: grid; grid-template-columns: minmax(0, 44%) minmax(0, 1fr); border-bottom: 1px solid var(--grid); }
  .card > .facts th, .card > .facts td { width: auto; border-bottom: 0; }
}
@media (max-width: 760px) {
  .page { padding: 16px 14px 40px; }
  .top {
    --art-w: min(300px, calc(100vw - 76px));
    --art-left: calc(50% - var(--art-w) / 2);
    --art-top: 20px;
    min-height: 0;
    padding: calc(var(--art-h) + 58px) 20px 22px;
    border-radius: 16px;
  }
  .top h1 { font-size: 26px; }
  .verdict { padding: 16px 20px; border-radius: 16px; }
  .verdict-word { font-size: 24px; }
  .tiles { grid-template-columns: repeat(2, minmax(0, 1fr)); }
  .tile:last-child:nth-child(odd) { grid-column: 1 / -1; }
  .tile-value { font-size: 26px; }
  .check summary, .check .row { grid-template-columns: 76px 1fr 16px; }
  .check-summary { grid-column: 2 / 3; }
  .detail { padding-left: 10px; }
  .facts th { width: 50%; }
}
@media (prefers-reduced-motion: reduce) {
  .top h1::after, .top .sub::after { animation: none; }
  .check summary::after { transition: none; }
}
@media print {
  body, html { background: #ffffff; }
  .top h1::after, .top .sub::after { animation: none; }
  .top, .verdict, .pill, .verdict-icon { -webkit-print-color-adjust: exact; print-color-adjust: exact; }
  .top, .verdict, .tile, .check { break-inside: avoid; }
}
)CSS";

static const char kReportJs1[] = R"JS(
(function () {
  "use strict";
  var dataEl = document.getElementById("soak-data");
  if (!dataEl) return;
  var D = JSON.parse(dataEl.textContent);
  var N = D.t.length;
  if (!N) return;
  var tip = document.getElementById("tip");
  var NS = "http://www.w3.org/2000/svg";
  var DEG = "\u00b0C";
  var lim = D.limits || {};
  var specs = [
    // minSpan keeps normal sensor jitter from filling the whole plot height.
    { id: "chart-temp", key: "temp", title: "GPU temperature", unit: DEG, minSpan: function () { return 20; },
      extra: [{ key: "hotspot", label: "hot spot", cls: "s2" }, { key: "memj", label: "memory", cls: "s3" }],
      ref: lim.slowdown_c > 0 ? { y: lim.slowdown_c, label: "slowdown " + lim.slowdown_c + " " + DEG, warn: true } : null },
    { id: "chart-sm", key: "sm", title: "SM clock", unit: "MHz", minSpan: function (hi) { return 0.25 * hi; }, ref: null },
    { id: "chart-power", key: "power", title: "Board power", unit: "W", minSpan: function (hi) { return 0.3 * hi; },
      ref: lim.power_limit_w > 0 ? { y: lim.power_limit_w, label: "limit " + Math.round(lim.power_limit_w) + " W", warn: false } : null }
  ];
  var tMin = D.t[0], tMax = D.t[N - 1];
  if (!(tMax > tMin)) tMax = tMin + 1;
  var charts = [];
  var current = -1;

  function mk(tag, attrs, parent) {
    var e = document.createElementNS(NS, tag);
    for (var k in attrs) if (Object.prototype.hasOwnProperty.call(attrs, k)) e.setAttribute(k, attrs[k]);
    if (parent) parent.appendChild(e);
    return e;
  }
  function niceStep(range, count) {
    var raw = range / Math.max(1, count);
    var mag = Math.pow(10, Math.floor(Math.log(raw) / Math.LN10));
    var n = raw / mag;
    var s = n <= 1 ? 1 : n <= 2 ? 2 : n <= 2.5 ? 2.5 : n <= 5 ? 5 : 10;
    return s * mag;
  }
  function timeStep(range, count) {
    var steps = [5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600];
    var raw = range / Math.max(1, count);
    for (var i = 0; i < steps.length; i++) if (steps[i] >= raw) return steps[i];
    return steps[steps.length - 1];
  }
  function mmss(s) {
    s = Math.round(s);
    var m = Math.floor(s / 60), r = s % 60;
    return m + ":" + (r < 10 ? "0" : "") + r;
  }
  function mmssTenths(s) {
    var d = Math.round(s * 10), m = Math.floor(d / 600), r = d % 600, sec = Math.floor(r / 10);
    return m + ":" + (sec < 10 ? "0" : "") + sec + "." + (r % 10);
  }
  function fmtNum(x) { return Math.round(x).toLocaleString("en-US"); }

  function render() {
    charts = [];
    specs.forEach(function (sp) {
      var host = document.getElementById(sp.id);
      if (!host) return;
      while (host.firstChild) host.removeChild(host.firstChild);
      var vals = D[sp.key] || [];
      var finite = vals.filter(function (x) { return x !== null; });
      if (!finite.length) { host.style.display = "none"; return; }
      // Extra lines on the same axes (hot spot and memory on the temperature chart).
      var extras = (sp.extra || []).filter(function (e) {
        return D[e.key] && D[e.key].some(function (x) { return x !== null; });
      });
      var all = finite.slice();
      extras.forEach(function (e) {
        D[e.key].forEach(function (x) { if (x !== null) all.push(x); });
      });
      var W = Math.max(300, host.clientWidth), H = 176;  // H grows when the legend needs a row
      var m = { l: 50, r: 70, t: 28, b: 26 };
      // A legend that does not fit beside the title gets its own row (rough text widths).
      var legendW = 0;
      extras.forEach(function (e) { legendW += 34 + 6.5 * e.label.length; });
      if (extras.length) legendW += 34 + 6.5 * 3;
      var legendRow = extras.length && 8.5 * 18 + legendW + 16 > W ? 2 : 1;
      if (legendRow === 2) { m.t += 20; H += 20; }
      host.style.height = H + "px";
      var lo = Math.min.apply(null, all), hi = Math.max.apply(null, all);
      if (sp.ref) { lo = Math.min(lo, sp.ref.y); hi = Math.max(hi, sp.ref.y); }
      var span = Math.max(2, sp.minSpan ? sp.minSpan(hi) : 0);
      if (hi - lo < span) { var mid = (hi + lo) / 2; lo = mid - span / 2; hi = mid + span / 2; }
      if (lo < 0 && Math.min.apply(null, all) >= 0) { hi -= lo; lo = 0; }
      var pad = (hi - lo) * 0.08;
      var step = niceStep(hi - lo + 2 * pad, 4);
      var y0 = Math.floor((lo - pad) / step) * step, y1 = Math.ceil((hi + pad) / step) * step;
      if (sp.key !== "sm" && y0 < 0 && lo >= 0) y0 = 0;
      var pw = W - m.l - m.r, ph = H - m.t - m.b;
      var X = function (t) { return m.l + (t - tMin) / (tMax - tMin) * pw; };
      var Y = function (y) { return m.t + (1 - (y - y0) / (y1 - y0)) * ph; };
      var svg = mk("svg", { width: W, height: H, viewBox: "0 0 " + W + " " + H, "aria-hidden": "true", focusable: "false" }, host);
      mk("text", { x: 0, y: 14, "class": "chart-title" }, svg).textContent =
        (extras.length ? "Temperatures" : sp.title) + " (" + sp.unit + ")";
      if (extras.length) {  // legend, right-aligned on the title row
        var keys = [{ label: "GPU", cls: "" }].concat(extras), lx = W - m.r + 60, ly = legendRow === 2 ? 34 : 14;
        for (var k = keys.length - 1; k >= 0; k--) {
          var lt = mk("text", { x: lx, y: ly, "text-anchor": "end", "class": "legend" }, svg);
          lt.textContent = keys[k].label;
          var tw = lt.getComputedTextLength ? lt.getComputedTextLength() : 7 * keys[k].label.length;
          mk("line", { x1: lx - tw - 22, x2: lx - tw - 6, y1: ly - 4, y2: ly - 4, "class": "g-line " + keys[k].cls }, svg);
          lx -= tw + 34;
        }
      }
      for (var g = y0; g <= y1 + step / 2; g += step) {
        var gy = Math.round(Y(g)) + 0.5;
        mk("line", { x1: m.l, x2: W - m.r, y1: gy, y2: gy, "class": g === y0 ? "g-axis" : "g-grid" }, svg);
        mk("text", { x: m.l - 8, y: gy + 4, "text-anchor": "end", "class": "tick" }, svg).textContent = fmtNum(g);
      }
      var xs = timeStep(tMax - tMin, Math.max(2, Math.floor(pw / 90)));
      for (var tx = Math.ceil(tMin / xs) * xs; tx <= tMax + 1e-6; tx += xs) {
        mk("text", { x: X(tx), y: H - 6, "text-anchor": "middle", "class": "tick" }, svg).textContent = mmss(tx);
      }
      if (sp.ref) {
        var ry = Math.round(Y(sp.ref.y)) + 0.5;
        mk("line", { x1: m.l, x2: W - m.r, y1: ry, y2: ry, "class": sp.ref.warn ? "g-ref-warn" : "g-ref" }, svg);
        // With extra lines the limit is labelled as the GPU's, under the line on the left, clear of the hot spot.
        if (!extras.length) mk("text", { x: W - m.r, y: ry - 5, "text-anchor": "end" }, svg).textContent = sp.ref.label;
      }
      var line = "", area = "", seg = [];
      var base = Y(y0);
      function flush() {
        if (!seg.length) return;
        area += "M" + seg[0][0] + "," + base;
        for (var j = 0; j < seg.length; j++) area += "L" + seg[j][0] + "," + seg[j][1];
        area += "L" + seg[seg.length - 1][0] + "," + base + "Z";
        seg = [];
      }
      for (var i = 0; i < N; i++) {
        if (vals[i] === null || vals[i] === undefined) { flush(); continue; }
        var px = X(D.t[i]).toFixed(1), py = Y(vals[i]).toFixed(1);
        line += (seg.length ? "L" : "M") + px + "," + py;
        seg.push([px, py]);
      }
      flush();
      mk("path", { d: area, "class": "g-area" }, svg);
      mk("path", { d: line, "class": "g-line" }, svg);
      var li = N - 1;
      while (li > 0 && (vals[li] === null || vals[li] === undefined)) li--;
      var ex = X(D.t[li]), ey = Y(vals[li]);
      mk("circle", { cx: ex, cy: ey, r: 4, "class": "g-dot" }, svg);
      var ends = [{ y: ey, text: fmtNum(vals[li]) + " " + sp.unit }];
      var lines = [];
      extras.forEach(function (e) {
        var ev = D[e.key], d = "", started = false;
        for (var i = 0; i < N; i++) {
          if (ev[i] === null || ev[i] === undefined) { started = false; continue; }
          d += (started ? "L" : "M") + X(D.t[i]).toFixed(1) + "," + Y(ev[i]).toFixed(1);
          started = true;
        }
        mk("path", { d: d, "class": "g-line " + e.cls }, svg);
        var j = N - 1;
        while (j > 0 && (ev[j] === null || ev[j] === undefined)) j--;
        if (ev[j] !== null && ev[j] !== undefined) {
          mk("circle", { cx: X(D.t[j]), cy: Y(ev[j]), r: 4, "class": "g-dot " + e.cls }, svg);
          ends.push({ y: Y(ev[j]), text: fmtNum(ev[j]) + " " + sp.unit });
        }
        lines.push({ vals: ev, dot: mk("circle", { cx: 0, cy: 0, r: 4, "class": "g-dot " + e.cls, visibility: "hidden" }, svg) });
      });
      // End labels, pushed apart so they do not overlap.
      ends.sort(function (a, b) { return a.y - b.y; });
      for (var q = 1; q < ends.length; q++) if (ends[q].y < ends[q - 1].y + 14) ends[q].y = ends[q - 1].y + 14;
      ends.forEach(function (e) {
        mk("text", { x: ex + 9, y: e.y + 4, "class": "end-label" }, svg).textContent = e.text;
      });
      if (sp.ref && extras.length)  // drawn last, with a halo, so it reads over the lines
        mk("text", { x: m.l + 6, y: Math.round(Y(sp.ref.y)) + 14, "class": "halo" }, svg).textContent = "GPU " + sp.ref.label;
      var cross = mk("line", { x1: 0, x2: 0, y1: m.t, y2: H - m.b, "class": "g-cross", visibility: "hidden" }, svg);
      var hdot = mk("circle", { cx: 0, cy: 0, r: 4, "class": "g-dot", visibility: "hidden" }, svg);
      var hit = mk("rect", { x: m.l - 6, y: 0, width: pw + 12, height: H, fill: "transparent" }, svg);
      var chart = { sp: sp, host: host, svg: svg, X: X, Y: Y, cross: cross, hdot: hdot, vals: vals, m: m, pw: pw, lines: lines };
      charts.push(chart);
      hit.addEventListener("pointermove", function (ev) {
        var rect = svg.getBoundingClientRect();
        var t = tMin + (ev.clientX - rect.left - m.l) / pw * (tMax - tMin);
        show(nearest(t), chart);
      });
      hit.addEventListener("pointerleave", hide);
    });
  }
)JS";

static const char kReportJs2[] = R"JS(
  function nearest(t) {
    var lo = 0, hi = N - 1;
    while (hi - lo > 1) {
      var mid = (lo + hi) >> 1;
      if (D.t[mid] < t) lo = mid; else hi = mid;
    }
    return Math.abs(D.t[lo] - t) <= Math.abs(D.t[hi] - t) ? lo : hi;
  }

  function addRow(value, label) {
    var row = document.createElement("div");
    row.className = "tt-row";
    var s = document.createElement("strong");
    s.textContent = value;
    var l = document.createElement("span");
    l.textContent = label;
    row.appendChild(s);
    row.appendChild(l);
    tip.appendChild(row);
  }

  function show(i, chart) {
    if (i < 0 || i >= N) return;
    current = i;
    charts.forEach(function (c) {
      var x = c.X(D.t[i]);
      c.cross.setAttribute("x1", x);
      c.cross.setAttribute("x2", x);
      c.cross.setAttribute("visibility", "visible");
      [{ vals: c.vals, dot: c.hdot }].concat(c.lines).forEach(function (l) {
        var v = l.vals[i];
        if (v === null || v === undefined) {
          l.dot.setAttribute("visibility", "hidden");
        } else {
          l.dot.setAttribute("cx", x);
          l.dot.setAttribute("cy", c.Y(v));
          l.dot.setAttribute("visibility", "visible");
        }
      });
    });
    while (tip.firstChild) tip.removeChild(tip.firstChild);
    var head = document.createElement("div");
    head.className = "tt-time";
    head.textContent = mmssTenths(D.t[i]) + " into the test";
    tip.appendChild(head);
    var rows = [["temp", "Temperature", " " + DEG], ["hotspot", "Hot spot", " " + DEG], ["memj", "Memory", " " + DEG],
                ["sm", "SM clock", " MHz"], ["power", "Power", " W"], ["fan", "Fan", "%"]];
    rows.forEach(function (r) {
      var v = D[r[0]] ? D[r[0]][i] : null;
      if (v !== null && v !== undefined) addRow(fmtNum(v) + r[2], r[1]);
    });
    var why = D.reasons ? D.reasons[i] : "";
    if (why && why !== "none") addRow(why, "clock limit");
    tip.hidden = false;
    var rect = chart.svg.getBoundingClientRect();
    var tw = tip.offsetWidth, th = tip.offsetHeight;
    var x = rect.left + chart.X(D.t[i]) + 14;
    if (x + tw > window.innerWidth - 8) x = rect.left + chart.X(D.t[i]) - tw - 14;
    var y = rect.top + chart.m.t;
    if (y + th > window.innerHeight - 8) y = window.innerHeight - th - 8;
    tip.style.left = Math.max(8, x) + "px";
    tip.style.top = Math.max(8, y) + "px";
  }

  function hide() {
    charts.forEach(function (c) {
      c.cross.setAttribute("visibility", "hidden");
      c.hdot.setAttribute("visibility", "hidden");
      c.lines.forEach(function (l) { l.dot.setAttribute("visibility", "hidden"); });
    });
    tip.hidden = true;
    current = -1;
  }

  function chartFor(host) {
    for (var k = 0; k < charts.length; k++) if (charts[k].host === host) return charts[k];
    return null;
  }

  specs.forEach(function (sp) {
    var host = document.getElementById(sp.id);
    if (!host) return;
    host.addEventListener("focus", function () {
      var c = chartFor(host);
      if (c) show(current >= 0 ? current : N - 1, c);
    });
    host.addEventListener("blur", hide);
    host.addEventListener("keydown", function (ev) {
      var c = chartFor(host);
      if (!c) return;
      var i = current >= 0 ? current : N - 1;
      var jump = Math.max(1, Math.round(N / 20));
      if (ev.key === "ArrowLeft") i -= ev.shiftKey ? jump : 1;
      else if (ev.key === "ArrowRight") i += ev.shiftKey ? jump : 1;
      else if (ev.key === "Home") i = 0;
      else if (ev.key === "End") i = N - 1;
      else if (ev.key === "Escape") { hide(); return; }
      else return;
      ev.preventDefault();
      show(Math.max(0, Math.min(N - 1, i)), c);
    });
  });

  var timer = null;
  window.addEventListener("resize", function () {
    if (timer) clearTimeout(timer);
    timer = setTimeout(function () { hide(); render(); }, 120);
  });
  window.addEventListener("scroll", function () { if (!tip.hidden) hide(); }, { passive: true });
  render();
})();
(function () {
  "use strict";
  // The drawing's fans spin faster the hotter the heat test ran: about 3 s per turn at 40 C, 0.5 s at 95 C.
  var top = document.querySelector("header.top");
  var el = document.getElementById("soak-data");
  if (!top || !el) return;
  var temps = [];
  try { temps = (JSON.parse(el.textContent).temp || []).filter(function (v) { return typeof v === "number"; }); } catch (e) { return; }
  if (!temps.length) return;
  var peak = Math.max.apply(null, temps);
  var secs = Math.max(0.5, Math.min(3, 3 - (peak - 40) * 2.5 / 55));
  top.style.setProperty("--fan-time", secs.toFixed(2) + "s");
  var cap = document.createElement("p");
  cap.className = "art-caption";
  cap.textContent = "Fan speed follows the " + Math.round(peak) + " °C heat-test peak";
  top.appendChild(cap);
})();
)JS";

}  // namespace gc
