// The stats page: draws what /api/stats answers (src/index.js; the fields: server/stats.c stats_json).
"use strict";
const $ = (id) => document.getElementById(id);
const num = new Intl.NumberFormat("en-US"), pct = new Intl.NumberFormat("en-US", { style: "percent" });
const plural = (n, one, many = one + "s") => `${num.format(n)} ${n === 1 ? one : many}`;
const dayName = (s, o) => new Date(s + "T00:00Z").toLocaleDateString("en-US", { timeZone: "UTC", ...o });

// Elements: names and numbers go in as text, never as HTML
function el(tag, attrs = {}, ...kids) {
  const e = tag.startsWith("svg:") ? document.createElementNS("http://www.w3.org/2000/svg", tag.slice(4)) : document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
  e.append(...kids);
  return e;
}
const strong = (s) => el("strong", {}, s);
const say = (id, ...parts) => $(id).replaceChildren(...parts);
function table(t, head, rows) {
  const isCell = (c) => c instanceof HTMLTableCellElement;
  const tr = (cells, tag) => el("tr", {}, ...cells.map((c) => (isCell(c) ? c : el(tag, {}, c))));
  t.replaceChildren(...(head ? [el("thead", {}, tr(head, "th"))] : []), el("tbody", {}, ...rows.map((r) => tr(r, "td"))));
}

// ---------------------------------------------------------------- the tooltip
const tip = $("tip");
function showTip(x, y, title, rows) {
  tip.replaceChildren(el("p", {}, title), ...rows.map(([key, value, label]) =>
    el("p", {}, ...(key ? [el("b", { class: "k-" + key })] : []), strong(value), " " + label)));
  tip.hidden = false;
  const r = tip.getBoundingClientRect(), left = x + 16 + r.width > innerWidth ? x - r.width - 16 : x + 16;
  const top = Math.min(y - r.height / 2, innerHeight - r.height - 8);
  tip.style.transform = `translate(${Math.max(8, left)}px, ${Math.max(8, top)}px)`;
}
const hideTip = () => (tip.hidden = true);

// ---------------------------------------------------------------- columns
// cols: [{ parts: [[color, value], ...] from the baseline up, label (under it, or ""), cap (over it, or ""),
//          title, rows }]. The pointer anywhere over a column, or the arrow keys, shows its tooltip.
function columns(box, cols, name, H) {
  const W = box.clientWidth, left = 40, top = 20, plot = H - top - 24;
  const most = Math.max(1, ...cols.map((c) => c.parts.reduce((s, p) => s + p[1], 0)));
  const rough = most / 3, ten = 10 ** Math.floor(Math.log10(rough));
  const step = Math.max(1, [1, 2, 5, 10].find((m) => m * ten >= rough) * ten);
  const max = Math.ceil(most / step) * step, y = (v) => top + plot * (1 - v / max);
  const slot = (W - left) / cols.length, w = Math.max(2, Math.min(24, slot - 2));
  const svg = el("svg:svg", { viewBox: `0 0 ${W} ${H}`, height: H, role: "img", "aria-label": name, tabindex: 0 });
  for (let v = 0; v <= max; v += step)
    svg.append(el("svg:line", { class: v ? "grid" : "base", x1: left, x2: W, y1: y(v), y2: y(v) }),
      el("svg:text", { x: left - 8, y: y(v) + 4, "text-anchor": "end" }, num.format(v)));
  const marks = cols.map((c, i) => {
    const g = el("svg:g", { class: "col" }), x = left + slot * i + (slot - w) / 2;
    const parts = c.parts.filter((p) => p[1] > 0);
    let sum = 0;
    parts.forEach(([color, v], k) => {
      const y0 = y(sum) - (k ? 2 : 0), y1 = Math.min(y((sum += v)), y0 - 1);
      const r = k === parts.length - 1 ? Math.min(4, w / 2, y0 - y1) : 0;
      g.append(el("svg:path", { class: "f-" + color, d: `M${x} ${y0}V${y1 + r}q0 ${-r} ${r} ${-r}h${w - 2 * r}q${r} 0 ${r} ${r}V${y0}z` }));
    });
    if (c.cap) g.append(el("svg:text", { class: "cap", x: x + w / 2, y: y(sum) - 6, "text-anchor": "middle" }, c.cap));
    if (c.label) svg.append(el("svg:text", { x: x + w / 2, y: H - 5, "text-anchor": "middle" }, c.label));
    return g;
  });
  svg.append(...marks);
  let at = -1;
  const pick = (i, px, py) => {
    marks[at]?.classList.remove("hot");
    at = i;
    svg.classList.toggle("on", i >= 0);
    if (i < 0) return hideTip();
    marks[i].classList.add("hot");
    const r = svg.getBoundingClientRect();
    showTip(px ?? r.left + left + slot * (i + 0.5), py ?? r.top + top + plot / 2, cols[i].title, cols[i].rows);
  };
  svg.addEventListener("pointermove", (e) => {
    const i = Math.floor((e.clientX - svg.getBoundingClientRect().left - left) / slot);
    pick(i >= 0 && i < cols.length ? i : -1, e.clientX, e.clientY);
  });
  svg.addEventListener("pointerleave", () => pick(-1));
  svg.addEventListener("blur", () => pick(-1));
  svg.addEventListener("keydown", (e) => {
    if (e.key === "Escape") pick(-1);
    const go = { ArrowRight: at + 1, ArrowLeft: at < 0 ? cols.length - 1 : at - 1, Home: 0, End: cols.length - 1 }[e.key];
    if (go === undefined) return;
    e.preventDefault();
    pick(Math.max(0, Math.min(cols.length - 1, go)));
  });
  box.replaceChildren(svg);
}

