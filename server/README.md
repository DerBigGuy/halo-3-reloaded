# Halo 3 online server

A self-hosted replacement for the Live service the PC port talks to: accounts, friends and game invites, matchmaking
sessions, the UDP relay that lets players behind home routers connect, and the title storage that holds the
matchmaking playlists.
One file (`server.js`), no dependencies beyond Node.js 18+.

| Listener | Port | Purpose |
|---|---|---|
| API (HTTP, behind HTTPS) | 8080 local, 443 public via Caddy | `/xlive/v1/...` accounts, friends, invites, sessions, search, statistics |
| Relay | UDP 3075 | public-address discovery, hole-punch introductions, relayed game traffic |
| Title storage | TCP 8000 | playlists (`title_storage/default_hoppers/...`), served to the game's own HTTP/1.0 client |

The game uses the relay only when the server URL is `https://`, so the API must be behind HTTPS on the same IPv4
address as the relay.

## Running it

```sh
node server.js                       # API on 127.0.0.1:8080, relay on 3075, storage on 8000
LOG=1 PUBLIC_IP=203.0.113.7 node server.js
```

Environment: `API_PORT`, `API_HOST`, `RELAY_PORT`, `STORAGE_PORT`, `PUBLIC_IP` (address handed to the game for title
storage), `DATA_DIR` (accounts, friends, statistics, ticket key), `STORAGE_DIR` (default `./title_storage`), `TLS_CERT`/`TLS_KEY` (serve
HTTPS directly, for testing), `LOG=1`.

`GET /status` shows players online, sessions and relay registrations.

## Deploying (Ubuntu 24.04, e.g. Oracle Cloud Always Free)

1. Open the ports in the cloud firewall (Oracle: the subnet's security list): TCP 80, 443, 8000 and UDP 3075.
2. Copy this folder, with `title_storage/` filled in, to the machine and run `sudo sh deploy/setup.sh [domain]`.
   Without a domain it uses `<ip-with-dashes>.sslip.io`. Caddy fetches the HTTPS certificate itself.
3. Players set **Live server** to the `https://` address it prints (`halo3.ini` `[network] live_server = ...`, or
   `--live <url>`).

## Statistics (EXP and rank)

The game writes each player's numbers during a Matchmaking match (a game played and the quit penalty at the start;
a game completed and the EXP for winning at the end) and reads them back to show EXP and rank. They are kept in
`DATA_DIR/stats.json`, one entry per account: back it up with `accounts.json`. Guests and the host's bots keep nothing.
Skill (the 1-50 number) is not worked out yet: Live did that itself, so everyone stays at 1.

## Careers (kills, medals, weapons, recent games)

At the end of a game its host uploads the whole carnage report to `/upload_server/stats.ashx` on the title storage
port, as it once did to Bungie.net. The server reads each player's kills, deaths, assists, medals and kills per weapon
from it and adds them to their career, kept in `DATA_DIR/careers.json` with the last 10 games: back it up with
`accounts.json`. A report counts once, only for players with an account here, only when it comes from the address a
player in it signed in from, and only when the server saw those players in a session together. The website's service
record shows it (`career` in `/web/v1/players/<gamertag>`).

The game's summary and damage counters normally agree. When the damage breakdown is incomplete, the service keeps
the match totals and puts the difference under damage type 0, shown as **Other**. A summary stuck at the 1,023
counter limit needs supporting evidence before it is reduced. The same corrected numbers feed the recent games and
career totals. Ratings and idle-player decisions still use the original match report.

Run `node deploy/repair-careers.js DATA_DIR` to audit existing records without writing. For a suspect summary,
use two saved copies of `careers.json`. Choose the last clean copy before the discrepancy and one with the suspect
game still in its most recent ten. The command checks that the discrepancy persists and that the snapshots identify
a single saturated result. It refuses to write if any record is ambiguous.

```sh
node deploy/repair-careers.js DATA_DIR --window BEFORE.json AFTER.json
# Review the preview and stop the service before applying as its service user.
node deploy/repair-careers.js DATA_DIR --window BEFORE.json AFTER.json --apply
```

An applied change saves the original beside `careers.json`, then replaces the file atomically. Restart the service
after applying. Verify the totals with another audit. Run `node test/repair-careers.js` for offline repair tests
and `node test/smoke.js` for uploads and service records.

## Friends and game invites

Players add each other from the Guide's Friends page (by gamertag) or from a player's menu in a lobby; the other
player accepts or declines from their own Friends page. A friendship always goes both ways. Friends and the requests
still waiting are kept in `DATA_DIR/friends.json`: back it up with `accounts.json`. A player has at most 100 friends
and 20 requests waiting for an answer, and sends at most 20 requests an hour.

