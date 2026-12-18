# Halo 3 online server

A self-hosted replacement for the Live service the PC port talks to: accounts, friends and game invites, matchmaking
sessions, the UDP relay that lets players behind home routers connect, and the title storage that holds the
matchmaking playlists.
One file (`server.js`), no dependencies beyond Node.js 18+.

| Listener | Port | Purpose |
|---|---|---|
| API (HTTP, behind HTTPS) | 8080 local, 443 public via Caddy | `/xlive/v1/...` accounts, friends, invites, sessions, search, statistics and `/admin/v1/motd` announcement management |
| Relay | UDP 3075 | public-address discovery, hole-punch introductions, relayed game traffic |
| Title storage | TCP 8000 | playlists and the Service Record MOTD, served to the game's HTTP/1.0 client |

The game uses the relay only when the server URL is `https://`, so the API must be behind HTTPS on the same IPv4
address as the relay.

## Telemetry transfer

Deploy the server with authenticated `POST /xlive/v1/diagnostics` support before releasing a client that shares numeric game diagnostics. Check that the collector can drain `DATA_DIR/bot_telemetry`, including `diagnostics`, `summaries` and `recordings`. The [operator guide](../port/tools/TELEMETRY.md) covers consent, receipts, recovery and offline verification.

The transfer queue defaults to 2 GiB and 16,384 files. Set `BOT_DATA_MAX_MB` to change the byte limit. `BOT_DATA_MAX_BYTES` takes precedence. The diagnostics portion has an additional limit of 64 MiB and 1,800 files. When a limit is reached the service returns HTTP 503 with `spool_full`. Restore collection and check the backlog and available disk space. Only the sender removes transferred reports, after verifying the archive acknowledgement against the source.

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

## Community announcements

The **Admin** link in the News footer on halo3online.net opens `admin.html` in the separate `halo3online-site`
repo. It manages the Service Record, the full-screen startup message and short in-game notifications.
The startup popup requires one updated Halo 3 client build. After that, the manager can change the text and
artwork on the server without shipping a game update. Existing Service Record and notification clients still
work. The multiplayer protocol is unchanged.

### Give a manager access

Deploy the updated `server.js` and restart the server once. Deploy the matching website with its Cloudflare
Worker. The server operator reserves each email address. There is no public registration, email
service or connection to game accounts. On a standard installation, replace the example address with the
manager's email and run this command on the server.

```sh
sudo -u halo3 node /opt/halo3-server/server.js motd-manager add manager@example.com
```

Give that person the generated password privately. It is printed once. They can sign in at
[halo3online.net/admin](https://halo3online.net/admin) and publish immediately. **Change password** is optional.
The server stores the normalised email address, salt and scrypt hash in `DATA_DIR/motd-accounts.json`.
Never put passwords in the site, repository, links or command arguments. If the server uses a custom
`DATA_DIR`, use that same directory for the account commands. Old manager keys grant no access.

| Command after `server.js motd-manager` | Effect |
| --- | --- |
| `list` | Show reserved email addresses. |
| `add manager@example.com` | Add one manager. Existing accounts are left alone. |
| `reset manager@example.com` | Print a new password and invalidate all previous sign-ins for this manager. |
| `revoke manager@example.com` | Remove just this manager and invalidate their sign-ins. |

The site relays `/admin/v1/` requests to the HTTPS game API. The server accepts `https://halo3online.net`
and `https://www.halo3online.net` by default. For another host, update the Worker allowlist and set
`MOTD_ORIGINS` to a comma-separated list of exact website origins, including scheme and port without trailing
slashes. Only use HTTP loopback origins with a separate local test instance.

Sign-ins use a first-party HttpOnly cookie and a separate session value on writes. A sign-in lasts up to seven
days or until the server restarts. Sign-out ends the current session. Changing a password signs out the
manager's other devices. The operator can reset a forgotten password without restarting the server.

### What players receive

- Publish now or schedule one replacement. A scheduled announcement takes over permanently at its start, even
  if the server was offline. Once the new message ends the previous one does not come back. Clearing the live
  message leaves the schedule in place. Cancelling a schedule leaves the live message alone.
- The Service Record requests `<language>/motd.bin` and `motd_image.jpg` (also `blue_` on the alternate title).
  A publication overrides all languages and builds. The title and body share 511 UTF-8 bytes including the line
  break. Literal pipes take two bytes in the game. The optional image is a 476 × 190 baseline JPEG up to 60 KiB.
  Without an image, or after clearance or expiry, the corresponding files revert to the installed title storage.
  The game can cache them for ten minutes.
- **Show full screen at startup** is off by default. It uses the same title, body and optional banner. Use at
  most six lines of text, letting the game wrap long lines. Without an upload the popup is text only. The
  first online player to sign in on an updated client requests the current snapshot on registration. The
  popup waits for the intro, loading screen and other Guide dialogs to finish. Dismiss it with Continue
  (A, Enter or a click), B or Escape. It appears at most once per game launch, even with split-screen users.
  A late response after the first main menu closes cannot open the popup. Editing or clearing an announcement
  affects future requests. A message already on screen stays readable until dismissed.
- **Send an in-game notification** adds a short title, line and optional hint (63, 127 and 63 UTF-8 bytes).
  Compatible signed-in clients get it on `POST /xlive/v1/players`, normally within 15 seconds, including new
  arrivals during the chosen window. The client suppresses repeats of its last notice ID. Publishing with the
  box ticked again sends a new ID. **Stop broadcast** keeps the full message. The operator's `deploy/notice.js`
  maintenance alert takes precedence. A community broadcast can resume if it is still active afterwards.
  When both delivery options are enabled, a player who sees the startup popup skips its matching notification.
  Players already in the game can still receive the broadcast.

`DATA_DIR/motd.json` holds the current and queued content. Changes use an atomic replacement and are logged by
manager and action. The editor reads and writes `/admin/v1/motd` with a manager session and sends the last
revision on every write. A stale edit gets HTTP 409. Refresh and review the new state before publishing again.
Only the active short notification appears on `/status`. The full text and image go through title storage.
For a publication with `startupPopup: true`, a signed-in Halo 3 client sending both `newInstance: true` and
`startupMotd: true` to `POST /xlive/v1/players` also receives `startupMotd` with the title, a base64 UTF-8
body (`body64`), optional base64 JPEG (`image`), matching `broadcastId` and remaining `validForMs` when
applicable. Regular heartbeats, guest sign-ins and older clients receive no additional data.
Run `node server/test/smoke.js` and `python -B port/tools/tests/startup_motd.py` from the repository root
to check delivery and the client startup flow without launching the game.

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