// ---------------------------------------------------------------- right now
// when a UTC hour of the day starts here, in minutes after midnight
const localMinutes = (h) => (((h * 60 - new Date().getTimezoneOffset()) % 1440) + 1440) % 1440;
const clock = (min) => new Date(2000, 0, 1, 0, min % 1440).toLocaleTimeString("en-US", { hour: "numeric", ...(min % 60 ? { minute: "2-digit" } : {}) });

function busiest(hours) { // the four hours in a row with the most players, in local time
  const a = hours.players.map((n, h) => ({ n: n / hours.days, min: localMinutes(h) })).sort((x, y) => x.min - y.min), four = [0, 1, 2, 3];
  let best = 0, most = -1;
  a.forEach((_, i) => {
    const n = four.reduce((s, k) => s + a[(i + k) % 24].n, 0);
    if (n > most) (most = n), (best = i);
  });
  return { a, hot: new Set(four.map((k) => (best + k) % 24)), from: clock(a[best].min), to: clock(a[best].min + 240) };
}

function drawNow({ up, at, stats: s }) {
  const { waiting, playing, battles } = s.live, here = waiting + playing, peak = busiest(s.hours);
  $("state").className = "state " + (up ? "up" : "down");
  say("state-text", up ? "Server online" : "No answer from the server");
  if (!up) {
    say("now-line", "The server may be down");
    say("now-sub", `The numbers below are from ${new Date(at).toLocaleString("en-US", { dateStyle: "long", timeStyle: "short" })}.`);
  } else if (!here) {
    say("now-line", "Nobody's on at the moment");
    say("now-sub", (s.total.battles ? `Most people play between ${peak.from} and ${peak.to} your time. ` : "") + "Start a battle and 34 bots fill in.");
  } else {
    const parts = [];
    if (playing) parts.push(`${num.format(playing)} in ${plural(battles, "battle")}`);
    if (waiting) parts.push(`${num.format(waiting)} waiting for a battle to start: join now to play together`);
    say("now-line", `${plural(here, "player")} on the server now`);
    say("now-sub", parts.join(", ") + ".");
  }
  $("places").replaceChildren(...Array.from({ length: 35 }, (_, i) => el("b", up && i < here ? { class: "on" } : {})));
}