A game invite goes to friends only, waits ten minutes at most and is not kept across a restart of the server. The
game asks for what waits (invites, friend requests) every 5 seconds while signed in (`GET /xlive/v1/invites/poll`).

The routes, with the bodies they take and return, are listed in `port/sdk/online/live.c`. A refusal is never a 404:
the game takes a 404 on these routes to mean the server has none of them.

### Guide messages and party voice

The primary Live profile opts into the extra inbox and roster fields with
`GET /xlive/v1/invites/poll?social=1`. Older clients keep the original response.
The game uses HTTPS for social requests, with HTTP allowed on localhost for development.
Serve the API through a single process. Party and mailbox state live in memory and reset on restart.

* Friends can send each other printable ASCII messages of up to 160 characters. Each recipient keeps
  the newest 32 messages for up to seven days, including messages received while offline.
  Removing a friend discards messages and invitations from them on the next inbox cleanup.
* A party has up to eight members. Members invite friends through the Guide. The first remaining
  member becomes leader when the leader leaves. Membership expires after 30 seconds without a voice
  request, including the listen-disabled keepalive while using game chat.
* The server relays encoded voice to listening members only. It authenticates the account and a
  per-membership key. Pending audio expires after 450 ms. Transport encryption ends at the server.
  Keep request and response bodies out of proxy logs. Allow up to 20 voice requests per second per
  active account on `POST /xlive/v1/social/voice`.

## Halo 3 playlist populations

Title storage generates `dynamic_hopper_statistics.bin` on each request. The total counts connected Halo 3 players.
Each playlist counts connected players in its sessions, including the host once. Bots and ODST players are excluded.
The storage manifest omits this file so a cached sample cannot override the current numbers. Clients can cache a
response for 30 seconds. Deploy the updated server for the new numbers to appear in the game.

Run `node server/deploy/check-population.js` on the server from a source checkout to compare
the local API and title storage. To test a remote deployment, pass the API origin and storage
origin as arguments, for example `https://example.org http://example.org:8000`. This read-only
check rejects the legacy 32-player sample even when the live total happens to be 32.

## Halo 3: ODST

Halo 3: ODST (Campaign disc, title `4D530877`) uses the same server: any ODST port, Summer's (summers-aaron/halo-3-odst)
or ODST Reloaded, set to this server's address. A request is ODST's when its path names that title, its body has
`"titleId":"4D530877"`, or its User-Agent is `halo3-odst/...` (every ODST port sends it); anything else is Halo 3's.

- Shared: accounts (one gamertag and sign-in for both games), friends and friend requests, the relay.
- Each game to itself: lobbies and searches, game invites (one from the other game waits until the player is back in
  that game), host moves. Every ODST port meets every other (ODST has no bots).
- Halo 3's only: statistics, ranks, careers and File Share. ODST's statistics writes are taken and dropped, and its
  reads find nothing.
- A Halo 3 player's Friends list shows a friend in ODST as playing "Halo 3: ODST" (`game` in `GET friends`).
- ODST makes its Firefight and Campaign playlists itself; it downloads Halo 3's title storage (build 13895 is served
  the same tree, as SlopBox did) and keeps only the network configuration from it.
- `/status` counts players per game in `playersOnlineByGame`.

## Title storage

`title_storage/default_hoppers/` mirrors the game's `/storage/title/tracked/11855/default_hoppers/` tree: the
manifest, network configuration, map signature list, playlist list and descriptions, and one folder per playlist
with its game set, game variants and map variants. Files are Bungie BLF files; the game checks variant hashes against
the game set and playlist files, not signatures. It is not kept in git.

## Beta builds

Anyone can follow the beta: the Windows launcher's **Version** box has **Release** and **Beta**. Beta builds are
public pre-releases tagged `vX.Y.Z-beta.N` on the main GitHub repository, published by
`port/tools/beta/publish-beta.js`, and the launcher's updater reads them from GitHub itself. This server plays no
part in it.

Until 2026-12-10 the beta was invite only: access codes made with `deploy/beta.js`, builds in a private repository,
handed out by `/beta/v1` in `server.js`. That route is still served for launchers from that time (v0.20.x), so a
player who still has a code is offered the build that moves them to the new launcher. It can go once nobody uses it.

`beta.js` edits `DATA_DIR/beta.json`, which the server reads again whenever it changes: no restart. Run it on the
server, or from your own PC with `--ssh "<user@host and any ssh options>"` (or `HALO3_BETA_SSH`), which sends the
script over each time. `node deploy/beta.js` alone lists every command.

## Testing

`node test/smoke.js` runs two simulated consoles against a temporary server.
