// The stats as one message in a Discord channel, edited in place (index.js: every 5 minutes, and only with the secret
// DISCORD_WEBHOOK set). What it says is made here from what /api/stats answers (the fields: server/stats.c stats_json).
const PAGE = "https://bros35.gminustwo.workers.dev/";
const num = new Intl.NumberFormat("en-US");
const plural = (n, one) => `${num.format(n)} ${n === 1 ? one : one + "s"}`;

function live({ up, at, stats: s }) {
  if (!up) return `🔴 **No answer from the server**\nThe numbers below are from <t:${Math.floor(at / 1000)}:R>.`;
  const { waiting, playing, battles } = s.live, here = waiting + playing;
  if (!here) return "🟢 **Nobody's on at the moment**\nStart a battle and 34 bots fill in.";
  const parts = [];
  if (playing) parts.push(`${num.format(playing)} in ${plural(battles, "battle")}`);
  if (waiting) parts.push(`${num.format(waiting)} waiting for a battle to start: join now to play together`);
  return `🟢 **${plural(here, "player")} on the server now**\n${parts.join(", ")}.`;
}

// the four UTC hours in a row with the most players, as times Discord shows in each reader's own time zone
function busiest(s) {
  const n = (h) => [0, 1, 2, 3].reduce((sum, k) => sum + s.hours.players[(h + k) % 24], 0);
  let best = 0;
  for (let h = 1; h < 24; h++) if (n(h) > n(best)) best = h;
  const from = Math.floor(s.now / 86400) * 86400 + best * 3600;
  return `<t:${from}:t> to <t:${from + 4 * 3600}:t> your time`;
}

// (in a code block, so nothing in a player's name is a link, a mention or bold)
function ranking(top) {
  if (!top.length) return "Nobody yet this week.";
  const rows = top.slice(0, 5).map(([name, , coins], i) =>
    `${i + 1}  ${name.replace(/`/g, "'").slice(0, 18).padEnd(18)} ${num.format(coins).padStart(7)}`);
  return "```\n" + rows.join("\n") + "\n```";
}

// Battles a day for the last two weeks, drawn by quickchart.io from its address: it gets days and counts, no names
function chart(s) {
  const by = new Map(s.days.map((d) => [d[0], d])), days = []; // (a day without a battle isn't sent)
  const last = Date.parse(s.days.at(-1)[0]), first = Math.max(Date.parse(s.days[0][0]), last - 13 * 864e5);
  for (let t = first; t <= last; t += 864e5) days.push(by.get(new Date(t).toISOString().slice(0, 10)) ?? [new Date(t).toISOString().slice(0, 10), 0, 0]);
  const axis = (more) => ({ stacked: true, ticks: { color: "#c3cbe8" }, ...more });
  const config = {
    type: "bar",
    data: {
      labels: days.map(([d]) => new Date(d + "T00:00Z").toLocaleDateString("en-US", { timeZone: "UTC", month: "short", day: "numeric" })),
      datasets: [
        { label: "With other players", backgroundColor: "#d4900c", data: days.map((d) => d[2]) },
        { label: "One player and bots", backgroundColor: "#338ef0", data: days.map((d) => d[1] - d[2]) },
      ],
    },
    options: {
      plugins: { title: { display: true, text: "Battles per day (UTC)", color: "#fff" }, legend: { labels: { color: "#c3cbe8" } } },
      scales: { x: axis({ grid: { display: false } }), y: axis({ grid: { color: "#26305a" } }) },
    },
  };
  return "https://quickchart.io/chart?" + new URLSearchParams({ v: "4", w: "600", h: "300", bkg: "#080e26", c: JSON.stringify(config) });
}

export function message(data) {
  const s = data.stats, t = s.total;
  const field = (name, value, inline = true) => ({ name, value, inline });
  const embed = {
    title: "bros35 server stats",
    url: PAGE,
    color: data.up ? 0x5c94fc : 0xd03030,
    description: live(data),
    fields: [
      field("Battles", num.format(t.battles)),
      field("Players", num.format(t.players)),
      field("Knockouts", num.format(t.kos)),
      ...(t.battles ? [field("Best time to find others", busiest(s), false)] : []),
      field("Coin Ranking this week", `${ranking(s.ranking.week.top)}New week <t:${s.ranking.ends}:R>`, false),
    ],
    footer: { text: "Updated" },
    timestamp: new Date(data.at).toISOString(),
  };
  if (s.days.length) embed.image = { url: chart(s) };
  return { embeds: [embed], allowed_mentions: { parse: [] } };
}

// Edits message `id`, or posts a new one when there's none (or it was deleted): the id of the message it's in
export async function send(webhook, id, body) {
  const call = (method, path, wait) => {
    const u = new URL(webhook);
    u.pathname += path;
    if (wait) u.searchParams.set("wait", "true"); // (the answer is then the message, with its id)
    return fetch(u, { method, headers: { "Content-Type": "application/json" }, body: JSON.stringify(body), signal: AbortSignal.timeout(10_000) });
  };
  if (id) {
    const r = await call("PATCH", `/messages/${id}`);
    if (r.ok) return id;
    if (r.status !== 404) throw new Error(`Discord answered ${r.status}`);
  }
  const r = await call("POST", "", true);
  if (!r.ok) throw new Error(`Discord answered ${r.status}`);
  return (await r.json()).id;
}