// ---------------------------------------------------------------- the sections
function drawDays(s) {
  const by = new Map(s.days.map((d) => [d[0], d])), days = []; // (a day without a battle isn't sent)
  for (let t = Date.parse(s.days[0][0]); t <= Date.parse(s.days.at(-1)[0]); t += 864e5) {
    const k = new Date(t).toISOString().slice(0, 10);
    days.push(by.get(k) ?? [k, 0, 0, 0, 0, 0, 0, 0, 0]);
  }
  const today = new Date(s.now * 1000).toISOString().slice(0, 10), t = s.total;
  const top = days.reduce((a, b) => (b[1] > a[1] ? b : a)), topPlayers = days.reduce((a, b) => (b[3] > a[3] ? b : a));
  say("f-days", "The busiest day was ", strong(dayName(top[0], { weekday: "long", month: "long", day: "numeric" })), ", with ",
    strong(plural(top[1], "battle")), ". Of all battles, ", strong(pct.format(t.together / Math.max(1, t.battles))),
    ` had two or more real players. The most players on at once: ${num.format(t.peak)}.`);
  const every = Math.max(1, Math.ceil(days.length / Math.max(2, Math.floor($("c-days").clientWidth / 75))));
  const column = (d, i, parts, cap, rows) => ({ parts, cap, rows,
    label: (days.length - 1 - i) % every ? "" : dayName(d[0], { month: "short", day: "numeric" }),
    title: dayName(d[0], { weekday: "short", month: "short", day: "numeric" }) + (d[0] === today ? ", so far" : "") });
  columns($("c-days"), days.map((d, i) => column(d, i, [["gold", d[2]], ["blue", d[1] - d[2]]], d === top ? num.format(d[1]) : "", [
    ["", num.format(d[1]), d[1] === 1 ? "battle" : "battles"], ["gold", num.format(d[2]), "with other players"],
    ["blue", num.format(d[1] - d[2]), "one player and bots"]])), "Battles per day", 250);
  columns($("c-players"), days.map((d, i) => column(d, i, [["gold", d[3]]], d === topPlayers ? num.format(d[3]) : "", [
    ["", num.format(d[3]), d[3] === 1 ? "player" : "players"], ["", num.format(d[4]), "here for the first time"]])), "Players per day", 150);
  table($("t-days"), ["Day", "Battles", "With others", "Players", "New", "Knockouts", "Won by players"], days.toReversed().map((d) =>
    [dayName(d[0], { month: "short", day: "numeric", year: "numeric" }), ...[1, 2, 3, 4, 5, 6].map((k) => num.format(d[k]))]));
  say("since", "since " + dayName(s.since, { month: "long", day: "numeric", year: "numeric" }));
}

function drawHours({ hours }) {
  const p = busiest(hours), title = (x) => `${clock(x.min)} to ${clock(x.min + 60)}`, one = (n) => n.toFixed(1);
  say("f-hours", "The best time to find other players is ", strong(`${p.from} to ${p.to}`), " your time. Players on in each hour, on average over the last ",
    plural(hours.days, "day"), ":");
  columns($("c-hours"), p.a.map((x, i) => ({ parts: [[p.hot.has(i) ? "gold" : "mute", x.n]], cap: "", label: i % 6 ? "" : clock(x.min),
    title: title(x), rows: [["", one(x.n), "players on average"]] })), "Players by hour of the day, your time", innerWidth > 780 ? 330 : 230);
  table($("t-hours"), ["Your time", "Players on average"], p.a.map((x) => [title(x), one(x.n)]));
}

const who = (name) => el("bdi", {}, name);
function drawRanking({ ranking: r }) {
  const ends = new Date(r.ends * 1000).toLocaleString("en-US", { weekday: "long", hour: "numeric", minute: "2-digit" });
  say("f-ranking", "The most coins won in one battle this week. ", strong(plural(r.week.players, "player")),
    ` ranked so far. A new week starts ${ends} your time.`);
  let place = 0;
  table($("t-ranking"), ["", "Player", "Level", "Coins"], r.week.top.map(([name, level, coins], i, all) => {
    if (!i || all[i - 1][2] !== coins) place = i + 1; // (a tie shares its place)
    return [String(place), who(name), level ? num.format(level) : "", num.format(coins)];
  }));
  say("last-week", ...(r.last.top.length ? ["Last week: "] : []),
    ...r.last.top.flatMap(([name, , coins], i) => [i ? ", " : "", who(name), ` (${num.format(coins)})`]));
}

const ENDS = [["won", "teal", "Won the battle"], ["course", "brick", "The course: a fall, its enemies, the clock"],
  ["bot", "blue", "An enemy a bot sent"], ["player", "gold", "An enemy another player sent"], ["left", "gray", "Left early"]];
function drawEnds({ ends, total }) {
  const all = Math.max(1, ENDS.reduce((n, [k]) => n + ends[k], 0));
  const share = (n) => (n && n / all < 0.01 ? "under 1%" : pct.format(n / all));
  say("f-ends", "Players win ", strong(share(ends.won)), " of their battles. One lasts ", strong(`${(total.seconds / all / 60).toFixed(1)} minutes`),
    ` on average, and they add up to ${plural(Math.round(total.seconds / 3600), "hour")} of play.`);
  $("c-ends").replaceChildren(...ENDS.filter(([k]) => ends[k]).map(([k, color]) => {
    const b = el("b", { class: "k-" + color });
    b.style.flex = String(ends[k]);
    return b;
  }));
  table($("t-ends"), null, ENDS.map(([k, color, name]) =>
    [el("td", {}, el("b", { class: "k-" + color }), name), num.format(ends[k]), share(ends[k])]));
}

