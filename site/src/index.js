// The bros35 server's stats page: the page itself is public/; this answers its /api/stats with the server's own
// GET /stats (server/stats.c). One object (Stats) asks the server, at most every 30 seconds however many people
// look, and keeps the last answer for when the server can't be reached. It also sends /donate, the game's donation
// buttons, on to the payment page.
import { DurableObject } from "cloudflare:workers";
import { message, send } from "./discord.js";

const EVERY = 30_000; // ms between two questions to the server
const WAIT = 5_000; // ms it has to answer
const LARGEST = 100_000; // bytes of an answer

// Foul words in players' names are starred out, by the rules of gminustwo's comment filter
// (https://github.com/gminustwo/.github/tree/main/comment-filter).
const FOUL = new RegExp(
  "(?<![\\p{L}\\p{N}_])(?:" +
    [
      "n[i1!]+gg+(?:er|a|uh)s?|fagg+[oi]ts?|gooks?|trann(?:y|ies)|wetbacks?",
      "\\w*fu+c+k+\\w*|ph+u+ck+\\w*|fuk(?:ing?|er)s?",
      "(?:bull|horse|dip|ape|bat|dog)?sh[i1!]+t+(?:e|s|y|ty|tier|tiest|ting|ted|heads?|shows?|holes?|loads?|storms?)?",
      "b[i1!]+tch(?:es|y|ing|ed|in)?|cunts?|(?:ass|arse)[- ]?holes?|(?:dumb|jack)ass(?:es)?|dick(?:head|wad|face)s?|cocksuck\\w*",
      "puss(?:y|ies)|twats?|wank(?:ers?|ing)?|whores?|slut(?:s|ty)?|bastards?|retarded|fags?",
      "putas?|mierdas?|pendej[oa]s?|gilipollas|joder|coño|cabr[oó]n(?:es)?|caralho|porra|merdas?|foda-se",
      "merdes?|putain|connards?|connasses?|encul[ée]s?|salopes?|cazzo|vaffanculo|stronz[oi]|kurwa",
      "schei(?:ß|ss)e?\\w*|arschl(?:och|öcher)|fotzen?|hurens(?:ohn|öhne)|wichser|бля(?:дь|ть)?|сука|хуй\\p{L}*|пизд\\p{L}*",
    ].join("|") +
    ")(?![\\p{L}\\p{N}_])",
  "giu",
);
export const cleanName = (name) =>
  String(name).replace(FOUL, (w) => [...w][0] + "*".repeat([...w].length - 1)).trim().slice(0, 40) || "Player";

async function ask(origin) {
  const r = await fetch(`${origin}/stats`, { signal: AbortSignal.timeout(WAIT) });
  if (!r.ok || Number(r.headers.get("Content-Length")) > LARGEST) throw new Error(`the server answered ${r.status}`);
  const s = await r.json();
  if (s?.v !== 1) throw new Error("not the stats this page knows");
  for (const week of [s.ranking.week, s.ranking.last]) for (const row of week.top) row[0] = cleanName(row[0]);
  return s;
}

export class Stats extends DurableObject {
  #last; // { at: when it was fetched, stats }
  #tried = 0;
  #ok = false;
  #asking = null;

  async #refresh() {
    this.#tried = Date.now();
    try {
      const stats = await ask(this.env.ORIGIN).catch(() => ask(this.env.ORIGIN)); // (one lost answer isn't a server down)
      this.#last = { at: Date.now(), stats };
      this.#ok = true;
      await this.ctx.storage.put("last", this.#last);
    } catch (e) {
      this.#ok = false;
      console.warn(`the server didn't answer: ${e.message}`);
    }
  }

  async read() {
    if (Date.now() - this.#tried >= EVERY) this.#asking ??= this.#refresh().finally(() => (this.#asking = null));
    if (this.#asking) await this.#asking;
    this.#last ??= (await this.ctx.storage.get("last")) ?? null;
    return { up: this.#ok, at: this.#last?.at ?? null, stats: this.#last?.stats ?? null };
  }

  // the stats' message on Discord (discord.js), brought up to date
  async discord() {
    const data = await this.read();
    if (!data.stats) return;
    const id = await this.ctx.storage.get("discord");
    const now = await send(this.env.DISCORD_WEBHOOK, id, message(data));
    if (now !== id) await this.ctx.storage.put("discord", now);
  }
}

// /donate/<dollars> and /donate (the donor picks the amount), from the game's start screen and menu: on to the payment
// page named in wrangler.jsonc. Nothing about the visitor is kept. null: another address.
export function donate(path, env) {
  const m = /^\/donate(?:\/([1-9]\d{0,2}))?\/?$/.exec(path);
  if (!m) return null;
  const to = m[1] && env.DONATE_AMOUNT
    ? env.DONATE_AMOUNT.replace("{dollars}", m[1]).replace("{cents}", `${m[1]}00`)
    : env.DONATE;
  return new Response(null, { status: 302, headers: { Location: to, "Cache-Control": "no-store", "Referrer-Policy": "no-referrer" } });
}

export default {
  async fetch(request, env) {
    const path = new URL(request.url).pathname;
    const payment = donate(path, env);
    if (payment) return payment;
    if (path !== "/api/stats") return new Response("Not found", { status: 404 });
    if (request.method !== "GET") return new Response("Only GET", { status: 405, headers: { Allow: "GET" } });
    const { success } = await env.LOOK.limit({ key: request.headers.get("CF-Connecting-IP") ?? "local" });
    if (!success) return new Response("Too many requests", { status: 429, headers: { "Retry-After": "60" } });
    return Response.json(await env.STATS.getByName("stats").read(), {
      headers: { "Cache-Control": "public, max-age=20", "X-Content-Type-Options": "nosniff" },
    });
  },
  async scheduled(event, env) { // (wrangler.jsonc, "triggers")
    if (env.DISCORD_WEBHOOK) await env.STATS.getByName("stats").discord();
  },
};
