# bros35-server: our own online server

`bros35-server` is a dedicated server for 35-Player Battle. Players' games log in to it, it matches them together,
and their match runs through its relay. Bots fill every place nobody took, so a match always has 35 players, and
every bot replays one of the players' recorded runs, so their tiles move. It needs no account and no game
files. It's a small C program (`server/`) with no libraries besides the system's, for Windows and Linux.

The game's own bot matches (Settings > Gameplay > Online > bros35 server left blank) run the same server code inside
the game, on this computer only: one copy of the server, so a match against bots plays the same at home and online.

## Running it

```
make server                          # build/server/bros35-server(.exe)
build/server/bros35-server           # listens on TCP 42400 (game server) and 42401 (relay)
```

On Google Cloud, in a Docker container: `server/cloud/DEPLOY.md`.

| Option | Default | |
|---|---|---|
| `--port N` | 42400 | the game server's port; the relay uses N + 1 |
| `--bind ADDRESS` | all | listen on one IPv4 address only (`127.0.0.1`: this computer only) |
| `--lobby-wait S` | 20 | seconds a lobby waits for more players before bots fill it |
| `--max-players N` | 34 | real players in one match (1 to 34; the 35th place is the server's own) |
| `--ghosts DIR` | `ghosts/` next to the program | where the players' recorded runs and their habits (`habits.txt`) are kept |
| `--no-ghosts` | | no recorded runs: the bots wait at the start of their courses |
| `--own-course P` | 80 | how often a player alone with bots starts on the course they picked, in percent (when the bots have runs of it; else the server picks) |
| `--new-orders P` | 25 | while the bots' runs of a course go on with only a few orders of courses: how often a match on it tries a new one, in percent |
| `--no-log-files` | | log to the console only, not `logs/` (under systemd, the journal keeps it) |
| `--selftest` | | checks the built-in cryptography against published test vectors |

Tests only: `--bots-fast` (every bot is out within half a minute), `--bots-idle` (bots only stand in),
`--ghosts-always` (every match replays recorded runs - the default now, when there are any), `--seed N` (the same dice),
`--course0 N` (the match's first course, world × 4 + stage − 5).

On a Linux machine without the rest of the build:
`cc -O2 -std=gnu11 -DNEXWIRE_CODEC_ONLY server/*.c runtime/net/nexwire.c -lpthread -lm -o bros35-server` (about 20 s
on a Raspberry Pi 4).

For players outside your network, open (port-forward) **TCP 42400 and 42401** to the server. To check from outside:
`python3 server/probe.py <address> [port]` does the game's first handshake and says whether the server answered.

Logs: `logs/` next to the program. Each run writes one file, the newest 10 are kept, and a new file starts past
64 MB. Recorded runs: one file per player per match, about 8 KB a minute of play, the newest 300 kept. Habits: one
line per run in `habits.txt` (about 100 bytes), the newest 2000 kept; a server with runs but no `habits.txt` yet makes
it from its runs at the start.

Besides the game's connections, the game server's port answers seven plain HTTP requests, each then closed:
`GET /status` (how many players wait for a match: a game on Bot matches: Auto asks it before each battle, and plays
bots on its own computer only when it gets no answer), `GET /runs` (recorded runs for games' own bot
matches: of each course the longest of up to 3 orders, its 3 longest and its newest, 6 at most, at most 3 MB, made again at most every 5 minutes),
`GET /habits` (the habits lines), `GET /stats` (the server's numbers: the stats page, below), `POST /runs` (a run a game recorded in a bot match on its own computer, kept
like the runs played here), `POST /ranking/<method>` (a game's Coin Ranking call, from its bot matches: below) and
`POST /player` (whose an older player id is: below). They hold only button presses and numbers: no names, no accounts, no addresses
- except that `GET /stats` and the Coin Ranking calls carry the ranking's names.

### The stats page

https://bros35.gminustwo.workers.dev shows the public server's numbers: who's on right now, battles and players a day,
the hours people play, where battles start, how they end, the enemies sent and the week's Coin Ranking.

- **The server counts** (`server/stats.c`; the program only, not a game's own server): at each "GO!" the battle, its
  first course and its real players, then each knockout by a player's enemy, how each player's battle ended and how
  long it lasted, the coins from its report, and the most players here at once. Kept in `stats.txt` next to the runs,
  saved at most once a minute. Days and hours are UTC. A player is a game's id (below), so a game without one counts
  in battles but not in players. `stats.txt` holds account numbers (to know a player again); `GET /stats` doesn't:
  only counts, and the names, levels and scores of the ranking's top ten and last week's top three.
- **The page** (`site/`) is a Cloudflare Worker: `public/` is the page, `src/index.js` answers its `/api/stats` from
  `GET /stats`. One Durable Object asks the server, at most every 30 seconds however many people look, and keeps the
  last answer for when the server can't be reached. Foul words in names are starred out there. It keeps nothing about
  visitors.
- **Changing it:** in `site/`, `npx wrangler@4 dev --var ORIGIN:http://127.0.0.1:42400` shows it against a server on
  this computer; `npx wrangler@4 deploy` publishes it. Another server's page: its address as `ORIGIN` in
  `wrangler.jsonc` (a name, not a bare IP address: a Worker can't fetch from one) and a `name` of its own.
- **On Discord:** with the secret `DISCORD_WEBHOOK` set (a channel's webhook address, from the channel's settings >
  Integrations; `npx wrangler@4 secret put DISCORD_WEBHOOK` in `site/`), the Worker keeps one message in that channel
  up to date, every 5 minutes (`src/discord.js`): who's on, the totals, the best hours, the ranking's top five and a
  chart of the last two weeks, drawn by quickchart.io from the days and counts in its address (no names). It posts a
  new message when that one was deleted. Without the secret it does nothing. The address is a key to post in the
  channel: it's never in the repo.

### Supporting the server

**SUPPORT THE SERVER** on the game's start screen, **Support the server** in its menu's corner and the same heading in
Settings > Gameplay (`donate_popup` and `donate_rows`, `runtime/ui/menu.mm`) have a button each for $1, $5, $20, $50 and
$100, and one for another amount; the same buttons are at the top of the stats page (`site/public/index.html`). They open
`https://bros35.gminustwo.workers.dev/donate/<dollars>` or `/donate` in the browser; the stats page's Worker sends
those on to the payment page set in `site/wrangler.jsonc`, so changing it takes an `npx wrangler@4 deploy`, not a new
release of the game:

- `DONATE`: the page where the donor picks the amount.
- `DONATE_AMOUNT`: a page that opens at the amount, with `{dollars}` or `{cents}` in its address. Empty, every button opens
  `DONATE`.

Both are one Stripe payment link on which customers choose what to pay, `DONATE_AMOUNT` with `?prefilled_amount={cents}`
after it: the link's smallest amount has to be $1 or less and its largest $100 or more, or Stripe leaves the amount out.

The game and the Worker keep no record of who pressed what; the game's log only says that the page was opened.

### On Linux as a service

`server/linux/install.sh` sets it up as a systemd service (tested on a Raspberry Pi 4 with 64-bit Ubuntu): copy
`server/` and `runtime/net/nexwire.c/.h`, build with the `cc` line above, then

```
sudo sh server/linux/install.sh ./bros35-server 192.168.1.0/24   # the network let in (ufw); "any": everyone
```

It runs as its own `bros35` user, sandboxed (`server/linux/bros35-server.service`), from `/opt/bros35-server`, with
its recorded runs in `/var/lib/bros35-server` and its log in the journal (`journalctl -u bros35-server -f`). The user
who ran the script may replace the program and restart the service without a password:

```
cp bros35-server /opt/bros35-server/bros35-server.new && mv -f /opt/bros35-server/bros35-server.new /opt/bros35-server/bros35-server
sudo systemctl restart bros35-server
```

More options go in `/opt/bros35-server/options` (that user's file too), read at every start:
`BROS35_OPTIONS=--lobby-wait 60 --max-players 20`, then restart the service.

To remove it: `sudo systemctl disable --now bros35-server`, then delete `/etc/systemd/system/bros35-server.service`,
`/etc/sudoers.d/bros35-server`, `/opt/bros35-server` and `/var/lib/bros35-server`, `sudo userdel bros35`, and the ufw
rule (`sudo ufw status numbered`, `sudo ufw delete <number>`).

### Traffic

Measured (2026-11-21, two players and 33 bots, 12 of them replaying runs; each connection's totals are in the log
when it closes): per player, the relay sent 28 KB in 850 messages and took 3 KB over the 100 s from joining to
leaving, about 2 kbit/s on average. The game server (login, matchmaking) carried about 6 KB in and 9 KB out per
session. The server used 0.14 s of CPU on this PC for the whole match, with a 6 MB working set.

Estimated, not measured: a match of 35 real players is the most a match can send. Each player sends about 3 messages
a second while playing (its input twice a second, its events), and the relay copies each to the other 34: about
3,600 messages a second, 1 Mbit/s of messages, up to 2.5 Mbit/s with the TCP/IP headers. A match with a few
players and bots costs about 10 to 20 kbit/s per player.

## Playing on it

In bros35: **F1 → Gameplay → Online → bros35 server** = the server's address (`host` or `host:port`). Then start a
35-Player Battle. Everything online goes to that server, in plain text (no TLS). It starts out as the default
server (`ONLINE_SERVER_DEFAULT`, runtime/settings.h); **Reset server** below the field puts it back. Blank: the
game's own bot matches, on this computer.

## How it works

The game speaks the protocols it spoke to Nintendo's servers: NEX (WebSocket → PRUDP Lite → RMC) for login and
matchmaking, then eagle (WebSocket, bit-packed packets) for the match. The server answers both.

- **One core** (`server/server.h`): the same files build the program (`server/main.c`: its options) and go into the
  game, where `runtime/net/localnex.c` starts the core on 127.0.0.1 the first time a bot match needs it: one player a
  match, no wait, the player's runs kept in the game's `ghosts/` folder, the log lines in the game's log.
  `runtime/net/bots.c` is the game's side of any server's match (below).
- **Login** (`server/nex.c`): every login is a new account (a fresh PID; inside the game, the player's own). Over
  PRUDP Lite the matchmaking connection carries no ticket and its WebSocket upgrade names nobody. The server pairs
  it with the oldest unclaimed login from the same address (a game opens it about 0.1 s after logging in).
- **Lobby** (`server/lobby.c`): the first player to ask opens a lobby; it takes everyone who asks until it's full or
  `--lobby-wait` runs out. **Each game is told it owns the lobby**, because that's the flow where a game drives its
  own way to the match: it hears each joining player (notification 3001), closes the lobby at 35, starts the round
  and goes to the relay. Being told someone else owns the lobby leaves a game stuck in "Matching…". The relay
  address goes out about 1 s after the matchmaking answer; a game drops it before then. A bros35 game says in its
  login how long its player waits for others (`bros35-match;wait=<seconds>`: the lobby closes when the first of its
  players' waits runs out) and, on Bot matches: Players only, `;players=1`: that lobby gets **no bots**. It waits for a
  second player however long it takes (the game stays on "Matching…", where the player can cancel), and at "GO!" the
  places nobody took are knocked out, so the battle is between the real players alone.
- **Match** (`server/match.c`): each game raises relay counter 0 as it arrives and takes the value as its player id.
  The counter starts at 35 − players, so real players get the last ids and bots get the rest. **The server is player
  0, the match's host**: it sends the bots' JoinMatch, AcceptMatch for each real player, AddPlayer for all 35 and
  StartMatch. No player's game has to host. Each player's messages go to the players it names (1025 everyone, 1024
  everyone else, or single nodes). If a player leaves mid-match, the others get a Dead on its behalf.
- **Bots** (`server/bots.c`): every bot replays a recorded run when the server has any (below). A player's enemies
  that reach a bot can knock it out (credited to that player): they go into a replaying bot's course with its next
  input (PopEnemy, as a player's game would put them in its own course), and they make its knockout likelier soon
  after. Once every real player is out, the rest goes faster down to one bot. A bot without a run sends no input and
  plays by a real player's habits (below). Its other messages still apply because of the game's remote-player
  waiting override (`runtime/net/bots.c` `rt_remote_waiting`), which skips a player whose input arrived in the last
  1.5 s, so real players' messages stay in step with their input.
- **Recorded runs** (`server/ghosts.c`): the game plays another player back from that player's input and messages
  alone, frame for frame. So the server records every real player's run (the match's courses, then the player's
  messages from "GO!", and first, at 0 ms, the ones it sent before "GO!"). Those matter: a player who bought a start
  item (a Super Mushroom for 20 coins, a Fire Flower for 50) says so in an Item message about a second before its
  first input, and a game shows another player starting big only from that message (not from the item in its
  JoinMatch). Runs recorded before 2026-11-30 (`# bros35 ghost 1`) don't have it: replayed, such a player's Super or
  Fire Mario was a small Mario, who died at the first hit the player had taken (or the first enemy a fireball had
  got, or the first brick a big Mario had broken) - in every bot replaying that run at once, often within seconds of
  the start. Runs with their start say `# bros35 ghost 2`. Since 2026-11-28 **every match replays runs whenever there are any**, on every bot (before,
  only 25% + 10% per course with runs of matches did, at most 80%, and only up to three bots per run: the other tiles
  stood still, so players saw the bots move in one match and not in the next). The match starts on a course at random:
  any course with a run that lasts (30 s or more), each as likely - so every bot has a run to replay (none: any
  course with runs). The courses after it are those of some of its runs, so that those hold all the way: one of the
  orders with a run of 75 s or more, likelier the longer that run, and not the last match's again. Until 2027-01-01 they
  were always the longest run's, so a player who kept the same pick met the same courses every time (discussion #14) -
  and as those matches were recorded on that order too, nearly all runs of a course had come to go the same way (50 of
  1-1's 53 on the cloud server). So while a course has fewer than 4 such orders, 1 match in 4 on it takes a new one
  (`--new-orders`): up to 20 bots replay runs, which hold for the first course, and the others play without one. Its
  player's run is then the first on that order. The longest run of each order is kept past the newest 300 (up to 6
  orders a course) and goes out first in `GET /runs`.
  **A player alone with bots mostly starts on the course they picked** (since 2026-12-06): in 80% of those matches
  (`--own-course`) the server asks for that course as player 0 when it's one of those courses (with no runs at all,
  always). A match starts on player 0's pick, and player 0 is the server's, so before this a match never started on
  the player's own. Matches of several real players still start on a course the server picks.
  Up to 12 of its runs each play once as they were (first those on the match's courses, the 8 longest, then others), and
  the other bots replay copies of the ones on the match's courses that last (30 s or more, and 40% of the longest), likelier the longer. A copy is the same run frame for
  frame, started 0.25 - 4 s later in time: a game plays another player's course only as that player's input comes in,
  so the course waits for it. (Until 2026-11-29 a copy started with 15 - 240 idle frames instead: its Mario stood while
  the course's enemies came on, his recorded jumps then missed them, and nearly every copy died in its tile within
  seconds of the start - most of a match out at once.) Each copy goes out somewhere along its run (after 25 s and a
  third of it), so the match thins out over its length; a run that ends with its bot still in has it go out a moment
  later rather than stand still. A run's last input
  is sent as a full 30 frames (idle past its end): a game takes a player's knockout only once its playback is past
  that frame, and a run ends right on it - a bot whose replay hadn't died there stood frozen in the games while the
  server had it out (issue #2). A run past its first course, or one a player's enemy reached, can die somewhere the
  recording didn't: only the games see that, in the bot's tile. A
  run's target changes happen where the player's did, with the same targeting mode (0 random, 1 attackers - the
  players and bots that target it, 2 to 4 others: whom is chosen again in this match).
- **Runs that break:** a course's random parts (7-3's flying Cheep Cheeps, 4-1's Lakitu, 2-1, 2-2) go by the dice of
  the game that replays a run, not as they went for its player. They go the same way in every game and match, so
  every bot replaying that run - as it was or a copy - dies in its tile at the same frame (seen on 7-3: frames 312 and
  465, two matches in a row). The server learns that frame from the games' tile-death reports (only from a bot no
  player's enemy reached) and keeps it in `breaks.txt` beside the runs: the run then counts only that long - for the
  match's course, which runs it uses and which it copies (copies go out before it) - and a run that breaks within
  10 s isn't replayed again (nor sent in `GET /runs`). Two kinds (`<run> <own> <other> <seen>`): seen with the run on
  its own courses (or within 10 s: no course is over that soon) counts everywhere; seen with a match's other courses
  counts only there, since past its first course such a run goes another way. A run seen alive 7 s past its frame is
  taken off the list.
- **Runs whose start isn't known** (recorded before 2026-11-30, see above) count only as far as a replay was seen to
  hold: a bot replaying it went that far with no player's enemy in its course, a player's game watching, and its
  Mario didn't die in its tile (`<seen>`, in frames, minus the last 5 s: a tile-death report can still be on its
  way). Until one has been seen to hold 30 s it plays only as it was, on one bot, never in copies - if it had a start
  item, that costs one bot instead of most of a match - and copies of it go out before where it was seen to hold.
- **Habits** (`server/habits.c`): every real player's run, however short, leaves a line in `habits.txt`: how long it
  lasted, its enemies sent (by kind), its first, its target changes (by mode), the enemies it received, its items,
  how it went out. A bot without a run plays by one real player's line, picked at random: enemies as often as that
  player sent them, its first when that player's was, new targets as often. The enemies any bot sends are of the
  kinds players send. With fewer than 5 runs of 20 s or more known, bros35's own guesses stand in.
- **The game's own bot matches** also read the runs and habits a bros35 server keeps: `runtime/net/localnex.c`
  fetches `GET /runs` and `GET /habits` from the bros35 server set (as a match against bots starts, at most every 6
  hours, a failed try again after 30 minutes) into the game's `ghosts/server/` folder, replaced as a whole. So the
  bots of a game that never played online move like the players there from the first match on.
- **And they send theirs back** (`POST /runs`, `server/ghosts.c` `ghosts_upload`): each run the player makes in a bot
  match on their computer goes to the bros35 server set as it's kept, and any not sent yet (no connection then) as the
  next bot match starts; the game lists what it sent in `ghosts/sent.txt`. Always on, with the server field set: most
  battles are played against bots at home, so that's where most of the players' play is. The server checks a run line
  by line before keeping it: its course list (35 courses), then only match messages a player's game sends (RPC 31-40,
  hex, 32 bytes at most, in time order, within 15 minutes), 10 s to 15 minutes of input, 256 KB at most. It writes
  the file again from those lines alone, named by when it came and a hash of it (the same run sent twice is kept
  once: "already here"), adds its habits line, and answers 200, 400 with the reason, or 429. At most 12 runs an hour
  from one address and 240 an hour in all. A run's messages are what any player's game could send in a match
  anyway, and the server sets each replayed message's sender, targets and killer itself.
- **Spectating** (`runtime/net/bots.c`, `server/ghosts.c` `ghosts_watched`): after a knockout the game watches a
  player picked at random and moves on only once that player is out. With bots, most courses stand still. So the
  game prefers a course that moves, leaves one that stands still for another that moves, and moves on 1.5 s after
  the watched player is out. When it watches a bot that never had a run (each game names the player it watches,
  ChangeWatch), the server starts one of the match's recorded runs on it, and it knocks out a watched bot whose run
  is over. While a knocked-out player watches, the bots go out at half a match's pace instead of the fast finish.
- **The game's own message** (`runtime/net/bots.c`, `runtime/services/ssl.c` `relay_extra`): a game that sees a bot's
  Mario die in its tile without its Dead tells the server, with a WebSocket frame of its own written into its relay
  connection between two of the game's frames: eagle RPC 100 to node 0 (the server), with the bot's player id. The
  server then knocks that bot out, credited to a player whose enemies reached it lately. Only to a bros35 server
  (plain connections).
- **Accounts** (`server/nex.c` `login_id`, `server/util.c` `pid_of_id`): a game's login token carries
  `;id=<32 hex digits>`, a random secret its game makes once (`bros35-player.id` next to `bros35.ini`,
  `runtime/net/online.c`). The player's account number is `0xB2` and 32 bits of the id's SHA-1: the same every
  session and on every bros35 server, without giving the id away. A login without one gets a new number, as before.
  Each computer has its own id: the file names the computer each id was made on (a stamp: 8 bytes of the SHA-1 of
  the system's own name for the computer - Windows' MachineGuid, macOS's host UUID, Linux's machine-id - with the
  id), and a computer it doesn't name makes an id of its own and adds its line. Before 2026-12-17 a copied game
  folder took its id to other computers, which then played as one player: in a lobby twice, the relay turning one
  away, one Coin Ranking place (seen on the cloud server: one id from 14 addresses). A game whose id names no
  computer asks the server set once, in the background at its start: `POST /player?id=<id>&computer=<stamp>`. The
  first computer to ask keeps the id (`ranking.c` `ranking_claim`: an `o` line in `ranking.txt`) and is answered
  `yours`; any other gets `another` and makes its own.
- **Coin Ranking** (`server/ranking.c`: NEX Ranking2, protocol 122, the "Eagle" variant - methods 1-11): the game
  starts each round with event 100 (StartRound: report summary mode 1, event 100 - given back as asked by
  GetStartRoundParam), and its match report (EndRound / EndRoundWithPartialReport) gives each player's place (u8)
  and the coins that player earned in the battle (u32: collected, plus the place's bonus - what goes into its coins).
  The server takes the reporting player's own entry as its score in category 100 (`nex.c` `round_report`) and keeps
  its best per week; the game never calls PutScore itself (seen 2026-11-28). Weeks are the game's: season N runs
  from Monday 2020-07-13 00:00 UTC + N weeks (season 320 showed as the week from Monday 2026-08-31). The screen asks
  for the category's settings (weekly, Change Week goes 3 back), the player's name card (PutCommonData: the name and
  4 bytes, its level), the top 100, the player's own place (GetEstimateMyScoreRank) and, for the Results Graph,
  its place in each of the last 10 weeks - so 10 weeks are kept, in `ranking.txt` next to the runs. Scores over
  99999 are refused, and at most 40 an hour count from one player. Only accounts made from a game's id are ranked
(0xB2...): a game without one (bros35 from before 2026-11-28) is someone new each time it goes online, so its scores
and name card aren't kept - it still sees the ranking.
- **The game's own bot matches and Coin Ranking**: `runtime/net/localnex.c` hands every ranking call, and the score
  from its match report, to the bros35 server set (`POST /ranking/<method>?id=<the player's id>`: the body is the
  call's, the answer the server's - 200 with the reply, 400 with the NEX error). So one ranking holds everyone's
  battles, wherever they play. Without a server set, or while it can't be reached, the game's own server answers
  from its own `ranking.txt`. At most 120 such calls a minute from one address.

## Limits for the internet

- Connections: at most 1024 at once and 24 from one address (a game keeps three).
- Logins: at most 20 a minute from one address.
- Messages: the game server takes 100 a second per connection (bursts of 400, packets up to 64 KB), the relay 120 a
  second (bursts of 600, up to 4 KB). Past that, messages are dropped, and a flood ends the connection. A WebSocket
  upgrade has 15 s to arrive; a connection silent for 90 s is closed.
- The relay: a game gets in only with the token its lobby handed it. It may raise counter 0 once and must join as the
  id that gave it. Its match messages must carry its own player id, and the host's messages (AcceptMatch, AddPlayer,
  StartMatch) are refused from players. At most 6 enemies a second count toward the bots' knockouts. A tile-death
  report counts only for a bot that is replaying a run.

## Status

Verified on this PC with hidden game copies (2026-11-21), in scratch folders with a scratch runs folder:

- **Copies no longer die at the start (2026-11-29),** with the cloud's runs one course at a time: on 8-1, 18 of 22
  copies had died in their tiles within 7 s (idle frames first); started later in time instead, none did, and each
  went out at its planned point. 3-2, 3-4 and 5-4: no early tile deaths. 7-3, 4-1, 2-2, 2-1 and 1-2 have runs that
  break on their own (frames 95 - 1341): every bot on such a run died at the same frame, match after match; the
  server learned two 7-3 breaks in one match and left those runs out of the next.

- **The game's own bot match on the core:** login, lobby, the server-hosted start, a knockout credited to the player
  (the game's own KO count went to 1), the player's run kept (1014 frames). The next match started on that run's
  course with three bots replaying it: the exact copy went out where the run ended, the later copies played all of
  it and waited. With a run that only holds Right, all three copies' Marios walked into the first Goomba in their
  tiles, the game told the server, and the server knocked them out; the match went on normally.
- **Two players on the program** (with the limits above): players 33 and 34 and 33 bots, twelve bots replaying four
  runs. Both games saw the same three tile deaths at the same frames and reported them; the server took the first
  report of each. Recorded Deads, both players' runs kept, a bot won; nothing was dropped or refused.
- Earlier (same day): one player alone (34 bots, win screen with the player's name); two players seeing each other.
- Builds: the game on Windows; the program on Windows (clang) and Linux (gcc, in WSL) without warnings. Not built
  yet: the game on Linux, macOS, Android with the core inside.

## Next

1. **A stable account per install.** Every login is a new PID, so a player is someone new each session. The game
   could send a random id of its own (made once, kept in `user/`) with its login.
2. **A player who disconnects mid-match** gets a Dead said for it; eagle's node-removed notice could follow, once
   its layout is known.
3. **A name for the public address** (done 2026-11-27: the server runs on Google Cloud, `server/cloud/DEPLOY.md`,
   and the game defaults to its address, `ONLINE_SERVER_DEFAULT`). A dynamic DNS name would survive the address
   changing if the machine is ever stopped and started.
4. From the bot matches: check the course order past course 1 with a real run, and whether the enemies a player sends
   into a replaying bot's course (PopEnemy, since 2026-11-28) really knock it out in its tile - not seen yet, since a
   scripted test player doesn't stomp.