function drawCourses({ courses }) {
  const all = Math.max(1, courses.reduce((a, b) => a + b, 0)), max = Math.max(1, ...courses), four = [0, 1, 2, 3];
  const name = (i) => `${(i >> 2) + 1}-${(i & 3) + 1}`;
  say("f-courses", strong(name(courses.indexOf(Math.max(...courses)))), " opens ", strong(pct.format(Math.max(...courses) / all)),
    " of battles. A player alone with bots mostly starts on the course they picked.");
  table($("t-courses"), ["World", "1", "2", "3", "4"], Array.from({ length: 8 }, (_, w) =>
    [el("th", { scope: "row" }, String(w + 1)), ...four.map((l) => {
      const n = courses[w * 4 + l], td = el("td", { title: `${name(w * 4 + l)}: ${plural(n, "battle")}` }, num.format(n));
      const k = Math.sqrt(n / max); // (1-1 is far ahead: by the count itself the others would all look alike)
      td.style.background = `color-mix(in oklab, #00a888 ${Math.round(k * 100)}%, #131a3d)`;
      if (k > 0.8) td.style.color = "#04120f";
      return td;
    })]));
}

const ENEMIES = [["Goomba", 3], ["Koopa Troopa", 4, 5, 6], ["Koopa Paratroopa", 7, 8, 9, 10], ["Spiny", 11], ["Piranha Plant", 12],
  ["Buzzy Beetle", 13], ["Bullet Bill", 14], ["Blooper", 15], ["Lakitu", 16], ["Hammer Bro", 17], ["Podoboo", 18],
  ["Cheep Cheep", 19, 20, 21, 22, 23], ["Bowser", 24, 25, 26]]; // (the game's enemy kinds: server/habits.c)
function drawEnemies({ enemies: { runs, kinds } }) {
  const list = ENEMIES.map(([name, ...k]) => [name, k.reduce((n, i) => n + kinds[i], 0)]).sort((a, b) => b[1] - a[1]);
  const all = Math.max(1, list.reduce((n, x) => n + x[1], 0)), max = Math.max(1, list[0][1]);
  say("f-enemies", "Every enemy a player defeats can land in someone else's course. In the newest ", strong(plural(runs, "recorded run")),
    ", here and against bots at home, ", strong(pct.format(list[0][1] / all)), ` of them were ${list[0][0]}s.`);
  $("c-enemies").replaceChildren(...list.map(([name, n]) => {
    const bar = el("b");
    bar.style.width = `${(n / max) * 100}%`;
    return el("li", {}, name, el("div", {}, bar, el("span", {}, num.format(n))));
  }));
}

// ---------------------------------------------------------------- fetching and drawing
let data, width, asked = 0;
function draw() {
  const s = data.stats;
  for (const k of ["battles", "players", "kos", "coins"]) say("n-" + k, num.format(s.total[k]));
  drawNow(data);
  $("main").classList.remove("waiting"); // (shown first: the charts measure their width)
  width = $("main").clientWidth;
  if (s.days.length) drawDays(s), drawHours(s), drawEnds(s), drawCourses(s);
  drawRanking(s), drawEnemies(s);
}
function failed() {
  if (data) return; // (the numbers already shown stay; the next minute tries again)
  $("state").className = "state down";
  say("state-text", "No answer");
  say("now-line", "The stats can't be loaded");
  say("now-sub", "This page tries again every minute. The game may still be online: start a battle to find out.");
}
async function load() {
  asked = Date.now();
  try {
    const r = await fetch("/api/stats");
    const d = r.ok ? await r.json() : null;
    if (!d?.stats) return failed();
    data = d;
    if (tip.hidden) draw(); // (not while a column is being read: the next minute)
  } catch {
    failed();
  }
}
$("main").classList.add("waiting");
load();
// once a minute while someone looks, and at once when they come back
const again = () => { if (!document.hidden && Date.now() - asked >= 60_000) load(); };
setInterval(again, 5_000);
document.addEventListener("visibilitychange", again);
new ResizeObserver(() => {
  const w = $("main").clientWidth;
  if (data && w !== width) draw();
  width = w;
}).observe($("main"));
