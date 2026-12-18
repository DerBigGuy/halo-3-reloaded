#!/usr/bin/env node
// Halo 3 PC port: a self-hosted online server (accounts, friends and game invites, matchmaking sessions, player
// statistics, the H3RL UDP relay and the title storage that holds the matchmaking playlists). No dependencies beyond
// Node.js 18+.
//
// The contract it implements is the one the game's client code expects (port/sdk/online/live.c and lan.c). Three
// listeners:
//   API        HTTP /xlive/v1/...      API_PORT (default 8080); put HTTPS in front of it (Caddy), because the game
//                                      only uses the relay with an https:// server
//   relay      UDP                     RELAY_PORT (default 3075); must be on the same public IPv4 as the API's name
//   storage    plain HTTP/1.0 over TCP STORAGE_PORT (default 8000); serves STORAGE_DIR/default_hoppers/... (the
//              weekend playlists' dates in matchmaking_hopper_011.bin carried on to the current weekend)
//
// Environment:
//   PUBLIC_IP     the server's public IPv4, given to the game as the title-storage address (default: resolved from
//                 the Host the game used)
//   DATA_DIR      where accounts, friends, player statistics (EXP) and the ticket key are kept (default ./data)
//   STORAGE_DIR   title storage root (default ./title_storage)
//   STORAGE_DIR_12070  title storage for Title Update 2 games (build 12070; default ./title_storage_12070). Only used
//                 when it has a default_hoppers folder; until then every build is served STORAGE_DIR.
//   API_HOST      address the API listens on (default 127.0.0.1: behind the HTTPS proxy)
//   MOTD_ORIGINS  comma-separated origins for the private manager API (node server.js motd-manager list)
//   MONTHLY_MB    outgoing data allowed a calendar month (0 = no limit). Past it the relay stops carrying game
//                 traffic (only players who cannot connect directly need that); everything else keeps working.
//   RANKED_SKILL_MATCH_DELTA  minimum ranked maximum_skill_level_match_delta served in matchmaking_hopper_011.bin
//                 (default 50; 0 leaves the deltas as they are on disk)
//   LOG           1 = log every API request
//   TLS_CERT, TLS_KEY  PEM files: serve the API over HTTPS itself (local testing; production uses Caddy)
'use strict';

const crypto = require('crypto');
const dgram = require('dgram');
const dns = require('dns');
const fs = require('fs');
const http = require('http');
const net = require('net');
const path = require('path');
const zlib = require('zlib');

const API_PORT = +(process.env.API_PORT || 8080);
const API_HOST = process.env.API_HOST || '127.0.0.1';
const MOTD_ORIGINS = new Set((process.env.MOTD_ORIGINS || 'https://halo3online.net,https://www.halo3online.net')
    .split(',').map((s) => s.trim()).filter(Boolean));
const RELAY_PORT = +(process.env.RELAY_PORT || 3075);
const STORAGE_PORT = +(process.env.STORAGE_PORT || 8000);
const DATA_DIR = path.resolve(process.env.DATA_DIR || path.join(__dirname, 'data'));
const STORAGE_DIR = path.resolve(process.env.STORAGE_DIR || path.join(__dirname, 'title_storage'));
const STORAGE_DIR_12070 = path.resolve(process.env.STORAGE_DIR_12070 || path.join(__dirname, 'title_storage_12070'));
const PUBLIC_IP = process.env.PUBLIC_IP || '';
const VERBOSE = process.env.LOG === '1';
// TLS_CERT / TLS_KEY (PEM files): serve the API over HTTPS directly, for testing without a proxy
const TLS_CERT = process.env.TLS_CERT || '';
const TLS_KEY = process.env.TLS_KEY || '';

const TITLE = '4D5307E6';
// Halo 3: ODST (Campaign disc) shares this server with Halo 3: the same accounts, friends, invites and relay, but its
// own lobbies and searches, and none of Halo 3's statistics, ranks, careers or File Share. Any ODST port: Summer's
// (summers-aaron/halo-3-odst) and ODST Reloaded meet each other freely (no bots, the same game on the wire).
const ODST_TITLE = '4D530877';
const TITLE_NAMES = { [TITLE]: 'Halo 3', [ODST_TITLE]: 'Halo 3: ODST' };
const PROTOCOL_VERSION = 1;
const PLAYER_TIMEOUT_MS = 60000; // the game heartbeats every 15 s
const RELAY_REGISTRATION_MS = 20000; // the game re-registers every 5 s
const TICKET_TTL_S = 3600;
const MONTHLY_BYTES = +(process.env.MONTHLY_MB || 0) * 1024 * 1024;
const requestedSpoolBytes = process.env.BOT_DATA_MAX_BYTES !== undefined
    ? +process.env.BOT_DATA_MAX_BYTES : +process.env.BOT_DATA_MAX_MB * 1024 * 1024;
const BOT_DATA_MAX_BYTES = Number.isSafeInteger(requestedSpoolBytes) && requestedSpoolBytes > 0
    ? Math.max(4096, requestedSpoolBytes) : 2048 * 1024 * 1024;
// Bound the number of small summaries too, so an offline collector cannot cause an
// unbounded directory scan on the request thread.
const BOT_DATA_MAX_FILES = 16384;
const BOT_TELEMETRY_MIN_INTERVAL_MS = process.env.BOT_TELEMETRY_MIN_INTERVAL_MS !== undefined
    ? Math.max(0, +process.env.BOT_TELEMETRY_MIN_INTERVAL_MS)
    : 60000;
const BOT_RECORDING_MAX_BYTES = 1572864; // 1.5 MB compressed cap per match upload
const BOT_RECORDING_MAX_RAW_BYTES = 8 * 1024 * 1024; // 8 MB uncompressed safety cap (zip-bomb guard)
// Minimum ranked skill match delta served in matchmaking_hopper_011.bin (1-50; 0 keeps the file on disk untouched).
// Retail 2007 hoppers cap ranked playlists at +-10, which strands high-skill players (35-50) in small PC pools and
// causes ranked bot backfill to disband once a player's skill is >10 above the bots'.
const RANKED_SKILL_MATCH_DELTA = process.env.RANKED_SKILL_MATCH_DELTA === undefined
    ? 50 : Math.min(50, Math.max(0, Math.trunc(+process.env.RANKED_SKILL_MATCH_DELTA) || 0));

function log(...args) { console.log(new Date().toISOString(), ...args); }

// Private website accounts. These are separate from the game's players. Keep the account tool in this
// file so the single-file server deployment and the CLI always use the same storage and password format.
const MOTD_ACCOUNTS = path.join(DATA_DIR, 'motd-accounts.json');
const managerScrypt = require('util').promisify(crypto.scrypt);
const managerCost = { N: 16384, r: 8, p: 5 }; // 16 MiB per hash, with only one verification in flight

function managerEmail(value) {
    const email = typeof value === 'string' ? value.trim().toLowerCase() : '';
    return email.length <= 254 && /^[a-z0-9.!#$%&'*+/=?^_{}|~-]+@[a-z0-9-]+(?:\.[a-z0-9-]+)+$/.test(email) ? email : '';
}

async function managerPassword(password) {
    const salt = crypto.randomBytes(16).toString('hex');
    const hash = await managerScrypt(password, salt, 32, managerCost);
    return { salt, hash: hash.toString('hex') };
}

function managerAccounts() {
    try {
        const list = JSON.parse(fs.readFileSync(MOTD_ACCOUNTS, 'utf8'));
        if (!list || typeof list !== 'object' || Array.isArray(list) ||
            Object.entries(list).some(([email, entry]) => !email || managerEmail(email) !== email ||
                !/^[a-f0-9]{32}$/.test(entry?.salt) || !/^[a-f0-9]{64}$/.test(entry?.hash)))
            throw new Error('Invalid manager accounts file.');
        return list;
    } catch (e) {
        if (e.code === 'ENOENT') return {};
        throw e;
    }
}

// The exclusive temporary file serializes CLI and website updates. Recheck the old credential after
// hashing so an in-flight change can never undo a reset or restore a revoked manager.
function updateManager(email, previous, replacement) {
    const tmp = MOTD_ACCOUNTS + '.tmp';
    let fd = fs.openSync(tmp, 'wx', 0o600);
    let committed = false;
    try {
        const accounts = managerAccounts();
        if (accounts[email]?.salt !== previous?.salt) return false;
        if (replacement) accounts[email] = replacement;
        else delete accounts[email];
        fs.writeFileSync(fd, JSON.stringify(accounts, null, 2) + '\n');
        fs.closeSync(fd);
        fd = undefined;
        fs.renameSync(tmp, MOTD_ACCOUNTS);
        committed = true;
        return true;
    } finally {
        if (fd !== undefined) fs.closeSync(fd);
        if (!committed) fs.rmSync(tmp, { force: true });
    }
}

async function manageMotdAccounts([command, address, ...extra]) {
    const email = managerEmail(address);
    if (extra.length || (command === 'list' ? address !== undefined :
        !['add', 'reset', 'revoke'].includes(command) || !email))
        throw new Error('Usage: node server.js motd-manager list | add <email> | reset <email> | revoke <email>');
    const accounts = managerAccounts();
    if (command === 'list') {
        console.log(Object.keys(accounts).sort().join('\n') || 'No MOTD managers.');
        return;
    }
    const previous = accounts[email];
    if (command === 'add' && previous) throw new Error('Account already exists. Use reset to replace the password.');
    if (command !== 'add' && !previous) throw new Error('Unknown manager.');
    const password = command === 'revoke' ? null : crypto.randomBytes(18).toString('base64url');
    const replacement = password && await managerPassword(password);
    fs.mkdirSync(DATA_DIR, { recursive: true });
    if (!updateManager(email, previous, replacement)) throw new Error('Account changed. Try again.');
    if (password) {
        console.error('Give this password privately to ' + email + '. It is shown only once. Changing it is optional.');
        console.log(password);
    } else {
        console.log('Revoked MOTD access for ' + email + '.');
    }
}

if (require.main === module && process.argv[2] === 'motd-manager') {
    manageMotdAccounts(process.argv.slice(3)).catch((e) => {
        console.error(e.message);
        process.exitCode = 1;
    });
    return; // no listeners or game data initialization in account management mode
}

// ---------------------------------------------------------------------------------------------------------------
// persistent state: accounts and the relay ticket key

fs.mkdirSync(DATA_DIR, { recursive: true });
const ACCOUNTS_FILE = path.join(DATA_DIR, 'accounts.json');
const KEY_FILE = path.join(DATA_DIR, 'ticket.key');

let ticketKey;
try {
    ticketKey = fs.readFileSync(KEY_FILE);
} catch {
    ticketKey = crypto.randomBytes(32);
    fs.writeFileSync(KEY_FILE, ticketKey, { mode: 0o600 });
}

// xuid (16 uppercase hex) -> { xuid, gamertag, tokenHash, created, port }. port: the game it was made with (see
// clientOf). Every account made before the server knew of other ports was made by Halo 3 Online's own game.
const accounts = new Map();
try {
    for (const a of JSON.parse(fs.readFileSync(ACCOUNTS_FILE, 'utf8'))) {
        if (!a.port)
            a.port = 'halo3online';
        accounts.set(a.xuid, a);
    }
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}
const byToken = new Map(); // tokenHash -> account
const byName = new Map(); // lower-case gamertag -> account
for (const a of accounts.values()) {
    byToken.set(a.tokenHash, a);
    byName.set(a.gamertag.toLowerCase(), a);
}

let saveTimer = null;
function saveAccounts() {
    if (saveTimer)
        return;
    saveTimer = setTimeout(() => {
        saveTimer = null;
        const tmp = ACCOUNTS_FILE + '.tmp';
        fs.writeFileSync(tmp, JSON.stringify([...accounts.values()], null, 1), { mode: 0o600 });
        fs.renameSync(tmp, ACCOUNTS_FILE);
    }, 200);
}

// Player statistics (EXP, games played, games won): xuid -> { view id -> { column id -> number } }, the leaderboard
// rows Live used to keep. The game writes them during a match and reads them back to work out a player's rank.
const STATS_FILE = path.join(DATA_DIR, 'stats.json');
const stats = new Map();
try {
    for (const [xuid, views] of Object.entries(JSON.parse(fs.readFileSync(STATS_FILE, 'utf8')))) {
        // Title Update 2 ranks a player in each playlist from that playlist's own EXP (column 5), which only TU2
        // games write. For the games before it, a win earned 1 EXP (a playlist's xp_win), so a playlist's EXP is at
        // least its wins (column 3). Since writeStats keeps column 5 up to date for every game this changes nothing
        // after the first start; it fills in the history of players who played before TU2 came.
        for (const [viewId, columns] of Object.entries(views))
            if (+viewId >= 2 && +viewId <= 0x22 && +viewId !== 3 && columns && (columns[3] || 0) > (columns[5] || 0))
                columns[5] = columns[3];
        stats.set(xuid, views);
    }
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}

// What each player of a session had before the match being played there, so that every machine's copy of a result
// counts once. Kept on disk and apart from the sessions themselves: a result still counts when it arrives after its
// session is gone (the host left first, or this server was restarted in the middle of the match).
// session id -> { players: Set of xuids that were in it, hosts: Set of xuids that hosted it (their machine runs its
// bots), stats: Map xuid -> { before, closed, matchNo, skill, idle }, matchNo: the match being played (each one numbered
// when its opening results come), opened: when they last came, ended: its closing results have come, skillSettings: the playlist's TrueSkill settings,
// touched: time }
const MATCHES_FILE = path.join(DATA_DIR, 'matches.json');
const MATCH_KEEP_MS = 6 * 3600000;
const matches = new Map();
try {
    for (const [sid, m] of Object.entries(JSON.parse(fs.readFileSync(MATCHES_FILE, 'utf8'))))
        if (Date.now() - m.touched < MATCH_KEEP_MS)
            matches.set(sid, { players: new Set(m.players), hosts: new Set(m.hosts || []),
                stats: new Map(Object.entries(m.stats)), touched: m.touched, matchNo: m.matchNo || 0,
                opened: m.opened || 0, ended: !!m.ended, skillSettings: m.skillSettings || null });
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}

// Halo 3 Online's bots (port/sdk/online/mp_bots.cpp): each of the game's bot profiles has one xuid of its own,
// 0009B070000080xx (xx = profile number, from 01), and its own statistics here like a player's, so it has a rank of its
// own. Bots have no account: their numbers are taken only from the machine that hosted the match, which runs them.
// (Games before bot profiles gave bots other 0009B070 xuids, one per lobby slot: not kept.)
const BOT_XUID = /^0009B070000080(?!00)[0-9A-F]{2}$/;
const isBotXuid = (xuid) => BOT_XUID.test(xuid);

let statsTimer = null;
function writeStatsFiles() {
    statsTimer = null;
    const kept = Object.fromEntries([...matches].map(([sid, m]) =>
        [sid, { players: [...m.players], hosts: [...m.hosts], stats: Object.fromEntries(m.stats), touched: m.touched,
            matchNo: m.matchNo || 0, opened: m.opened || 0, ended: !!m.ended, skillSettings: m.skillSettings || null }]));
    for (const [file, value] of [[STATS_FILE, Object.fromEntries(stats)], [MATCHES_FILE, kept]]) {
        const tmp = file + '.tmp';
        fs.writeFileSync(tmp, JSON.stringify(value), { mode: 0o600 });
        fs.renameSync(tmp, file);
    }
}
function saveStats() {
    if (!statsTimer)
        statsTimer = setTimeout(writeStatsFiles, 1000);
}
// Friends: who is friends with whom (always both ways) and the friend requests still waiting for an answer.
const FRIENDS_FILE = path.join(DATA_DIR, 'friends.json');
const MAX_FRIENDS = 100; // the console's own limit, and the most the game asks for
const MAX_REQUESTS = 20; // waiting for one player's answer
const friendsOf = new Map(); // xuid -> Set of xuids
const requestsTo = new Map(); // xuid -> Map: the xuid that asked -> when
try {
    const kept = JSON.parse(fs.readFileSync(FRIENDS_FILE, 'utf8'));
    for (const [xuid, list] of Object.entries(kept.friends || {}))
        friendsOf.set(xuid, new Set(list));
    for (const [xuid, asked] of Object.entries(kept.requests || {}))
        requestsTo.set(xuid, new Map(Object.entries(asked)));
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}

let friendsTimer = null;
function writeFriendsFile() {
    friendsTimer = null;
    const value = {
        friends: Object.fromEntries([...friendsOf].filter(([, set]) => set.size).map(([xuid, set]) => [xuid, [...set]])),
        requests: Object.fromEntries([...requestsTo].filter(([, asked]) => asked.size)
            .map(([xuid, asked]) => [xuid, Object.fromEntries(asked)])),
    };
    const tmp = FRIENDS_FILE + '.tmp';
    fs.writeFileSync(tmp, JSON.stringify(value), { mode: 0o600 });
    fs.renameSync(tmp, FRIENDS_FILE);
}
function saveFriends() {
    if (!friendsTimer)
        friendsTimer = setTimeout(writeFriendsFile, 1000);
}

// Achievements each player has earned, for the website's service record: xuid -> { achievement id -> when earned
// (Unix seconds) }. A console's achievements were Xbox Live's to keep; here the game keeps them on the PC
// (achievements.bin) and sends them all whenever it signs in or earns one, and this keeps the earliest time of each.
const ACHIEVEMENTS_FILE = path.join(DATA_DIR, 'achievements.json');
const MAX_ACHIEVEMENTS = 128; // what the game's achievements.bin holds
const achievementsOf = new Map();
try {
    for (const [xuid, earned] of Object.entries(JSON.parse(fs.readFileSync(ACHIEVEMENTS_FILE, 'utf8'))))
        achievementsOf.set(xuid, earned);
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}
let achievementsTimer = null;
function writeAchievementsFile() {
    achievementsTimer = null;
    const tmp = ACHIEVEMENTS_FILE + '.tmp';
    fs.writeFileSync(tmp, JSON.stringify(Object.fromEntries(achievementsOf)), { mode: 0o600 });
    fs.renameSync(tmp, ACHIEVEMENTS_FILE);
}
function saveAchievements() {
    if (!achievementsTimer)
        achievementsTimer = setTimeout(writeAchievementsFile, 1000);
}

// Careers, for the website's service record: what each player did in the games whose results the host uploaded at the
// end (see routeGameResult): xuid -> { games, won, tied, kills, deaths, assists, betrayals, suicides, headshots,
// bestSpree, score, medals: { medal name -> count }, weapons: { damage reporting type -> [kills, deaths, headshots] },
// recent: the last RECENT_GAMES games, newest first }. games: game unique id -> when it was counted, so each counts once.
const CAREERS_FILE = path.join(DATA_DIR, 'careers.json');
const RECENT_GAMES = 10;
const GAME_KEEP_MS = 7 * 86400000;
const careers = new Map();
const countedGames = new Map();
try {
    const kept = JSON.parse(fs.readFileSync(CAREERS_FILE, 'utf8'));
    for (const [xuid, career] of Object.entries(kept.players || {}))
        careers.set(xuid, career);
    for (const [id, t] of Object.entries(kept.games || {}))
        if (Date.now() - t < GAME_KEEP_MS)
            countedGames.set(id, t);
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}
// Halo 3: ODST careers, for the website's ODST service record: what each player did in the Firefight games and
// campaign missions whose results their game sent (see routeOdstResult): xuid -> { firefight, campaign: totals of
// each, arenas: { "<map id>/<insertion>" -> { games, best, bestDifficulty, kills } }, missions: { map id ->
// { completed, hardest, best } }, recent }. games: result hash -> when it was counted, so each counts once.
const ODST_FILE = path.join(DATA_DIR, 'odst.json');
const odstCareers = new Map();
const odstGames = new Map();
try {
    const kept = JSON.parse(fs.readFileSync(ODST_FILE, 'utf8'));
    for (const [xuid, career] of Object.entries(kept.players || {}))
        odstCareers.set(xuid, career);
    for (const [id, t] of Object.entries(kept.games || {}))
        if (Date.now() - t < GAME_KEEP_MS)
            odstGames.set(id, t);
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}
let odstTimer = null;
function writeOdstFile() {
    odstTimer = null;
    const tmp = ODST_FILE + '.tmp';
    fs.writeFileSync(tmp, JSON.stringify({ players: Object.fromEntries(odstCareers), games: Object.fromEntries(odstGames) }),
        { mode: 0o600 });
    fs.renameSync(tmp, ODST_FILE);
}
function saveOdst() {
    if (!odstTimer)
        odstTimer = setTimeout(writeOdstFile, 1000);
}

let careersTimer = null;
function writeCareersFile() {
    careersTimer = null;
    const tmp = CAREERS_FILE + '.tmp';
    fs.writeFileSync(tmp, JSON.stringify({ players: Object.fromEntries(careers), games: Object.fromEntries(countedGames) }),
        { mode: 0o600 });
    fs.renameSync(tmp, CAREERS_FILE);
}
function saveCareers() {
    if (!careersTimer)
        careersTimer = setTimeout(writeCareersFile, 1000);
}

// a restart (systemd sends SIGTERM) must not lose the results or the friends of the last second
for (const signal of ['SIGTERM', 'SIGINT'])
    process.on(signal, () => {
        for (const m of matches.values()) // a match whose results are still settling: rate it now
            if (m.skillTimer) {
                clearTimeout(m.skillTimer);
                rateMatch(m, m.skillXuid);
            }
        if (statsTimer) {
            clearTimeout(statsTimer);
            writeStatsFiles();
        }
        if (friendsTimer) {
            clearTimeout(friendsTimer);
            writeFriendsFile();
        }
        if (achievementsTimer) {
            clearTimeout(achievementsTimer);
            writeAchievementsFile();
        }
        if (careersTimer) {
            clearTimeout(careersTimer);
            writeCareersFile();
        }
        if (odstTimer) {
            clearTimeout(odstTimer);
            writeOdstFile();
        }
        if (betaUseTimer) {
            clearTimeout(betaUseTimer);
            writeBetaUseFile();
        }
        process.exit(0);
    });

function matchPlayers(sid, xuids, hosts = []) {
    let match = matches.get(sid);
    if (!match)
        matches.set(sid, match = { players: new Set(), hosts: new Set(), stats: new Map(), touched: 0, matchNo: 0,
            opened: 0, ended: false, skillSettings: null });
    match.touched = Date.now();
    for (const xuid of xuids)
        if (match.players.size < 64)
            match.players.add(xuid);
    for (const xuid of hosts)
        if (match.hosts.size < 16)
            match.hosts.add(xuid);
    saveStats();
}

const sha256 = (s) => crypto.createHash('sha256').update(s).digest('hex');

function newXuid() {
    // real-Live style 0x0009xxxxxxxxxxxx: bits 54-55 stay clear (the game puts guest numbers there)
    for (;;) {
        const low = crypto.randomBytes(6).toString('hex').toUpperCase();
        const xuid = '0009' + low;
        if (!accounts.has(xuid) && !low.startsWith('B070')) // 0009B070...: the game's bots
            return xuid;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// outgoing data this calendar month (kept across restarts), for MONTHLY_MB
const USAGE_FILE = path.join(DATA_DIR, 'usage.json');
const month = () => new Date().toISOString().slice(0, 7);
let usage = { month: month(), bytes: 0 };
try {
    const u = JSON.parse(fs.readFileSync(USAGE_FILE, 'utf8'));
    if (u.month === usage.month && Number.isFinite(u.bytes))
        usage = u;
} catch { /* a new month or a new server */ }
let usageDirty = false;
let relayCapLogged = false;
function countOut(bytes) {
    if (usage.month !== month()) {
        usage = { month: month(), bytes: 0 };
        relayCapLogged = false;
    }
    usage.bytes += bytes + 28; // + IP and UDP/TCP headers, roughly
    usageDirty = true;
}
function relayAllowed() {
    if (!MONTHLY_BYTES || usage.month !== month() || usage.bytes < MONTHLY_BYTES)
        return true;
    if (!relayCapLogged) {
        relayCapLogged = true;
        log(`monthly data limit reached (${Math.round(usage.bytes / 1048576)} MB): relay forwarding off until next month`);
    }
    return false;
}
setInterval(() => {
    if (usageDirty) {
        usageDirty = false;
        fs.writeFile(USAGE_FILE, JSON.stringify(usage), () => {});
    }
}, 30000).unref();

// ---------------------------------------------------------------------------------------------------------------
// in-memory state: online consoles, sessions, relay registrations

// xuid -> { xuid, gamertag, machineId, mac, lastSeen, sponsor, title }
const players = new Map();
// SID -> session (see createSession)
const sessions = new Map();
// mac (12 hex) -> { xuid, address, port, expires }
const relayByMac = new Map();

const now = () => Date.now();
const online = (xuid) => {
    const p = players.get(xuid);
    return p && now() - p.lastSeen < PLAYER_TIMEOUT_MS;
};

const HEX16 = /^[0-9A-Fa-f]{16}$/;
const HEX12 = /^[0-9A-Fa-f]{12}$/;
const HEX8 = /^[0-9A-Fa-f]{8}$/;
const upper = (s) => String(s).toUpperCase();
const plainIp = (ip) => String(ip || '').replace(/^::ffff:/i, ''); // an IPv4 address as an IPv6 socket gives it
const guestNumber = (xuid) => Number((BigInt('0x' + xuid) >> 54n) & 3n);
const sponsorOf = (xuid) => (BigInt('0x' + xuid) & ~(3n << 54n)).toString(16).toUpperCase().padStart(16, '0');

// ---------------------------------------------------------------------------------------------------------------
// HTTP API

class HttpError extends Error {
    constructor(status, error, detail) {
        super(detail || error);
        this.status = status;
        this.body = { error, detail: detail || error };
    }
}

function authAccount(req, required = true) {
    const h = req.headers.authorization || '';
    const m = /^Bearer (\S+)$/.exec(h);
    if (!m) {
        if (required)
            throw new HttpError(401, 'unauthorized', 'Sign in again.');
        return null;
    }
    const account = byToken.get(sha256(m[1]));
    if (!account && required)
        throw new HttpError(401, 'unauthorized', 'Your sign-in was not recognised.');
    if (account)
        noteClient(account, req);
    return account || null;
}

// ---------------------------------------------------------------------------------------------------------------
// Cross-play: other ports of the game on this server. Halo 3 Online's own game names itself on every request
// (X-Halo3-Client: halo3online/<version>; net=<n>, from v0.14.0); another port's game sends nothing, and is "other".
// An older Halo 3 Online game sends nothing either: its account (made by it) still says halo3online.
//   net: what the games send each other during a match. A Halo 3 Online release that changes it takes a new number,
//        and only games with the same one meet. Older releases (no header) are net 1.
//   CROSSPLAY_NETS (default "1"): the Halo 3 Online nets that other ports' games may meet in matchmaking; "none"
//        keeps every other port's players to themselves, should one of them stop working with ours.
const OURS = 'halo3online';
const CROSSPLAY_NETS = new Set(String(process.env.CROSSPLAY_NETS ?? '1').split(',').map(Number).filter((n) => n > 0));
const clientByXuid = new Map(); // xuid -> { port, version, net } of the game it last signed in with (not kept)

function clientOf(req) {
    const m = /^([a-z0-9][a-z0-9_.-]{0,31})\/([0-9A-Za-z_.+-]{1,32})(?:;\s*net=(\d{1,5}))?$/i
        .exec(String(req.headers['x-halo3-client'] || '').trim());
    return m ? { port: m[1].toLowerCase(), version: m[2], net: m[3] ? +m[3] : 1 } : null;
}

// Which game a request comes from: the title in its path, the titleId in its body (ODST's heartbeat and invites), or
// its User-Agent (every ODST port sends "halo3-odst/<n>" on every request; Halo 3 ports send none). Otherwise Halo 3.
function requestTitle(req, p, body) {
    const m = /^\/xlive\/v1\/titles\/([0-9A-Fa-f]{8})(?:\/|$)/.exec(p);
    if (m && TITLE_NAMES[upper(m[1])])
        return upper(m[1]);
    if (body && typeof body.titleId === 'string' && TITLE_NAMES[upper(body.titleId)])
        return upper(body.titleId);
    const told = clientOf(req);
    if (/^halo3-odst\b/i.test(String(req.headers['user-agent'] || '')) || (told && /^odst/.test(told.port)))
        return ODST_TITLE;
    return TITLE;
}

function noteClient(account, req) {
    const told = clientOf(req);
    const title = req.title || TITLE;
    if (title === ODST_TITLE) {
        // the port an account belongs to is about Halo 3's cross-play: an ODST game leaves it as it is
        clientByXuid.set(account.xuid, { ...(told || { port: 'other', version: '', net: 1 }), named: !!told, title });
        return;
    }
    const client = told ? { ...told, named: true } : { port: account.port || 'other', version: '', net: 1, named: false };
    clientByXuid.set(account.xuid, { ...client, title });
    if (told && account.port !== told.port) {
        account.port = told.port;
        saveAccounts();
    }
}

const clientFor = (xuid) => clientByXuid.get(xuid) ||
    { port: (accounts.get(xuid) && accounts.get(xuid).port) || 'other', version: '', net: 1, title: TITLE };
const titleOf = (xuid) => clientFor(xuid).title || TITLE;

// Whether two players' games may meet in matchmaking.
function canMeet(a, b) {
    if (a.port === OURS && b.port === OURS)
        return a.net === b.net;
    if (a.port !== OURS && b.port !== OURS)
        return true; // other ports among themselves: as before cross-play
    return CROSSPLAY_NETS.has(a.port === OURS ? a.net : b.net);
}

const GAMERTAG = /^[A-Za-z0-9][A-Za-z0-9 ]{0,14}$/;

// Gamertags with a slur in them: refused when an account is made or renamed, and kept off the website (search,
// leaderboard, record pages) for any made before this check. Letters standing in for others (1 for i, 4 for a...),
// spaces and dots are undone first.
const OFFENSIVE = /n+i+gg|f+a+gg|f+a+g+o+t|fags?$|k+i+k+e|ch+i+n+k|tr+a+nn+(y|ie)|r+e+t+a+r+d|w+e+t+b+a+c+k|h+i+t+i+e+r|n+a+z+i+s?$/;
function offensiveGamertag(gamertag) {
    const plain = gamertag.toLowerCase().replace(/[\s_.-]/g, '').replace(/[1l!|]/g, 'i').replace(/[0]/g, 'o')
        .replace(/[3]/g, 'e').replace(/[4@]/g, 'a').replace(/[5$]/g, 's').replace(/[7]/g, 't');
    return OFFENSIVE.test(plain);
}
const NOT_ALLOWED = "That gamertag isn't allowed on Halo 3 Online. Choose another name.";

// account creation limit per address: 10 an hour
const creations = new Map();
function creationAllowed(ip) {
    const list = (creations.get(ip) || []).filter((t) => now() - t < 3600000);
    if (list.length >= 10)
        return false;
    list.push(now());
    creations.set(ip, list);
    return true;
}

function routeAccounts(req, body) {
    const presented = authAccount(req, false);
    if (req.headers.authorization && !presented)
        throw new HttpError(401, 'unauthorized', 'Your sign-in was not recognised.');
    const wanted = typeof body.gamertag === 'string' ? body.gamertag.trim() : '';
    if (presented) {
        // A name given by the server's owner (deploy/rename-account.js) stays: the game keeps sending the old one,
        // and gets the new one back, which it then saves and uses.
        if (presented.nameLocked)
            return [200, { xuid: presented.xuid, gamertag: presented.gamertag }];
        // resume; a different name is a rename when it is free
        if (wanted && wanted.toLowerCase() !== presented.gamertag.toLowerCase() && offensiveGamertag(wanted))
            throw new HttpError(400, 'invalid', NOT_ALLOWED);
        if (wanted && wanted.toLowerCase() !== presented.gamertag.toLowerCase() && GAMERTAG.test(wanted) &&
            !byName.has(wanted.toLowerCase())) {
            byName.delete(presented.gamertag.toLowerCase());
            presented.gamertag = wanted;
            byName.set(wanted.toLowerCase(), presented);
            saveAccounts();
        }
        return [200, { xuid: presented.xuid, gamertag: presented.gamertag }];
    }
    if (!GAMERTAG.test(wanted))
        throw new HttpError(400, 'invalid', 'Gamertags are 1-15 letters, digits or spaces.');
    if (offensiveGamertag(wanted))
        throw new HttpError(400, 'invalid', NOT_ALLOWED);
    if (byName.has(wanted.toLowerCase()))
        // Halo 3 Reloaded and ODST Reloaded share accounts through a folder on the PC (port/sdk/online/live.c, "accounts
        // shared with the other game"): a player whose name this is has made it in the other game. (128 bytes at most.)
        throw new HttpError(409, 'taken',
            "That gamertag is taken. If it's yours, start the game you made it in once on this PC, then try again.");
    if (!creationAllowed(req.clientIp))
        throw new HttpError(429, 'rate_limited', 'Too many new accounts from this address. Try again later.');
    const token = crypto.randomBytes(36).toString('base64url');
    const told = clientOf(req);
    const account = { xuid: newXuid(), gamertag: wanted, tokenHash: sha256(token), created: new Date().toISOString(),
        port: told ? told.port : 'other' };
    accounts.set(account.xuid, account);
    byToken.set(account.tokenHash, account);
    byName.set(wanted.toLowerCase(), account);
    saveAccounts();
    log('account created', account.xuid, JSON.stringify(account.gamertag), account.port);
    noteClient(account, req);
    return [201, { xuid: account.xuid, gamertag: account.gamertag, token }];
}

const NOTICE_FILE = path.join(DATA_DIR, 'notice.json');
let noticeCache = { mtimeMs: -1, size: -1, data: null };

// Active server-wide announcement/maintenance notice (from DATA_DIR/notice.json, managed via deploy/notice.js).
// Returns { id, title, text, hint, expiresAt } while active, or null when missing/cleared/expired.
function maintenanceNotice() {
    let st;
    try {
        st = fs.statSync(NOTICE_FILE);
    } catch {
        noticeCache = { mtimeMs: -1, size: -1, data: null };
        return null;
    }
    if (st.mtimeMs !== noticeCache.mtimeMs || st.size !== noticeCache.size) {
        let parsed = null;
        try {
            const raw = JSON.parse(fs.readFileSync(NOTICE_FILE, 'utf8'));
            if (raw && typeof raw === 'object') {
                const id = String(raw.id || '').trim().slice(0, 63);
                const text = String(raw.text || '').trim().slice(0, 127);
                const title = String(raw.title || 'Server Notice').trim().slice(0, 63) || 'Server Notice';
                const hint = String(raw.hint || '').trim().slice(0, 63);
                const expiresAt = Number(raw.expiresAt || 0);
                if (id && text)
                    parsed = { id, title, text, hint, expiresAt: Number.isFinite(expiresAt) ? expiresAt : 0 };
            }
        } catch { /* ignore malformed notice.json */ }
        noticeCache = { mtimeMs: st.mtimeMs, size: st.size, data: parsed };
    }
    const n = noticeCache.data;
    if (!n)
        return null;
    if (n.expiresAt > 0 && now() >= n.expiresAt)
        return null;
    return { id: n.id, title: n.title, text: n.text, ...(n.hint ? { hint: n.hint } : {}), ...(n.expiresAt > 0 ? { expiresAt: n.expiresAt } : {}) };
}

// One live Service Record announcement and one optional successor. Resolve both on read, so the same boundaries
// apply to storage and heartbeats even if a start or expiry passed while the server was down.
const MOTD_FILE = path.join(DATA_DIR, 'motd.json');
const MANAGER_ROUTE = /^\/admin\/v1\/(motd|login|logout|password)$/;
let motd = { current: null, scheduled: null, revision: 'empty' };
try {
    const saved = JSON.parse(fs.readFileSync(MOTD_FILE, 'utf8'));
    if (typeof saved?.revision !== 'string') invalidMotd('Missing revision.');
    for (const item of [saved.current, saved.scheduled]) {
        if (item === null) continue;
        if (!Number.isSafeInteger(item?.startsAt) || !Number.isSafeInteger(item.expiresAt) ||
            typeof item.title !== 'string' || typeof item.body !== 'string' || (item.image && !validMotdImage(item.image)))
            invalidMotd('Invalid stored announcement.');
    }
    motd = saved;
} catch (e) {
    // Corrupt optional content must not stop online play. The next successful publication replaces it.
    if (e.code !== 'ENOENT') log('Ignoring invalid motd.json:', e.message);
}

function motdAt(time) {
    let { current, scheduled } = motd;
    if (scheduled && time >= scheduled.startsAt) {
        current = scheduled;
        scheduled = null;
    }
    if (current && current.expiresAt && time >= current.expiresAt)
        current = null;
    if (current?.broadcast?.expiresAt && time >= current.broadcast.expiresAt)
        current = { ...current, broadcast: null };
    return { current, scheduled };
}

function activeNotice(current = motdAt(now()).current) {
    // The operator's maintenance warning always takes precedence. The editor cannot change or clear it.
    return maintenanceNotice() || current?.broadcast || null;
}

// Sessions survive a browser restart, but not a game server restart. The browser gets an opaque, HttpOnly
// cookie. A separate per-session value on writes also guards against a stale tab publishing as a new user.
const managerSessions = new Map();
const MANAGER_LIFETIME = 7 * 24 * 60 * 60;
const managerFailures = new Map();
let failureWindow = 0, failedChecks = 0, checkingPassword = false;

function managerCookie(req) {
    // This exception applies only to explicitly allowed loopback origins in a development deployment.
    return /^http:\/\/(?:localhost|127\.0\.0\.1)(?::\d+)?$/.test(req.headers.origin || '')
        ? 'h3_motd_local' : '__Host-h3_motd';
}

function setManagerCookie(req, res, token) {
    const name = managerCookie(req);
    res.setHeader('Set-Cookie', name + '=' + token + '; Path=/; HttpOnly; SameSite=Strict; Max-Age=' +
        (token ? MANAGER_LIFETIME : 0) + (name.startsWith('__Host-') ? '; Secure' : ''));
}

function managerSessionId(req) {
    const prefix = managerCookie(req) + '=';
    const cookie = (req.headers.cookie || '').split(';').map((s) => s.trim()).find((s) => s.startsWith(prefix));
    return cookie && sha256(cookie.slice(prefix.length));
}

function beginManagerSession(req, res, email, entry) {
    const time = now();
    managerSessions.delete(managerSessionId(req));
    const mine = [];
    for (const [id, s] of managerSessions) {
        if (s.expires <= time || (s.email === email && s.salt !== entry.salt)) managerSessions.delete(id);
        else if (s.email === email) mine.push(id);
    }
    if (mine.length >= 5) managerSessions.delete(mine[0]);
    const token = crypto.randomBytes(32).toString('base64url');
    const session = { email, salt: entry.salt, csrf: crypto.randomBytes(24).toString('base64url'),
        expires: time + MANAGER_LIFETIME * 1000 };
    managerSessions.set(sha256(token), session);
    setManagerCookie(req, res, token);
    return session;
}

function requireManager(req) {
    const id = managerSessionId(req);
    const session = managerSessions.get(id);
    if (!session || session.expires <= now() || managerAccounts()[session.email]?.salt !== session.salt) {
        managerSessions.delete(id);
        throw new HttpError(401, 'signed_out', 'Please sign in again.');
    }
    if (req.method === 'POST' && req.headers['x-motd-csrf'] !== session.csrf)
        throw new HttpError(403, 'session_changed', 'Your sign-in has changed. Reload the editor before continuing.');
    return session;
}

async function checkManagerPassword(req, res, input, current) {
    const email = current ? current.email : managerEmail(input.email);
    const password = input.password;
    const invalid = current ? new HttpError(400, 'wrong_password', 'Check your current password.') :
        new HttpError(401, 'invalid_login', 'Check your email and password.');
    if (!email || typeof password !== 'string' || !password || password.length > 256) throw invalid;
    if (current && (typeof input.newPassword !== 'string' || [...input.newPassword].length < 15 ||
            input.newPassword.length > 256 || !input.newPassword.trim() || input.newPassword === password))
        throw new HttpError(400, 'invalid_password', 'Choose a different password with 15 to 256 characters.');

    // Limit expensive operations independently of forwarded client IPs. Unknown accounts incur the same work.
    if (now() - failureWindow >= 60000) {
        managerFailures.clear();
        failureWindow = now();
        failedChecks = 0;
    }
    const failures = managerFailures.get(email) || 0;
    if (checkingPassword || failedChecks >= 20 || failures >= 5) {
        const wait = checkingPassword ? 2 : Math.max(1, Math.ceil((failureWindow + 60000 - now()) / 1000));
        res.setHeader('Retry-After', wait);
        throw new HttpError(429, 'try_later', 'Please try again in ' + wait + ' seconds.');
    }
    checkingPassword = true;
    try {
        const entry = managerAccounts()[email];
        const hash = await managerScrypt(password, entry?.salt || '0'.repeat(32), 32, managerCost);
        if (!entry || !crypto.timingSafeEqual(hash, Buffer.from(entry.hash, 'hex'))) {
            managerFailures.set(email, failures + 1);
            failedChecks++;
            throw invalid;
        }
        managerFailures.delete(email);
        const replacement = current ? await managerPassword(input.newPassword) : entry;
        if (current) requireManager(req); // logout, reset or revocation while the hash ran
        if (current ? !updateManager(email, entry, replacement) : managerAccounts()[email]?.salt !== entry.salt)
            throw new HttpError(401, 'signed_out', 'This account changed. Please sign in again.');
        return beginManagerSession(req, res, email, replacement);
    } finally {
        checkingPassword = false;
    }
}

async function routeManager(req, res, input) {
    if (req.managerAction === 'login')
        return routeMotd(await checkManagerPassword(req, res, input, null));
    const session = requireManager(req);
    if (req.managerAction === 'logout') {
        managerSessions.delete(managerSessionId(req));
        setManagerCookie(req, res, '');
        return [200, { signedOut: true }];
    }
    if (req.managerAction === 'password')
        return routeMotd(await checkManagerPassword(req, res, input, session));
    return routeMotd(session, req.method === 'POST' ? input : null);
}

function invalidMotd(detail) {
    throw new HttpError(400, 'invalid_motd', detail);
}

// draw_string.cpp consumes CR as a line break and skips LF. In k_unicode_escape_table, || is a literal pipe.
function motdPayload(title, body) {
    return Buffer.from((title + '\n' + body).replace(/\n/g, '\r').replace(/\|/g, '||'));
}

function motdText(value, field, limit, multiline = false) {
    if (typeof value !== 'string' || !value.trim())
        invalidMotd(field + ' is required.');
    const text = value.trim().replace(/\r\n?/g, '\n');
    // Both game renderers take one 16-bit character per code point. Private-use characters control UI formatting.
    if (/[<\x00-\x09\x0b-\x1f\x7f-\x9f\u2028\u2029\ud800-\uf8ff]/.test(text) || (!multiline && text.includes('\n')))
        invalidMotd(field + ' must be plain text without markup, control characters or emoji.');
    if (Buffer.byteLength(text) > limit)
        invalidMotd(field + ' exceeds ' + limit + ' UTF-8 bytes.');
    return text;
}

// The Service Record uses a 0xf000-byte downloader. Accept only the baseline, 3-channel JPEG size produced by
// the editor. Walk segment boundaries rather than looking for dimensions inside arbitrary metadata.
function validMotdImage(data) {
    if (typeof data !== 'string' || data.length > 81920) return false;
    const jpg = Buffer.from(data, 'base64');
    if (jpg.length < 4 || jpg.toString('base64') !== data || jpg.readUInt16BE(0) !== 0xffd8 ||
        jpg.readUInt16BE(jpg.length - 2) !== 0xffd9) return false;
    let frame = false, quant = false, huffman = false;
    for (let pos = 2; pos + 4 <= jpg.length;) {
        if (jpg[pos++] !== 0xff) return false;
        const marker = jpg[pos++];
        const len = jpg.readUInt16BE(pos);
        if (len < 2 || pos + len >= jpg.length - 2) return false;
        if (marker === 0xc0) {
            if (frame || len !== 17 || jpg[pos + 2] !== 8 || jpg.readUInt16BE(pos + 3) !== 190 ||
                jpg.readUInt16BE(pos + 5) !== 476 || jpg[pos + 7] !== 3) return false;
            frame = true;
        } else if (marker === 0xdb) {
            quant = true;
        } else if (marker === 0xc4) {
            huffman = true;
        } else if (marker === 0xda) {
            if (!frame || !quant || !huffman || len !== 12 || jpg[pos + 2] !== 3) return false;
            for (let i = pos + len; i < jpg.length - 2; i++) {
                if (jpg[i] !== 0xff) continue;
                const next = jpg[++i];
                if (next !== 0 && (next < 0xd0 || next > 0xd7)) return false;
            }
            return true;
        } else if (marker !== 0xdd && marker !== 0xfe && (marker < 0xe0 || marker > 0xef)) {
            return false;
        }
        pos += len;
    }
    return false;
}

function makeMotd(input, manager, time) {
    const title = motdText(input.title, 'Title', 63);
    const body = motdText(input.body, 'Message', 511, true);
    if (input.startupPopup !== undefined && typeof input.startupPopup !== 'boolean')
        invalidMotd('Choose whether to show the message at startup.');
    if (input.startupPopup && body.split('\n').length > 6)
        invalidMotd('Use at most six lines for the startup popup. Text wraps automatically.');
    if (motdPayload(title, body).length > 511)
        invalidMotd('The title and message together must fit in 511 UTF-8 bytes, including the line break.');
    const image = input.image ?? null;
    if (image !== null && !validMotdImage(image))
        invalidMotd('Use a 476 × 190 baseline JPEG up to 60 KiB.');
    const scheduled = input.action === 'schedule';
    const startsAt = scheduled ? input.startsAt : time;
    const expiresAt = input.expiresAt ?? 0;
    if (!Number.isSafeInteger(startsAt) || startsAt > 8640000000000000 ||
        (scheduled && startsAt <= time) || (!scheduled && input.startsAt))
        invalidMotd('Choose a start time in the future or publish now.');
    if (!Number.isSafeInteger(expiresAt) || expiresAt > 8640000000000000 || (expiresAt && expiresAt <= startsAt))
        invalidMotd('Expiry must be after the start time.');
    let broadcast = null;
    if (input.broadcast != null) {
        const { text, hint, minutes } = input.broadcast;
        if (!Number.isInteger(minutes) || minutes < 0 || minutes > 10080)
            invalidMotd('Use a broadcast duration of 1 to 10080 minutes, or 0 for the life of the MOTD.');
        const end = minutes ? startsAt + minutes * 60000 : expiresAt;
        broadcast = { id: 'motd-' + crypto.randomUUID(), title, text: motdText(text, 'Broadcast', 127),
            ...(hint ? { hint: motdText(hint, 'Hint', 63) } : {}),
            ...(end ? { expiresAt: expiresAt ? Math.min(end, expiresAt) : end } : {}) };
    }
    return { title, body, image, startsAt, expiresAt, startupPopup: input.startupPopup === true, broadcast, manager, updatedAt: time };
}

// A stale tab must not clear a successor that has since gone live, even if nobody wrote to the file.
function motdRevision({ current, scheduled }) {
    return [motd.revision, current?.startsAt, current?.broadcast?.id, scheduled?.startsAt].join('.');
}

function routeMotd(session, input) {
    const manager = session.email;
    const time = now();
    const state = motdAt(time);
    if (input) {
        if (input.revision !== motdRevision(state))
            throw new HttpError(409, 'conflict', 'The announcement changed. Refresh and review it before saving.');
        switch (input.action) {
        case 'publish': state.current = makeMotd(input, manager, time); break;
        case 'schedule': state.scheduled = makeMotd(input, manager, time); break;
        case 'clear': state.current = null; break;
        case 'cancel': state.scheduled = null; break;
        case 'stop':
            if (!state.current?.broadcast) invalidMotd('There is no broadcast to stop.');
            state.current = { ...state.current, broadcast: null };
            break;
        default: invalidMotd('Unknown announcement action.');
        }
        const next = { ...state, revision: crypto.randomUUID() };
        fs.writeFileSync(MOTD_FILE + '.tmp', JSON.stringify(next) + '\n', { mode: 0o600 });
        fs.renameSync(MOTD_FILE + '.tmp', MOTD_FILE);
        motd = next;
        log('motd', manager, input.action, next.revision);
    }
    return [200, { ...state, revision: motdRevision(state), manager, csrf: session.csrf, serverTime: time,
        maintenance: !!maintenanceNotice() }];
}

// What a player is doing, as their game says with each heartbeat ("activity": {"text": "FFA Slayer on Construct",
// "matchSeconds": 264, "look": "1ff546e26..."}), for their friends' lobbies: the text (one line, at most ACTIVITY_MAX characters) and, in a
// match, when it started (kept while the text stays the same, so the friends' match clocks do not jump with each
// heartbeat's rounding). A game without it sends none: its friends see only online / in a match.
const ACTIVITY_MAX = 48;
function playerActivity(activity, before) {
    if (!activity || typeof activity !== 'object' || typeof activity.text !== 'string')
        return {};
    const text = activity.text.replace(/[\u0000-\u001f\u007f-\u009f\u2028\u2029]/g, ' ').replace(/\s+/g, ' ').trim()
        .slice(0, ACTIVITY_MAX);
    if (!text)
        return {};
    // how their nameplate looks (colour, emblem, rank), opaque to the server: letters and digits only
    const look = typeof activity.look === 'string' && /^[0-9A-Za-z]{1,79}$/.test(activity.look) ? activity.look : null;
    const seconds = activity.matchSeconds;
    if (typeof seconds !== 'number' || !Number.isFinite(seconds) || seconds < 0 || seconds > 86400)
        return { activity: text, look };
    const started = now() - Math.floor(seconds) * 1000;
    const kept = before && before.activity === text && before.matchStarted &&
        Math.abs(before.matchStarted - started) < 10000;
    return { activity: text, look, matchStarted: kept ? before.matchStarted : started };
}

// Count the game reported by the heartbeat. Other authenticated requests can
// change clientByXuid, and guests have no account entry there at all.
function onlinePlayers() {
    return [...players.values()].filter((p) => {
        if (!online(p.xuid) || isBotXuid(p.xuid))
            return false;
        if (!p.sponsor)
            return true;
        const sponsor = players.get(p.sponsor);
        return sponsor && online(p.sponsor) && sponsor.machineId === p.machineId && sponsor.title === p.title;
    });
}

function routePlayers(req, body) {
    const xuid = upper(body.xuid || '');
    const machineId = upper(body.machineId || '');
    if (!HEX16.test(xuid) || !HEX16.test(machineId))
        throw new HttpError(400, 'invalid', 'xuid and machineId are required.');
    const account = authAccount(req, false);
    const guest = guestNumber(xuid);
    let title = req.title;
    if (guest === 0) {
        if (!account || account.xuid !== xuid)
            throw new HttpError(401, 'unauthorized', 'Sign in again.');
    } else {
        // a guest: its sponsor must be online from the same console
        const sponsor = players.get(sponsorOf(xuid));
        if (!sponsor || sponsor.machineId !== machineId || !online(sponsor.xuid))
            throw new HttpError(403, 'forbidden', 'The guest\'s sponsor is not signed in on this console.');
        title = sponsor.title;
    }
    if (body.newInstance === true) {
        // a new run of this console: what an earlier run left behind goes
        for (const [sid, s] of sessions)
            if (s.hostXuid === xuid)
                deleteSession(sid, 'host restarted');
    }
    const gamertag = guest === 0 ? account.gamertag : String(body.gamertag || '').slice(0, 31);
    players.set(xuid, {
        xuid, gamertag, machineId, title, mac: upper(body.macAddress || ''), lastSeen: now(),
        sponsor: guest === 0 ? null : sponsorOf(xuid), ip: plainIp(req.clientIp),
        ...(guest === 0 ? playerActivity(body.activity, players.get(xuid)) : {}),
    });
    if (guest !== 0) return [200, {}];
    const time = now();
    const { current, scheduled } = motdAt(time);
    const notice = activeNotice(current);
    const reply = notice ? { notice } : {};
    // Old clients have a 1 KiB response buffer. Only a new, explicitly capable Halo 3 client gets the larger
    // reply, once at registration. Send one consistent snapshot of the copy and art, independent of the
    // Service Record's ten-minute cache. Base64 keeps actual line breaks intact in the game's small JSON reader.
    if (req.title === TITLE && body.newInstance === true && body.startupMotd === true && current?.startupPopup === true) {
        const until = Math.min(current.expiresAt || Infinity, scheduled?.startsAt || Infinity);
        reply.startupMotd = {
            title: current.title,
            body64: Buffer.from(current.body).toString('base64'),
            ...(current.image ? { image: current.image } : {}),
            ...(current.broadcast ? { broadcastId: current.broadcast.id } : {}),
            ...(Number.isFinite(until) ? { validForMs: Math.min(until - time, 0x7fffffff) } : {}),
        };
    }
    return [200, reply];
}

function relayTicket(xuid) {
    const expires = Math.floor(now() / 1000) + TICKET_TTL_S;
    const payload = `${xuid}.${expires}`;
    const mac = crypto.createHmac('sha256', ticketKey).update(payload).digest('base64url').slice(0, 32);
    return `rt.${payload}.${mac}`;
}

function checkTicket(ticket, xuid) {
    const m = /^rt\.([0-9A-F]{16})\.(\d+)\.([A-Za-z0-9_-]{32})$/.exec(ticket);
    if (!m || m[1] !== xuid || +m[2] < now() / 1000)
        return false;
    const want = crypto.createHmac('sha256', ticketKey).update(`${m[1]}.${m[2]}`).digest('base64url').slice(0, 32);
    return crypto.timingSafeEqual(Buffer.from(want), Buffer.from(m[3]));
}

function routeRelayTicket(req) {
    const account = authAccount(req);
    return [200, { ticket: relayTicket(account.xuid), ttlSeconds: TICKET_TTL_S }];
}

// ---- sessions ----

function propsMap(list, map = new Map()) {
    if (Array.isArray(list))
        for (const p of list)
            if (p && HEX8.test(p.id || ''))
                map.set(upper(p.id), { id: upper(p.id), type: p.type, value: p.value });
    return map;
}

function filled(s) {
    let pub = 0, priv = 0;
    for (const isPrivate of s.members.values())
        isPrivate ? priv++ : pub++;
    return { pub, priv };
}

function summary(s) {
    const f = filled(s);
    return {
        sessionId: s.sid, xnaddr: s.xnaddr, xnkey: s.xnkey,
        openPublicSlots: Math.max(0, s.publicSlots - f.pub), openPrivateSlots: Math.max(0, s.privateSlots - f.priv),
        filledPublicSlots: f.pub, filledPrivateSlots: f.priv,
    };
}

function full(s) {
    return {
        ...summary(s), hostXuid: s.hostXuid, flags: s.flags, state: s.state,
        members: [...s.members].map(([xuid, isPrivate]) => ({ xuid, private: isPrivate })),
        properties: [...s.properties.values()], contexts: [...s.contexts.values()],
    };
}

function deleteSession(sid, why) {
    if (sessions.delete(sid) && VERBOSE)
        log('session', sid, 'removed:', why);
}

function hostFields(s, body) {
    if (typeof body.xnaddr !== 'string' || Buffer.from(body.xnaddr, 'base64').length !== 36 ||
        typeof body.xnkey !== 'string' || Buffer.from(body.xnkey, 'base64').length !== 16)
        throw new HttpError(400, 'invalid', 'xnaddr and xnkey are required.');
    s.xnaddr = body.xnaddr;
    s.xnkey = body.xnkey;
    s.hostAddress = String(body.hostAddress || '');
    s.port = +body.port || 0;
    s.macAddress = upper(body.macAddress || '');
}

function routeCreate(req, body) {
    const account = authAccount(req);
    const sid = upper(body.sessionId || '');
    if (!HEX16.test(sid))
        throw new HttpError(400, 'invalid', 'sessionId is required.');
    const hostXuid = upper(body.hostXuid || account.xuid);
    if (hostXuid !== account.xuid && sponsorOf(hostXuid) !== account.xuid)
        throw new HttpError(403, 'forbidden', 'Not your session.');
    const s = {
        sid, title: req.title || TITLE, ownerXuid: account.xuid, hostXuid, flags: +body.flags || 0,
        publicSlots: Math.min(32, Math.max(0, +body.publicSlots || 0)),
        privateSlots: Math.min(32, Math.max(0, +body.privateSlots || 0)),
        members: new Map(), properties: propsMap(body.properties), contexts: propsMap(body.contexts),
        qosEnabled: false, state: 'lobby', created: now(),
    };
    hostFields(s, body);
    sessions.set(sid, s); // a session with this id from an earlier run is replaced
    if (s.title === TITLE) // only Halo 3's matches count towards statistics and careers
        matchPlayers(sid, [hostXuid, account.xuid], [hostXuid, account.xuid]);
    if (VERBOSE)
        log('session', sid, 'created by', account.gamertag, 'flags', s.flags, 'slots', s.publicSlots);
    return [200, {}];
}

function sessionFor(sid) {
    const s = sessions.get(sid);
    if (!s)
        throw new HttpError(404, 'not_found', 'No such session.');
    return s;
}

function requireHost(account, s) {
    if (account.xuid !== s.hostXuid && account.xuid !== s.ownerXuid && !s.members.has(account.xuid))
        throw new HttpError(403, 'forbidden', 'Not your session.');
}

// ---------------------------------------------------------------------------------------------------------------
// statistics: the property the game writes -> [the column it reads back, how a match's value joins the stored one,
// lowest and highest value accepted]. From the game's own tables (network_leaderboard.cpp, online_statistics_xenon.cpp).
const GLOBAL_STATS = {
    '10000006': [4, 'sum', 0, 10], // EXP earned
    '10000007': [5, 'sum', 0, 10], // EXP lost for quitting
    '10000008': [7, 'max', 1, 50], // highest skill
    '10000009': [10, 'sum', 0, 1], // ranked games: played, completed, won
    '1000000A': [9, 'sum', 0, 1],
    '1000000B': [11, 'sum', 0, 1],
    '1000000C': [13, 'sum', 0, 1], // social games: played, completed, won
    '1000000D': [12, 'sum', 0, 1],
    '1000000E': [14, 'sum', 0, 1],
    '10000012': [6, 'first', 1, 0xffffffff], // date of the first and of the latest game
    '10000013': [8, 'last', 1, 0xffffffff],
};
const CUSTOM_STATS = { '10000010': [1, 'sum', 0, 1], '10000011': [3, 'sum', 0, 1] }; // custom games: completed, won
const PLAYLIST_STATS = { // one view per playlist: skill, then games played, completed, won
    '10000016': [4, 'last', 1, 50], '10000003': [2, 'sum', 0, 1], '10000004': [1, 'sum', 0, 1], '10000005': [3, 'sum', 0, 1],
    // Title Update 2 (12070) games also write the playlist's own EXP, earned and lost for quitting, like the global
    // 10000006/10000007; TU2 shows a rank per playlist from them. TU0 games never send these.
    '10000050': [5, 'sum', 0, 10], '10000051': [6, 'sum', 0, 10],
};
const STATS_REPEAT_MS = 60000;

function statRules(viewId) {
    if (viewId === 1)
        return GLOBAL_STATS;
    if (viewId === 3)
        return CUSTOM_STATS;
    if (viewId >= 2 && viewId <= 0x22)
        return PLAYLIST_STATS;
    return null; // 0xFFFExxxx / 0xFFFFxxxx hold the TrueSkill numbers Live worked out itself: not kept
}

function statView(v) {
    const viewId = v ? Number(v.viewId) : NaN;
    const properties = new Map();
    for (const p of (v && Array.isArray(v.properties) ? v.properties : []).slice(0, 64))
        if (p && typeof p.value === 'number' && Number.isFinite(p.value))
            properties.set(upper(p.id), Math.trunc(p.value));
    return { viewId, properties };
}

// Every machine in a match writes every player's numbers, twice: at the start (a game played, and the quit penalty
// up front) and at the end for those who stayed (a game completed, EXP for the winners, no penalty). So a write
// replaces what the same match wrote for that player before; only what was there before the match is added to.
function writeStats(session, xuid, body) {
    const views = (Array.isArray(body.views) ? body.views : []).slice(0, 16).map(statView)
        .filter((v) => statRules(v.viewId));
    if (!views.length)
        return;
    const global = views.find((v) => v.viewId === 1);
    const opening = !!global && !(global.properties.get('1000000A') > 0) && !(global.properties.get('1000000D') > 0);
    const t = now();
    session.touched = t;
    // A matchmaking match is numbered when its opening results come (every machine sends them within moments of each
    // other; the next match's come after this one's closing results, or a whole match later), and a player's record
    // belongs to one numbered match: so a player who quit one match starts afresh in the next, and a late result never
    // opens a match of its own. Custom games send no opening results: there a result more than STATS_REPEAT_MS after
    // the last one is another game.
    if (global) {
        if (!session.matchNo || (opening && (session.ended || t - (session.opened || 0) > STATS_REPEAT_MS))) {
            session.matchNo = (session.matchNo || 0) + 1;
            session.ended = false;
        }
        if (opening)
            session.opened = t;
        else
            session.ended = true;
    }
    let match = session.stats.get(xuid);
    if (!match || (global ? match.matchNo !== session.matchNo
            : match.closed && t - match.closed > STATS_REPEAT_MS)) {
        match = { before: {}, closed: 0, matchNo: global ? session.matchNo : 0 }; // the next match played here
        session.stats.set(xuid, match);
    }
    if (!opening && !match.closed)
        match.closed = t;
    let mine = stats.get(xuid);
    if (!mine)
        stats.set(xuid, mine = {});
    const was = JSON.stringify(mine);
    for (const v of views) {
        if (!(v.viewId in match.before))
            match.before[v.viewId] = { ...mine[v.viewId] };
        const columns = { ...match.before[v.viewId] };
        for (const [id, value] of v.properties) {
            const rule = statRules(v.viewId)[id];
            if (!rule)
                continue;
            const [column, how, lowest, highest] = rule;
            const old = columns[column];
            if (how === 'sum')
                columns[column] = (old || 0) + Math.min(highest, Math.max(lowest, value));
            else if (value < lowest || value > highest)
                continue;
            else if (how === 'max')
                columns[column] = Math.max(old || 0, value);
            else if (how === 'last' || !old)
                columns[column] = value;
        }
        // A game before Title Update 2 (11855) writes its EXP only to the global view; TU2 also writes it to the
        // playlist's (10000050/10000051), from the same numbers. Count it there too, so a player who moves to TU2
        // keeps the rank in each playlist that those games earned.
        if (statRules(v.viewId) === PLAYLIST_STATS && global && !v.properties.has('10000050')) {
            for (const [from, to] of [['10000006', '10000050'], ['10000007', '10000051']]) {
                const [column, , lowest, highest] = PLAYLIST_STATS[to];
                if (global.properties.has(from))
                    columns[column] = (columns[column] || 0)
                        + Math.min(highest, Math.max(lowest, global.properties.get(from)));
            }
        }
        mine[v.viewId] = columns;
    }
    if (match.idle) // another machine's copy of a match this player sat out: still nothing earned from it
        withholdCredit(match, mine);
    noteSkillResult(session, xuid, match, mine, body, views, opening);
    saveStats();
    if (JSON.stringify(mine) !== was) // every machine sends the same numbers: say it once
        log('stats', accounts.has(xuid) ? JSON.stringify(accounts.get(xuid).gamertag) : 'bot ' + xuid,
            opening ? 'started a match:' : 'finished a match:',
            'exp', (mine[1] || {})[4] || 0, 'penalty', (mine[1] || {})[5] || 0);
}

// A matchmaking player who did nothing all match (no kill, assist, score or medal: left idle, or losing on purpose to
// push their skill down) earns nothing from it and moves nobody's rating: their EXP and wins for it go back to what
// they were before it, they keep their rating from before it, and the match is rated as if they were not in it, so
// their teammates are rated as the player short they were. Games played, completed and the quit penalty still count.
// Known only from the game result (the carnage report), which comes just after the closing writes: the match is then
// rated again. Columns: global EXP earned, ranked won, social won; the playlist's won and EXP.
const NO_CREDIT = new Map([[GLOBAL_STATS, [4, 11, 14]], [PLAYLIST_STATS, [3, 5]]]);
const IDLE_RESULT_MS = 10 * 60000; // a game result belongs to the match whose closing writes came this recently
function withholdCredit(match, mine) {
    for (const [viewId, before] of Object.entries(match.before)) {
        const columns = NO_CREDIT.get(statRules(Number(viewId)));
        if (!columns || !mine[viewId])
            continue;
        for (const column of columns)
            if (before[column] === undefined)
                delete mine[viewId][column];
            else
                mine[viewId][column] = before[column];
    }
}

const didNothing = (p) => !p.kills && !p.assists && p.score <= 0 && !Object.keys(p.medals).length;
function noteIdlePlayers(players, t) {
    for (const p of players) {
        if (!didNothing(p))
            continue;
        for (const m of matches.values()) {
            const rec = m.stats && m.stats.get(p.xuid);
            if (!rec || rec.idle || !rec.skill || !rec.skill.finished || rec.matchNo !== m.matchNo || !rec.closed ||
                t - rec.closed > IDLE_RESULT_MS)
                continue; // not a matchmaking match this player has just finished
            rec.idle = true;
            const mine = stats.get(p.xuid);
            if (mine)
                withholdCredit(rec, mine);
            rateMatch(m, p.xuid);
            saveStats();
            log('idle:', JSON.stringify(accounts.get(p.xuid).gamertag),
                'did nothing all match (no kill, assist, score or medal): no EXP, win or rating from it');
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Skill. The game shows max(the level its games won give, the level its TrueSkill rating gives), and games won stop
// at level 5 (9 wins: the network configuration's thresholds). Above that, the rating did it: Xbox Live worked out
// each player's TrueSkill (mu, sigma) per playlist from every match's result, and the game reads it back from
// view 0xFFFF00xx (ranked) or 0xFFFE00xx (social), columns 63 (mu) and 64 (sigma), as level = 8.33 * (mu - k * sigma).
// This does Live's part. The game's scale: a new player is mu 3, sigma 1.
//
// What the game writes for it (network_leaderboard.cpp): with each player's numbers, view 0xFFFF0000 holds their
// place (relative score: higher is better, teammates share it), team and update weight (1-100); and once per match,
// for no player (xuid 0), the playlist's TrueSkill settings: beta, tau and the chance of a draw.
const SKILL_WRITE_VIEW = 0xFFFF0000;
const P_RELATIVE_SCORE = '1000800A', P_TEAM = '1000800B', P_UPDATE_WEIGHT = '1000800D';
const P_BETA = '3000800E', P_TAU = '3000800F', P_DRAW = '10008010';
const MU_COLUMN = 63, SIGMA_COLUMN = 64;
const SKILL_START = { mu: 3, sigma: 1 };
const SKILL_DEFAULTS = { beta: 0.5, tau: 0.01, draw: 0.1 }; // Live's defaults on the game's scale (25/6, 25/300 at mu 25)
const SKILL_SETTLE_MS = +(process.env.SKILL_SETTLE_MS || 10000); // after a match's last result: each machine sends its results one by one, up to 5 s each

const isSkillView = (viewId) => viewId > 0xFFFE0000 && viewId <= 0xFFFF0020 && (viewId & 0xFFFF) >= 1 &&
    (viewId & 0xFFFF) <= 0x20;

// the playlist's rating view for a playlist view: XLAST index 0 is view 2 and index n is view n + 3, except that
// indexes 20 and 30 swap theirs (0x21 and 0x17: online_statistics_xenon.cpp); its ratings are 0xFFFx0000 + index + 1
function skillViewOf(playlistView, ranked) {
    const xlast = playlistView === 2 ? 0 : playlistView === 0x21 ? 20 : playlistView === 0x17 ? 30 : playlistView - 3;
    return (ranked ? 0xFFFF0000 : 0xFFFE0000) + xlast + 1;
}

function rawProperties(body, viewId) {
    const v = (Array.isArray(body.views) ? body.views : []).find((x) => x && Number(x.viewId) === viewId);
    const out = new Map();
    for (const p of (v && Array.isArray(v.properties) ? v.properties : []).slice(0, 16))
        if (p && typeof p.value === 'number' && Number.isFinite(p.value))
            out.set(upper(p.id), p.value);
    return out;
}

// the playlist's settings, from the host's write for no player
function noteSkillSettings(session, body) {
    const p = rawProperties(body, SKILL_WRITE_VIEW);
    const beta = p.get(P_BETA), tau = p.get(P_TAU), draw = p.get(P_DRAW);
    if (beta > 0.05 && beta < 5 && tau >= 0 && tau < 0.5)
        session.skillSettings = { beta, tau, draw: draw >= 0 && draw < 100 ? draw / 100 : SKILL_DEFAULTS.draw };
}

function noteSkillResult(session, xuid, match, mine, body, views, opening) {
    const p = rawProperties(body, SKILL_WRITE_VIEW);
    const playlist = views.find((v) => statRules(v.viewId) === PLAYLIST_STATS);
    const global = views.find((v) => v.viewId === 1);
    if (!playlist || !global || !p.has(P_TEAM))
        return;
    const view = skillViewOf(playlist.viewId, global.properties.get('10000009') > 0);
    if (!(view in match.before))
        match.before[view] = { ...mine[view] };
    // Rated with the result this player's last write gave, as Live was: a player who left before the end keeps the
    // opening one (relative score 0, the bottom place, and their team), since the closing writes leave them out.
    const weight = Math.min(100, Math.max(1, Math.trunc(p.has(P_UPDATE_WEIGHT) ? p.get(P_UPDATE_WEIGHT) : 100)));
    match.skill = { view, team: Math.trunc(p.get(P_TEAM)), weight, score: Math.trunc(p.get(P_RELATIVE_SCORE) || 0),
        finished: !opening };
    if (!opening) {
        // Rated as soon as everyone who started this match has a closing result, so the game's read of the new
        // rating straight after the match finds it; while someone has none (they left, or their machine is still
        // sending), once the results stop coming. Every later copy of a result rates it again from the same start.
        clearTimeout(session.skillTimer);
        session.skillXuid = xuid;
        session.skillTimer = null;
        let all = true;
        for (const rec of session.stats.values())
            if (rec.skill && rec.skill.view === view && rec.matchNo === match.matchNo && !rec.skill.finished)
                all = false;
        if (all)
            rateMatch(session, xuid);
        else
            session.skillTimer = setTimeout(() => { session.skillTimer = null; rateMatch(session, xuid); },
                SKILL_SETTLE_MS);
    }
}

// The game reads ratings straight after a match: a match still waiting on results is rated now with what it has
// (and again when the rest come).
function rateWaitingMatches(xuids) {
    for (const m of matches.values())
        if (m.skillTimer && m.stats && xuids.some((x) => {
            const rec = m.stats.get(x);
            return rec && rec.skill && rec.matchNo === m.matchNo;
        }))
            rateMatch(m, m.skillXuid);
}

const normPdf = (x) => Math.exp(-x * x / 2) / Math.sqrt(2 * Math.PI);
// Mills' ratio Φ(-z) / φ(z), to full double precision and without underflow however far out z is: the
// series for Φ near the middle, the continued fraction z + 1/(z + 2/(z + 3/(z + ...))) further out
function mills(z) {
    if (z < -3) // Φ(-z) is all but 1 here
        return 1 / normPdf(z) - mills(-z);
    if (z < 3) {
        let term = z, sum = z;
        for (let k = 1; k < 200 && Math.abs(term) > 1e-17 * Math.abs(sum); k++)
            sum += term *= z * z / (2 * k + 1);
        return (0.5 - normPdf(z) * sum) / normPdf(z);
    }
    let r = 0;
    for (let k = 400; k >= 1; k--)
        r = k / (z + r);
    return 1 / (z + r);
}
const normCdf = (x) => x < 0 ? normPdf(x) * mills(-x) : 1 - normPdf(x) * mills(x);
function normInv(p) {
    let lo = -40, hi = 40;
    for (let i = 0; i < 200; i++) {
        const mid = (lo + hi) / 2;
        if (normCdf(mid) < p)
            lo = mid;
        else
            hi = mid;
    }
    return (lo + hi) / 2;
}
// TrueSkill's corrections for one side winning (t: the gap in its favour, e: the draw margin), and for a draw;
// worked through Mills' ratio so that a result the ratings call all but impossible still comes out right
const vWin = (t, e) => 1 / mills(e - t);
const wWin = (t, e) => { const v = vWin(t, e); return v * (v + t - e); };
function drawParts(t, e) {
    const a = Math.abs(t), p = a - e, q = a + e;
    if (p < 3) { // near the middle: the plain formulas
        const d = normCdf(e - a) - normCdf(-e - a);
        const v = (normPdf(q) - normPdf(p)) / d;
        return { v, w: v * v + (-p * normPdf(p) + q * normPdf(q)) / d };
    }
    const r = Math.exp(-2 * a * e), d = mills(p) - r * mills(q); // both over φ(p)
    const v = (r - 1) / d;
    return { v, w: v * v + (-p + q * r) / d };
}
const vDraw = (t, e) => (t < 0 ? -1 : 1) * drawParts(t, e).v;
const wDraw = (t, e) => drawParts(t, e).w;

// One match, rated with TrueSkill as Herbrich, Minka and Graepel published it: the sides are ranked by place (teams in
// team games, players in free-for-all; a player who left before the end comes last), a side's performance is the sum
// of its players', and the chain of comparisons between neighbouring sides is solved by message passing until it
// settles. The game's update weight then sets what fraction of that update each player gets.
const gauss = (pi, tau) => ({ pi, tau });                 // natural form: precision, precision × mean
const fromMoments = (mu, v) => gauss(1 / v, mu / v);
const mul = (a, b) => gauss(a.pi + b.pi, a.tau + b.tau);
const div = (a, b) => gauss(a.pi - b.pi, a.tau - b.tau);
const meanOf = (g) => g.tau / g.pi;
// a + b or a - b of two independent variables, in natural form (a flat one gives a flat result)
function sumOf(a, b, sign) {
    if (!(a.pi > 0) || !(b.pi > 0))
        return gauss(0, 0);
    return fromMoments(meanOf(a) + sign * meanOf(b), 1 / a.pi + 1 / b.pi);
}

function rateSides(sides, settings) {
    const { beta, tau, draw } = settings;
    sides.sort((a, b) => b.place - a.place);
    for (const side of sides)
        for (const pl of side.players)
            pl.var = pl.sigma * pl.sigma + tau * tau;
    // each side's performance as its players' ratings and the game's luck predict it
    const prior = sides.map((s) => fromMoments(s.players.reduce((t, pl) => t + pl.mu, 0),
        s.players.reduce((t, pl) => t + pl.var + beta * beta, 0)));
    const n = sides.length;
    const toDiff = Array.from({ length: n - 1 }, () => gauss(0, 0));   // what each outcome says about its difference
    const up = Array.from({ length: n - 1 }, () => [gauss(0, 0), gauss(0, 0)]); // and so about its two sides
    const margin = (k) => normInv((draw + 1) / 2) * Math.sqrt(sides[k].players.length + sides[k + 1].players.length) * beta;
    const fromLeft = (k) => k > 0 ? up[k - 1][1] : gauss(0, 0);       // side k as the comparison before it sees it
    const fromRight = (k) => k < n - 1 ? up[k][0] : gauss(0, 0);      // and the one after it
    const update = (k) => {
        const a = mul(prior[k], fromLeft(k)), b = mul(prior[k + 1], fromRight(k + 1));
        const cavity = sumOf(a, b, -1);
        const sq = Math.sqrt(cavity.pi), t = cavity.tau / sq, e = margin(k) * sq;
        const tie = sides[k].place === sides[k + 1].place;
        const v = tie ? vDraw(t, e) : vWin(t, e), w = tie ? wDraw(t, e) : wWin(t, e);
        if (!(w > 0 && w < 1) || !Number.isFinite(v)) // cannot happen with real numbers: keep the last message
            return 0;
        const after = gauss(cavity.pi / (1 - w), (cavity.tau + sq * v) / (1 - w));
        const msg = div(after, cavity), change = Math.abs(msg.pi - toDiff[k].pi) + Math.abs(msg.tau - toDiff[k].tau);
        toDiff[k] = msg;
        up[k] = [sumOf(msg, b, 1), sumOf(a, msg, -1)];
        return change;
    };
    for (let pass = 0; pass < 50; pass++) {
        let change = 0;
        for (let k = 0; k < n - 1; k++)
            change += update(k);
        for (let k = n - 3; k >= 0; k--)
            change += update(k);
        if (n === 2 || change < 1e-9)
            break;
    }
    // what the outcome says about each side's performance, passed down to its players
    sides.forEach((side, k) => {
        const outcome = mul(fromLeft(k), fromRight(k));
        for (const pl of side.players) {
            const rest = side.players.reduce((t, o) => o === pl ? t : t + o.mu, 0);
            const restVar = side.players.reduce((t, o) => o === pl ? t : t + o.var + beta * beta, 0);
            // The update weight takes that fraction of the full update "in the canonical space of parameters": what
            // the outcome adds to the player's precision and precision × mean (Ralf Herbrich's description, quoted in
            // Moserware's Skills, Rating.GetPartialUpdate). 100 gives the full update.
            const f = pl.weight / 100;
            let newMu = pl.mu, newVar = pl.var;
            if (outcome.pi > 0) {
                const own = fromMoments(meanOf(outcome) - rest, 1 / outcome.pi + restVar + beta * beta);
                const post = mul(fromMoments(pl.mu, pl.var), gauss(f * own.pi, f * own.tau));
                newMu = meanOf(post), newVar = 1 / post.pi;
            }
            const ok = Number.isFinite(newMu) && Number.isFinite(newVar) && newVar > 0;
            pl.newMu = ok ? newMu : pl.mu;
            pl.newSigma = ok ? Math.sqrt(newVar) : pl.sigma;
        }
    });
}

// Rate the match whose result `xuid` just sent: everyone in the session with a record of the same numbered match.
// Each player's rating from before the match is kept with their match record, so a result that comes again (every
// machine sends it) works the same rating out again rather than counting twice.
function rateMatch(session, xuid) {
    const mine = session.stats.get(xuid);
    if (!mine || !mine.skill)
        return;
    const view = mine.skill.view;
    const players = [];
    for (const [x, rec] of session.stats)
        if (rec.skill && rec.skill.view === view && rec.matchNo === mine.matchNo) {
            const before = rec.before[view] || {};
            const mu = typeof before[MU_COLUMN] === 'number' ? before[MU_COLUMN] : SKILL_START.mu;
            const sigma = typeof before[SIGMA_COLUMN] === 'number' ? before[SIGMA_COLUMN] : SKILL_START.sigma;
            players.push({ xuid: x, mu, sigma, weight: rec.skill.weight, team: rec.skill.team,
                place: rec.skill.score === null ? 0 : rec.skill.score, left: !rec.skill.finished, idle: !!rec.idle,
                unrated: typeof before[MU_COLUMN] !== 'number' });
        }
    // a player who sat the match out (noteIdlePlayers) keeps their rating from before it and is left out of it
    const counted = players.filter((pl) => !pl.idle);
    for (const pl of players)
        [pl.newMu, pl.newSigma] = [pl.mu, pl.sigma];
    if (rateCounted(counted, session.skillSettings || SKILL_DEFAULTS) || players.some((pl) => pl.idle))
        keepRatings(view, players);
}

// the ratings rateMatch worked out, kept (a player with no rating before who is left as they were keeps none)
function keepRatings(view, players) {
    let changed = false;
    for (const pl of players) {
        let theirs = stats.get(pl.xuid);
        if (!theirs)
            stats.set(pl.xuid, theirs = {});
        const was = theirs[view];
        if (pl.unrated && pl.newMu === pl.mu && pl.newSigma === pl.sigma) {
            changed = changed || !!was;
            delete theirs[view];
            continue;
        }
        if (!was || was[MU_COLUMN] !== pl.newMu || was[SIGMA_COLUMN] !== pl.newSigma)
            changed = true;
        theirs[view] = { [MU_COLUMN]: pl.newMu, [SIGMA_COLUMN]: pl.newSigma };
    }
    if (!changed) // the same result again (another machine's copy): already said
        return;
    saveStats();
    log('skill', (view >>> 16 === 0xFFFF ? 'ranked' : 'social') + ' view ' + view.toString(16).toUpperCase() + ':',
        players.sort((a, b) => b.place - a.place).map((pl) =>
            (accounts.has(pl.xuid) ? JSON.stringify(accounts.get(pl.xuid).gamertag) : 'bot ' + pl.xuid.slice(-2)) +
            ' ' + pl.mu.toFixed(2) + '>' + pl.newMu.toFixed(2) + '/' + pl.newSigma.toFixed(2) + ' w' + pl.weight +
            (pl.left ? ' left' : '') + (pl.idle ? ' idle' : '')).join(', '));
}

// Rates the players of one match (newMu, newSigma); false when it cannot be rated (one team, or nobody stayed).
function rateCounted(players, settings) {
    // Quitting is a loss, as the game warns when a player goes to leave: the sides are the teams (each player its own
    // in free-for-all), placed by where their players who stayed finished; a side that everyone left comes below all
    // of them. Quitters still count towards their team's strength, so the players who stayed are rated for the match
    // as it was played. A quitter whose teammates stayed is then rated again, with their team placed below every
    // other: the match as a loss for them, whichever team won.
    const byTeam = new Map();
    for (const pl of players) {
        if (!byTeam.has(pl.team))
            byTeam.set(pl.team, []);
        byTeam.get(pl.team).push(pl);
    }
    if (byTeam.size < 2 || !players.some((pl) => !pl.left))
        return false;
    const placeOf = new Map(), stayed = players.filter((pl) => !pl.left).map((pl) => pl.place);
    const bottom = Math.min(...stayed) - 1;
    for (const [team, members] of byTeam) {
        const finished = members.filter((pl) => !pl.left);
        placeOf.set(team, finished.length ? Math.max(...finished.map((pl) => pl.place)) : bottom);
    }
    const rateTeams = (place) => {
        const copies = new Map(players.map((pl) => [pl, { mu: pl.mu, sigma: pl.sigma, weight: pl.weight }]));
        rateSides([...byTeam].map(([team, members]) => ({ place: place(team), players: members.map((pl) => copies.get(pl)) })),
            settings);
        return copies;
    };
    const rated = rateTeams((team) => placeOf.get(team));
    for (const pl of players)
        [pl.newMu, pl.newSigma] = [rated.get(pl).newMu, rated.get(pl).newSigma];
    for (const [team, members] of byTeam) {
        if (!members.some((pl) => pl.left) || placeOf.get(team) === bottom)
            continue; // no quitter here, or everyone on it left (already placed last)
        const lost = rateTeams((t) => t === team ? bottom : placeOf.get(t));
        for (const pl of members)
            if (pl.left)
                [pl.newMu, pl.newSigma] = [lost.get(pl).newMu, lost.get(pl).newSigma];
    }
    return true;
}

// a result that could not be kept, once per session and reason (the journal is how a lost result gets explained)
const refusals = new Set();
function statsRefused(sid, account, why) {
    if (refusals.size > 500)
        refusals.clear();
    if (!refusals.has(sid + why)) {
        refusals.add(sid + why);
        log('stats refused: session', sid, why, 'from', JSON.stringify(account.gamertag));
    }
}

function routeStatsRead(body) {
    const xuids = (Array.isArray(body.xuids) ? body.xuids : [])
        .filter((x) => typeof x === 'string' && HEX16.test(x)).slice(0, 16).map(upper);
    rateWaitingMatches(xuids);
    const views = [];
    for (const spec of (Array.isArray(body.specs) ? body.specs : []).slice(0, 8)) {
        const viewId = spec ? Number(spec.viewId) : NaN;
        if (!Number.isInteger(viewId) || viewId < 0 || viewId > 0xffffffff)
            continue;
        const wanted = (Array.isArray(spec.columnIds) ? spec.columnIds : []).slice(0, 64).map(Number);
        const rows = [];
        for (const xuid of xuids) {
            const account = accounts.get(xuid);
            const columns = (account || isBotXuid(xuid)) && stats.has(xuid) ? stats.get(xuid)[viewId] : null;
            if (!columns)
                continue; // nothing kept: the game starts the player from zero (a bot from its profile's level)
            rows.push({
                xuid, rank: 1, rating: 0, gamertag: account ? account.gamertag : 'bot',
                columns: wanted.filter((id) => typeof columns[id] === 'number') // 3 = a double, 2 = a 64-bit integer
                    .map((id) => ({ id, type: isSkillView(viewId) ? 3 : 2, value: columns[id] })),
            });
        }
        views.push({ viewId, rows });
    }
    return [200, { views }];
}

function routeSession(req, sid, action, body) {
    const account = authAccount(req);
    switch (action) {
    case 'modify': {
        const s = sessionFor(sid);
        requireHost(account, s);
        if (body.flags !== undefined)
            s.flags = +body.flags || 0;
        if (body.publicSlots !== undefined)
            s.publicSlots = Math.min(32, Math.max(0, +body.publicSlots || 0));
        if (body.privateSlots !== undefined)
            s.privateSlots = Math.min(32, Math.max(0, +body.privateSlots || 0));
        if (typeof body.qosEnabled === 'boolean')
            s.qosEnabled = body.qosEnabled;
        return [200, {}];
    }
    case 'properties': {
        const s = sessionFor(sid);
        requireHost(account, s);
        propsMap(body.properties, s.properties);
        propsMap(body.contexts, s.contexts);
        return [200, {}];
    }
    case 'join': {
        const s = sessionFor(sid);
        const incoming = (Array.isArray(body.players) ? body.players : [])
            .filter((p) => p && HEX16.test(p.xuid || '')).slice(0, 32);
        const f = filled(s);
        let pub = f.pub, priv = f.priv;
        for (const p of incoming) {
            const xuid = upper(p.xuid);
            if (s.members.has(xuid))
                continue;
            p.private ? priv++ : pub++;
        }
        if (pub > s.publicSlots || priv > s.privateSlots)
            throw new HttpError(409, 'full', 'The session is full.');
        for (const p of incoming)
            if (!s.members.has(upper(p.xuid)))
                s.members.set(upper(p.xuid), !!p.private);
        if (s.title === TITLE)
            matchPlayers(sid, incoming.map((p) => upper(p.xuid)));
        return [200, {}];
    }
    case 'leave': {
        const s = sessions.get(sid);
        if (s && Array.isArray(body.xuids))
            for (const x of body.xuids)
                s.members.delete(upper(x));
        return [200, {}];
    }
    case 'start':
    case 'end': {
        const s = sessionFor(sid);
        requireHost(account, s);
        s.state = action === 'start' ? 'in_game' : 'lobby';
        return [200, {}];
    }
    case 'migrate': {
        const s = sessionFor(sid);
        requireHost(account, s);
        // cross-play: another port's game may not take a match from a host that is still there (one that lost sight
        // of the host takes it otherwise, and the host's own calls then fail); a host that has gone is replaced. Only
        // a host whose game names itself (X-Halo3-Client) is kept: a game from before cross-play is left as it was.
        if (s.title === TITLE && account.xuid !== s.hostXuid && account.xuid !== s.ownerXuid && online(s.hostXuid) &&
            clientFor(s.hostXuid).named && clientFor(account.xuid).port !== clientFor(s.hostXuid).port)
            throw new HttpError(409, 'host_present', 'The host is still in this session.');
        const hostXuid = upper(body.hostXuid || account.xuid);
        hostFields(s, body);
        s.hostXuid = hostXuid;
        s.ownerXuid = account.xuid;
        if (s.title === TITLE)
            matchPlayers(sid, [hostXuid, account.xuid], [hostXuid, account.xuid]);
        return [200, {}];
    }
    case 'arbitration': {
        const s = sessionFor(sid);
        const machines = new Map();
        for (const xuid of s.members.keys()) {
            const p = players.get(xuid) || players.get(sponsorOf(xuid));
            if (!p)
                continue; // never emit a machine id of zero
            if (!machines.has(p.machineId))
                machines.set(p.machineId, []);
            const list = machines.get(p.machineId);
            if (list.length < 16)
                list.push(xuid);
        }
        const out = [...machines].slice(0, 16).map(([machineId, list]) => ({ machineId, players: list }));
        return [200, { totalPlayers: out.reduce((n, m) => n + m.players.length, 0), machines: out }];
    }
    case 'stats': {
        if (req.title === ODST_TITLE)
            return [200, {}]; // ODST keeps no statistics here
        // the session itself may be gone by now; what counts is who was in it
        const match = matches.get(sid);
        if (!match || !match.players.has(account.xuid)) {
            statsRefused(sid, account, match ? 'was not in that session' : 'session not known');
            throw match ? new HttpError(403, 'forbidden', 'Not your session.')
                : new HttpError(404, 'not_found', 'No such session.');
        }
        // people with an account here who were in this session (not guests), and the bots, from their host only
        const xuid = upper(body.xuid || '');
        if (xuid === '0000000000000000' && match.hosts.has(account.xuid))
            noteSkillSettings(match, body); // the match's own numbers, for no player
        else if (accounts.has(xuid) ? match.players.has(xuid) : isBotXuid(xuid) && match.hosts.has(account.xuid))
            writeStats(match, xuid, body);
        return [200, {}];
    }
    case 'bots': {
        // Halo 3 Online's host: how many of its bots the session has now, so other ports' searches pass it by
        const s = sessionFor(sid);
        requireHost(account, s);
        s.bots = Math.min(32, Math.max(0, Math.floor(+body.count) || 0));
        return [200, {}];
    }
    default:
        throw new HttpError(404, 'not_found', 'No such route.');
    }
}

function propNum(map, id) {
    const p = map.get(id);
    if (!p)
        return null;
    const v = +p.value;
    return Number.isFinite(v) ? v : null;
}

// Skill preference for matchmaking search ranking: never excludes a session (widening must always find open lobbies),
// but puts lobbies inside the query's requested [min_skill, max_skill] first and prefers closer skill bands over
// distant ones while keeping fuller lobbies ahead within the same band.
function searchSkillRank(want, props) {
    const qMin = propNum(want, '10000047'), qMax = propNum(want, '10000048');
    const qAvgMin = propNum(want, '10000049'), qAvgMax = propNum(want, '1000004A');
    const qMuMin = propNum(want, '5000004E'), qMuMax = propNum(want, '5000004F');
    const sA = propNum(props, '1000002B'), sB = propNum(props, '1000002C');
    const sAvg = propNum(props, '1000002D'), sMu = propNum(props, '5000002A');
    let inRange = 1;
    if (qMin !== null && qMax !== null) {
        if (sA !== null && sB !== null) {
            const lo = Math.min(sA, sB), hi = Math.max(sA, sB);
            inRange = lo >= qMin && hi <= qMax ? 1 : 0;
        } else if (sAvg !== null) {
            inRange = sAvg >= qMin && sAvg <= qMax ? 1 : 0;
        }
    }
    let dist = 0;
    if (qAvgMin !== null && qAvgMax !== null && sAvg !== null) {
        dist = Math.abs(sAvg - (qAvgMin + qAvgMax) / 2);
    } else if (qMuMin !== null && qMuMax !== null && sMu !== null) {
        dist = Math.abs(sMu - (qMuMin + qMuMax) / 2) * 8.3333;
    } else if (qMin !== null && qMax !== null && (qMin > 1 || qMax < 50)) {
        const ref = sAvg !== null ? sAvg : (sA !== null && sB !== null ? (sA + sB) / 2 : null);
        if (ref !== null)
            dist = ref < qMin ? qMin - ref : ref > qMax ? ref - qMax : Math.abs(ref - (qMin + qMax) / 2);
    }
    return [inRange, Math.floor(dist / 10), dist];
}

// Matchmaking search: same hopper and game type/mode, room for the searching party, a host that is online and
// answering QoS probes. Closer-skill lobbies come first (in-range, then skill band), fuller lobbies first within a
// band, and out-of-range lobbies are still returned after closer ones so high-skill players can always widen.
function routeSearch(req, body) {
    const account = authAccount(req);
    const want = propsMap(body.properties);
    const wantCtx = propsMap(body.contexts);
    const numUsers = Math.max(1, +body.numUsers || 1);
    let maxResults = +body.maxResults || 50;
    if (maxResults < 1 || maxResults > 50)
        maxResults = 50;
    const exclude = upper(body.excludeXuid || account.xuid);
    const EXACT = ['10000015', '10000030', '10000037', '10000038', '10000039'];
    const me = clientFor(account.xuid);
    const title = req.title || TITLE;
    const results = [];
    for (const s of sessions.values()) {
        if (!(s.flags & 0x08) || !s.qosEnabled || !online(s.hostXuid))
            continue;
        if (s.hostXuid === exclude || s.members.has(exclude))
            continue;
        if ((s.title || TITLE) !== title)
            continue; // Halo 3 and ODST never find each other's lobbies
        // cross-play: only games that can play together, and never another port's game into Halo 3 Online's bots
        // (they are players only Halo 3 Online's game knows how to play with). Every ODST port meets every other.
        if (title === TITLE && (!canMeet(me, clientFor(s.hostXuid)) || (me.port !== OURS && s.bots > 0)))
            continue;
        if (s.state === 'in_game' && (s.flags & 0x400))
            continue;
        const sum = summary(s);
        if (sum.openPublicSlots < numUsers)
            continue;
        let ok = true;
        for (const [id, c] of wantCtx) {
            const have = s.contexts.get(id);
            if (have && +have.value !== +c.value)
                ok = false;
        }
        for (const id of EXACT) {
            const w = want.get(id), have = s.properties.get(id);
            if (w && have && +w.value !== +have.value)
                ok = false;
        }
        // the hopper must match exactly: a session without one is not a matchmaking lobby for it
        if (want.has('10000015') && !s.properties.has('10000015'))
            ok = false;
        if (ok) {
            const [inRange, band, dist] = searchSkillRank(want, s.properties);
            results.push([inRange, band, sum.filledPublicSlots + sum.filledPrivateSlots, dist, Math.random(), sum]);
        }
    }
    results.sort((a, b) => b[0] - a[0] || a[1] - b[1] || b[2] - a[2] || a[3] - b[3] || a[4] - b[4]);
    return [200, { sessions: results.slice(0, maxResults).map((r) => r[5]) }];
}

// ---------------------------------------------------------------------------------------------------------------
// friends and game invites. A refusal here is never a 404: the game takes a 404 on these routes to mean that the
// server has none of them, and stops asking.

const INVITE_TTL_MS = 10 * 60000; // a lobby an invite names does not wait long
const MAX_INVITES = 8; // the game keeps the newest 8
// xuid -> the game invites waiting for that player, oldest first:
// { id, from, fromGamertag, sessionClass, session, expires }. Not kept across a restart.
const invitesTo = new Map();

const areFriends = (a, b) => friendsOf.has(a) && friendsOf.get(a).has(b);
const friendCount = (xuid) => (friendsOf.has(xuid) ? friendsOf.get(xuid).size : 0);

// A number that changes whenever a player's friends do (and with a restart of this server): the game reads its
// friends list again when the poll shows another one. It fits 31 bits.
const STAMP_BASE = (Math.floor(Date.now() / 1000) % 0x100000) * 0x400;
const friendChanges = new Map(); // xuid -> how many times its friends changed since the start
const friendsStamp = (xuid) => STAMP_BASE + ((friendChanges.get(xuid) || 0) % 0x400);
const friendsChanged = (...xuids) => xuids.forEach((x) => friendChanges.set(x, (friendChanges.get(x) || 0) + 1));

function makeFriends(a, b) {
    for (const [x, y] of [[a, b], [b, a]]) {
        if (!friendsOf.has(x))
            friendsOf.set(x, new Set());
        friendsOf.get(x).add(y);
        if (requestsTo.has(x))
            requestsTo.get(x).delete(y);
    }
    friendsChanged(a, b);
    saveFriends();
}

function inMatch(xuid) {
    for (const s of sessions.values())
        if (s.state === 'in_game' && (s.hostXuid === xuid || s.members.has(xuid)))
            return true;
    return false;
}

const named = (xuid) => ({ xuid, gamertag: accounts.get(xuid).gamertag });

// the friend requests waiting for `xuid`'s answer, newest first
function requestsFor(xuid) {
    return [...(requestsTo.get(xuid) || [])].filter(([from]) => accounts.has(from))
        .sort((a, b) => b[1] - a[1]).map(([from]) => named(from));
}

// The sessions `xuid` is in (hosting or a member), not yet ended
function sessionsOf(xuid) {
    const ids = new Set();
    for (const [sid, s] of sessions)
        if (s.hostXuid === xuid || s.members.has(xuid))
            ids.add(sid);
    return ids;
}

function routeFriends(req) {
    const me = authAccount(req).xuid;
    const myTitle = req.title || titleOf(me);
    const mine = sessionsOf(me);
    const friends = [...(friendsOf.get(me) || [])].filter((x) => accounts.has(x)).map((x) => {
        const on = !!online(x);
        const friend = { ...named(x), online: on, state: !on ? 'offline' : inMatch(x) ? 'in_game' : 'online' };
        const p = on && players.get(x);
        const theirs = on ? titleOf(x) : TITLE;
        if (p && p.activity) { // what they are doing, as their game said; a match's clock as of now
            friend.activity = p.activity;
            if (p.matchStarted)
                friend.matchSeconds = Math.max(0, Math.floor((now() - p.matchStarted) / 1000));
            if (p.look)
                friend.look = p.look;
        }
        if (on && theirs !== myTitle) { // in the other game: name it
            friend.game = TITLE_NAMES[theirs];
            friend.activity = (friend.activity ? `${TITLE_NAMES[theirs]}: ${friend.activity}` : TITLE_NAMES[theirs])
                .slice(0, ACTIVITY_MAX);
            delete friend.look; // a nameplate from the other game's ranks would show wrongly
        }
        const g = on && (stats.get(x) || {})[1];
        if (g) { // what their rank is worked out from (as the website shows it), for games that send no look
            friend.exp = statNumber(g[4]);
            friend.expPenalty = statNumber(g[5]);
            friend.highestSkill = statNumber(g[7]);
        }
        if (on && mine.size && [...sessionsOf(x)].some((sid) => mine.has(sid)))
            friend.withYou = true; // in a session with this player (their lobby or match)
        return friend;
    });
    friends.sort((a, b) => (b.online - a.online) || a.gamertag.localeCompare(b.gamertag));
    const sent = [];
    for (const [to, asked] of requestsTo)
        if (asked.has(me) && accounts.has(to))
            sent.push(named(to));
    return [200, { friends, requests: requestsFor(me), sent }];
}

// friend requests sent per account: 20 an hour
const requestTimes = new Map();
function requestAllowed(xuid) {
    const list = (requestTimes.get(xuid) || []).filter((t) => now() - t < 3600000);
    if (list.length >= 20)
        return false;
    list.push(now());
    requestTimes.set(xuid, list);
    return true;
}

// the account a body names, by "xuid" or by "gamertag"
function namedAccount(body) {
    if (typeof body.xuid === 'string' && HEX16.test(body.xuid))
        return accounts.get(upper(body.xuid)) || null;
    if (typeof body.gamertag === 'string')
        return byName.get(body.gamertag.trim().toLowerCase()) || null;
    return null;
}

function routeFriendAction(req, action, body) {
    const me = authAccount(req);
    const other = namedAccount(body);
    if (!other)
        throw new HttpError(422, 'unknown_player', 'No player has that gamertag.');
    if (other.xuid === me.xuid)
        throw new HttpError(422, 'self', 'That is your own gamertag.');
    const answer = (status) => [200, { status, xuid: other.xuid, gamertag: other.gamertag }];
    const asked = requestsTo.get(me.xuid); // who asked me
    const room = () => {
        if (friendCount(me.xuid) >= MAX_FRIENDS)
            throw new HttpError(409, 'full', 'Your friends list is full.');
        if (friendCount(other.xuid) >= MAX_FRIENDS)
            throw new HttpError(409, 'full', `${other.gamertag}'s friends list is full.`);
    };
    switch (action) {
    case 'request': {
        if (areFriends(me.xuid, other.xuid))
            return answer('friends');
        room();
        if (asked && asked.has(other.xuid)) { // they asked first: this is the answer
            makeFriends(me.xuid, other.xuid);
            log('friends', JSON.stringify(me.gamertag), 'and', JSON.stringify(other.gamertag));
            return answer('friends');
        }
        if (!requestsTo.has(other.xuid))
            requestsTo.set(other.xuid, new Map());
        const theirs = requestsTo.get(other.xuid);
        if (!theirs.has(me.xuid)) {
            if (theirs.size >= MAX_REQUESTS)
                throw new HttpError(409, 'busy', `${other.gamertag} has too many friend requests waiting.`);
            if (!requestAllowed(me.xuid))
                throw new HttpError(429, 'rate_limited', 'Too many friend requests. Try again later.');
            theirs.set(me.xuid, now());
            saveFriends();
        }
        return answer('requested');
    }
    case 'answer': {
        if (!asked || !asked.has(other.xuid))
            throw new HttpError(409, 'no_request', 'That friend request is no longer waiting.');
        if (body.accepted !== true) {
            asked.delete(other.xuid);
            saveFriends();
            return answer('declined');
        }
        room();
        makeFriends(me.xuid, other.xuid);
        log('friends', JSON.stringify(me.gamertag), 'and', JSON.stringify(other.gamertag));
        return answer('friends');
    }
    case 'remove': { // a friend, or a request either of the two sent
        for (const [x, y] of [[me.xuid, other.xuid], [other.xuid, me.xuid]]) {
            if (friendsOf.has(x))
                friendsOf.get(x).delete(y);
            if (requestsTo.has(x))
                requestsTo.get(x).delete(y);
            if (invitesTo.has(x))
                invitesTo.set(x, invitesTo.get(x).filter((i) => i.from !== y));
        }
        friendsChanged(me.xuid, other.xuid);
        saveFriends();
        return answer('removed');
    }
    default:
        throw new HttpError(404, 'not_found', 'No such route.');
    }
}

const waitingInvites = (xuid) => (invitesTo.get(xuid) || []).filter((i) => i.expires > now());

// Guide social state. No message bodies or microphone packets on disk.
// Party membership survives changes of game session. Only an explicit
// create/accept hands the joining device its short-lived voice credential.
const partyOf = new Map(), partyOffers = new Map(), mailboxes = new Map(), socialLimits = new Map();
const socialId = () => crypto.randomBytes(12).toString('hex');

function socialLimit(user, channel, ms, max) {
    const key = user + channel, t = now();
    let rate = socialLimits.get(key);
    if (!rate || rate.until <= t) {
        rate = { until: t + ms, count: 0 };
        socialLimits.set(key, rate);
    }
    if (++rate.count > max)
        throw new HttpError(429, 'rate_limited', 'Please wait before trying again.');
}

function leaveParty(user) {
    const room = partyOf.get(user);
    if (!room) return;
    partyOf.delete(user);
    room.members.delete(user);
    for (const peer of room.members.values())
        peer.queue = peer.queue.filter(packet => packet.from !== user);
    if (room.leader === user)
        room.leader = room.members.keys().next().value;
}

function partyJoin(room, user) {
    if (partyOf.has(user))
        throw new HttpError(409, 'already_joined', 'Leave your current party first.');
    if (room.members.size >= 8)
        throw new HttpError(409, 'full', 'That party is full.');
    const member = { key: socialId(), last: now(), lastVoice: 0, queue: [] };
    room.members.set(user, member);
    partyOf.set(user, room);
    partyOffers.delete(user);
    return member.key;
}

function socialInbox(user) {
    const valid = item => item.expires > now() && areFriends(user, item.from) && accounts.has(item.from);
    const messages = (mailboxes.get(user) || []).filter(valid);
    const offers = (partyOffers.get(user) || []).filter(o => valid(o) && partyOf.get(o.from)?.id === o.party);
    if (messages.length) mailboxes.set(user, messages);
    else mailboxes.delete(user);
    if (offers.length) partyOffers.set(user, offers);
    else partyOffers.delete(user);
    return { messages, offers };
}

function socialView(user) {
    const { messages, offers } = socialInbox(user);
    const room = partyOf.get(user);
    return {
        party: room?.id || '', leader: room?.leader || '',
        members: room ? Array.from(room.members.keys(), named) : [],
        offers: offers.map(item => ({ id: item.id, ...named(item.from) })),
        messages: messages.map(item => ({ id: item.id, ...named(item.from), text: item.text, unread: +item.unread })),
    };
}

setInterval(() => {
    const t = now();
    for (const [user, room] of partyOf) {
        const peer = room.members.get(user);
        if (t - peer.last > 30000 || !accounts.has(user))
            leaveParty(user);
        else peer.queue = peer.queue.filter(packet => t - packet.at <= 450);
    }
    for (const user of new Set([...mailboxes.keys(), ...partyOffers.keys()])) socialInbox(user);
    for (const [key, rate] of socialLimits) if (rate.until <= t) socialLimits.delete(key);
}, 5000).unref();

function routeSocial(req, action, body) {
    const user = authAccount(req).xuid;
    const t = now();
    const room = partyOf.get(user), peer = room?.members.get(user);
    if (action === 'voice') {
        socialLimit(user, 'voice', 1000, 20);
        if (!peer || peer.key !== body.key || t - peer.last > 30000)
            throw new HttpError(403, 'left', 'Party membership expired.');
        const data = body.audio;
        // Whole 20 ms codec frames only. The server supplies the sender.
        if (typeof data !== 'string' || data.length > 480 || data.length % 40 || !/^[a-fA-F0-9]*$/.test(data))
            throw new HttpError(400, 'invalid', 'Invalid party audio.');
        peer.last = t;
        if (body.listen !== true) {
            peer.lastVoice = 0;
            peer.queue = [];
            return [200, { packets: [] }];
        }
        peer.lastVoice = t;
        if (data) {
            const packet = { at: t, from: user, data };
            for (const [other, listener] of room.members) {
                if (other === user || t - listener.lastVoice > 1000) continue;
                listener.queue.push(packet);
                if (listener.queue.length > 35) listener.queue.shift();
            }
        }
        const packets = peer.queue.filter(packet => t - packet.at <= 450);
        peer.queue = [];
        return [200, { packets }];
    }
    socialLimit(user, 'actions', 10000, 30);
    const target = typeof body.to === 'string' ? upper(body.to) : '';
    if (action === 'send' || action === 'invite') {
        if (!areFriends(user, target) || !accounts.has(target))
            throw new HttpError(403, 'not_friends', 'Only friends can receive this.');
        socialLimit(user, 'outgoing', 60000, 30);
    }
    const { messages, offers } = socialInbox(user);
    let key = '';
    switch (action) {
    case 'send': {
        if (typeof body.text !== 'string' || !/^[ -~]{1,160}$/.test(body.text) || !body.text.trim())
            throw new HttpError(400, 'invalid', 'Enter a message up to 160 characters.');
        const inbox = socialInbox(target).messages;
        inbox.unshift({ id: socialId(), from: user, text: body.text.trim(), unread: true, expires: t + 7 * 86400000 });
        mailboxes.set(target, inbox.slice(0, 32));
        break;
    }
    case 'read':
    case 'delete': {
        const index = messages.findIndex(m => m.id === body.id);
        if (index >= 0) {
            if (action === 'delete') messages.splice(index, 1);
            else messages[index].unread = false;
        }
        break;
    }
    case 'create':
        key = partyJoin({ id: socialId(), leader: user, members: new Map() }, user);
        break;
    case 'invite': {
        if (!room || room.id !== body.id || room.members.size >= 8 || room.members.has(target))
            throw new HttpError(409, 'invalid_party', 'Check party membership and available spaces.');
        const list = socialInbox(target).offers.filter(o => o.party !== room.id);
        list.unshift({ id: socialId(), from: user, party: room.id, expires: t + INVITE_TTL_MS });
        partyOffers.set(target, list.slice(0, 8));
        break;
    }
    case 'join':
    case 'decline': {
        const offer = offers.find(o => o.id === body.id);
        if (!offer) throw new HttpError(404, 'expired', 'That party invitation expired.');
        if (action === 'join') key = partyJoin(partyOf.get(offer.from), user);
        else partyOffers.set(user, offers.filter(o => o !== offer));
        break;
    }
    case 'leave':
    case 'kick':
        if (!room || room.id !== body.id || (action === 'kick' &&
            (room.leader !== user || !room.members.has(target) || target === user)))
            throw new HttpError(403, 'invalid_party', 'Party membership changed.');
        leaveParty(action === 'leave' ? user : target);
        break;
    default:
        throw new HttpError(404, 'not_found', 'No such action.');
    }
    return [200, { social: socialView(user), key }];
}

function routeInvites(req, action, body) {
    const me = authAccount(req);
    switch (action) {
    case 'send': {
        const session = body.session || {};
        const sessionClass = +body.sessionClass;
        if (!HEX16.test(session.sessionId || '') || (sessionClass !== 1 && sessionClass !== 2) ||
            typeof session.xnaddr !== 'string' || Buffer.from(session.xnaddr, 'base64').length !== 36 ||
            typeof session.xnkey !== 'string' || Buffer.from(session.xnkey, 'base64').length !== 16)
            throw new HttpError(400, 'invalid', 'The invite names no lobby.');
        const to = new Set((Array.isArray(body.to) ? body.to : []).slice(0, 16)
            .filter((x) => typeof x === 'string' && HEX16.test(x)).map(upper));
        let sent = 0;
        for (const xuid of to) {
            if (!areFriends(me.xuid, xuid))
                continue;
            // one invite from a player at a time: a new one replaces the one before
            const list = waitingInvites(xuid).filter((i) => i.from !== me.xuid);
            list.push({
                id: crypto.randomBytes(12).toString('hex'), from: me.xuid, fromGamertag: me.gamertag, sessionClass,
                title: req.title || titleOf(me.xuid),
                session: { sessionId: upper(session.sessionId), xnaddr: session.xnaddr, xnkey: session.xnkey },
                expires: now() + INVITE_TTL_MS,
            });
            invitesTo.set(xuid, list.slice(-MAX_INVITES));
            sent++;
        }
        if (!sent)
            throw new HttpError(403, 'not_friends', 'Game invites go to friends only.');
        return [200, { sent }];
    }
    case 'poll':
        // what waits for this player: the game invites, and the friend requests (the game announces a new one)
        return [200, {
            // only invites from the game this player is in: a Halo 3 lobby means nothing to ODST, and the other way
            // round (one from the other game waits, for as long as invites do, in case they switch)
            invites: waitingInvites(me.xuid).filter((i) => (i.title || TITLE) === (req.title || titleOf(me.xuid)))
                .map(({ expires, title, ...invite }) => invite), requests: requestsFor(me.xuid),
            friendsStamp: friendsStamp(me.xuid),
            ...(req.guideSocial ? { social: socialView(me.xuid) } : {}),
        }];
    case 'ack':
        if (invitesTo.has(me.xuid))
            invitesTo.set(me.xuid, invitesTo.get(me.xuid).filter((i) => i.id !== body.id));
        return [200, {}];
    default:
        throw new HttpError(404, 'not_found', 'No such route.');
    }
}

// ---------------------------------------------------------------------------------------------------------------
// website (halo3online.net): read-only and public. Gamertags and their numbers only: never a token, a xuid, a
// session or an address. Rank and grade are worked out by the website from EXP and highest skill, as the game does.

const statNumber = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : 0);
const statDate = (v) => (statNumber(v) > 0 ? new Date(v * 1000).toISOString() : null); // the game writes Unix seconds

function serviceRecord(account) {
    const views = stats.get(account.xuid) || {};
    const g = views[1] || {}, custom = views[3] || {};
    const playlists = Object.entries(views)
        .filter(([id]) => statRules(+id) === PLAYLIST_STATS)
        .map(([id, v]) => ({ view: +id, played: statNumber(v[2]), completed: statNumber(v[1]), won: statNumber(v[3]),
            skill: statNumber(v[4]) }))
        .filter((v) => v.played > 0)
        .sort((a, b) => b.played - a.played);
    return {
        gamertag: account.gamertag,
        joined: account.created || null,
        online: !!online(account.xuid),
        exp: statNumber(g[4]),
        expPenalty: statNumber(g[5]),
        highestSkill: statNumber(g[7]),
        firstPlayed: statDate(g[6]),
        lastPlayed: statDate(g[8]),
        ranked: { played: statNumber(g[10]), completed: statNumber(g[9]), won: statNumber(g[11]) },
        social: { played: statNumber(g[13]), completed: statNumber(g[12]), won: statNumber(g[14]) },
        custom: { completed: statNumber(custom[1]), won: statNumber(custom[3]) },
        playlists,
        // [{ id, earned: ISO date }], oldest first; the website has the names, pictures and gamerscore
        achievements: Object.entries(achievementsOf.get(account.xuid) || {})
            .map(([id, t]) => ({ id: +id, earned: new Date(t * 1000).toISOString() }))
            .sort((a, b) => a.earned.localeCompare(b.earned) || a.id - b.id),
        career: careerRecord(careers.get(account.xuid)),
        odst: odstRecord(odstCareers.get(account.xuid)),
    };
}

// Halo 3: ODST (routeOdstResult); null before the first game. Maps by the game's map id (and insertion point, for a
// Firefight arena); the website has their names. killsBy: infantry, leader, hero, specialist, light, heavy, giant,
// standard. score: the team's final score (null when scoring was off).
function odstRecord(c) {
    if (!c)
        return null;
    return {
        firefight: c.firefight, campaign: c.campaign,
        arenas: Object.entries(c.arenas).map(([where, a]) => {
            const [map, insertion] = where.split('/').map(Number);
            return { map, insertion, ...a };
        }).sort((a, b) => b.best - a.best || b.games - a.games),
        missions: Object.entries(c.missions).map(([map, m]) => ({ map: +map, ...m })).sort((a, b) => a.map - b.map),
        recent: c.recent,
    };
}

// From the games whose results came (routeGameResult); null before the first. medals: { the game's medal name ->
// count }; weapons: [{ id: damage reporting type, kills, deaths, headshots }], most kills first; recent: newest first.
function careerRecord(c) {
    if (!c)
        return null;
    return {
        games: c.games, won: c.won, tied: c.tied, kills: c.kills, deaths: c.deaths, assists: c.assists,
        betrayals: c.betrayals, suicides: c.suicides, headshots: c.headshots, bestSpree: c.bestSpree, score: c.score,
        medals: c.medals,
        weapons: Object.entries(c.weapons).map(([id, [kills, deaths, headshots]]) => ({ id: +id, kills, deaths, headshots }))
            .sort((a, b) => b.kills - a.kills || b.headshots - a.headshots || a.id - b.id),
        recent: c.recent,
    };
}

// ---------------------------------------------------------------------------------------------------------------
// community bot telemetry (Tier 1 summaries + Tier 2 gzipped BREC recordings)

const BOT_TELEMETRY_DIR = path.join(DATA_DIR, 'bot_telemetry');
const BOT_SUMMARIES_DIR = path.join(BOT_TELEMETRY_DIR, 'summaries');
const BOT_RECORDINGS_DIR = path.join(BOT_TELEMETRY_DIR, 'recordings');
const botTelemetryLast = new Map(); // xuid -> timestamp ms
const DIAGNOSTIC_DIR = path.join(BOT_TELEMETRY_DIR, 'diagnostics');
const diagnosticLast = new Map();
const botRecordingLast = new Map(); // xuid -> timestamp ms

function botPlayerHash(xuid) {
    return crypto.createHmac('sha256', ticketKey).update('bot-telemetry:' + xuid).digest('hex').slice(0, 16);
}

// Authoritative server-side TrueSkill stamp derived strictly from stored server stats (never client-supplied).
function botTrueSkillStamp(xuid) {
    const views = stats.get(xuid) || {};
    const g = views[1] || {};
    const highestSkill = Math.max(0, Math.min(50, statNumber(g[7])));
    const exp = statNumber(g[4]);
    const rankedGames = statNumber(g[10]);
    const socialGames = statNumber(g[13]);
    let bestMu = null, bestSigma = null, bestScore = -Infinity, ratedPlaylists = 0;
    for (const [vidStr, cols] of Object.entries(views)) {
        const vid = Number(vidStr);
        const hi = vid >>> 16;
        if ((hi !== 0xFFFF && hi !== 0xFFFE) || !cols)
            continue;
        const mu = cols[MU_COLUMN], sigma = cols[SIGMA_COLUMN];
        if (typeof mu !== 'number' || typeof sigma !== 'number' || !Number.isFinite(mu) || !Number.isFinite(sigma))
            continue;
        ratedPlaylists++;
        const score = mu - 2 * sigma + (hi === 0xFFFF ? 0.001 : 0);
        if (score > bestScore) {
            bestScore = score;
            bestMu = Math.round(mu * 1000) / 1000;
            bestSigma = Math.round(sigma * 1000) / 1000;
        }
    }
    const estimatedSkill = bestMu !== null ? Math.max(1, Math.min(50, Math.round(8.33 * (bestMu - 2 * bestSigma)))) : 0;
    const effectiveSkill = Math.max(highestSkill, estimatedSkill);
    let skillBand = 'unranked';
    if (effectiveSkill >= 45)
        skillBand = '45-50';
    else if (effectiveSkill >= 35)
        skillBand = '35-44';
    else if (effectiveSkill >= 25)
        skillBand = '25-34';
    else if (effectiveSkill >= 15)
        skillBand = '15-24';
    else if (effectiveSkill >= 1)
        skillBand = '1-14';
    return { highestSkill, effectiveSkill, skillBand, bestMu, bestSigma, ratedPlaylists, rankedGames, socialGames, exp };
}

function ensureBotTelemetryDirs() {
    fs.mkdirSync(BOT_SUMMARIES_DIR, { recursive: true });
    fs.mkdirSync(BOT_RECORDINGS_DIR, { recursive: true });
}

// This is a bounded transfer spool. Only the collector may retire accepted files, after
// verifying the archived bytes. Back pressure preserves the older, unacknowledged data.
const BOT_PENDING_DIR = path.join(BOT_TELEMETRY_DIR, 'pending');
const DIAGNOSTIC_PAGE = 32768, DIAGNOSTIC_HISTORY = 708 * 15;
const DIAGNOSTIC_LIMIT = DIAGNOSTIC_PAGE + DIAGNOSTIC_HISTORY * 32;
let spoolMeasured = 0, spoolBytes = 0, spoolFiles = 0, diagnosticPages = 0, diagnosticBytes = 0;
function reserveTelemetry(bytes, diagnostic = false, files = 1) {
    const now = Date.now();
    // There is one writer. Between scans, the collector can only decrease these estimates.
    if (!spoolMeasured || now - spoolMeasured > 60000) {
        let total = 0, count = 0, pages = 0, diagnostics = 0;
        for (const dir of [BOT_RECORDINGS_DIR, BOT_SUMMARIES_DIR, BOT_PENDING_DIR, DIAGNOSTIC_DIR]) {
            if (!fs.existsSync(dir)) continue;
            for (const name of fs.readdirSync(dir)) {
                if (name === '.lock') continue;
                const file = path.join(dir, name);
                const st = fs.statSync(file, { throwIfNoEntry: false });
                if (!st || !st.isFile()) continue;
                // A .part file cannot have been acknowledged. Only remove our stale temporary names.
                if (/\.[0-9a-f]{16}\.part$/.test(name) && now - st.mtimeMs > 3600000) {
                    fs.rmSync(file, { force: true });
                    continue;
                }
                total += st.size;
                ++count;
                if (dir === DIAGNOSTIC_DIR) {
                    ++pages;
                    diagnostics += st.size;
                }
            }
        }
        spoolMeasured = now;
        spoolBytes = total;
        spoolFiles = count;
        diagnosticPages = pages;
        diagnosticBytes = diagnostics;
        for (const map of [diagnosticLast, botTelemetryLast, botRecordingLast])
            for (const [key, seen] of map)
                if (now - seen > Math.max(BOT_TELEMETRY_MIN_INTERVAL_MS, 60000)) map.delete(key);
    }
    if (spoolBytes + bytes > BOT_DATA_MAX_BYTES || spoolFiles + files > BOT_DATA_MAX_FILES ||
        (diagnostic && (diagnosticPages >= 1800 || diagnosticBytes + bytes > 64 * 1024 * 1024)))
        throw new HttpError(503, 'spool_full', 'Telemetry transfer queue is full. Retry later.');
    spoolBytes += bytes;
    spoolFiles += files;
    if (diagnostic) {
        ++diagnosticPages;
        diagnosticBytes += bytes;
    }
}

function publishTelemetry(file, data, companion) {
    const staged = [];
    try {
        // Finish both writes before either filename becomes visible to the collector.
        // A recording's metadata is its completion marker and must appear last.
        const entries = [[file, data]];
        if (companion) entries.push(companion);
        for (const [target, payload] of entries) {
            const tmp = target + '.' + crypto.randomBytes(8).toString('hex') + '.part';
            const fd = fs.openSync(tmp, 'wx', 0o600);
            staged.push({ tmp, target });
            try {
                fs.writeFileSync(fd, payload);
                fs.fsyncSync(fd);
            } finally { fs.closeSync(fd); }
        }
        for (const { tmp, target } of staged) {
            if (fs.existsSync(target)) throw new Error('Telemetry target already exists');
            fs.renameSync(tmp, target);
        }
        if (process.platform !== 'win32') {
            const parent = fs.openSync(path.dirname(file), 'r');
            try { fs.fsyncSync(parent); } finally { fs.closeSync(parent); }
        }
    } catch (e) {
        spoolMeasured = 0;
        // Only uncommitted staging files belong to this request. If publication was
        // interrupted, the operator also archives an unpaired file after its grace period.
        for (const { tmp } of staged) fs.rmSync(tmp, { force: true });
        throw e;
    }
}

function clampArray(v, maxLen) {
    return Array.isArray(v) ? v.slice(0, maxLen) : [];
}

function routeBotTelemetry(req, body) {
    const account = authAccount(req);
    const now = Date.now();
    const last = botTelemetryLast.get(account.xuid) || 0;
    if (BOT_TELEMETRY_MIN_INTERVAL_MS > 0 && now - last < BOT_TELEMETRY_MIN_INTERVAL_MS)
        throw new HttpError(429, 'rate_limited', 'Telemetry upload rate limited.');
    if (!body || body.version !== 1)
        throw new HttpError(400, 'invalid', 'Expected telemetry version 1.');
    const mapId = Math.trunc(Number(body.mapId));
    const engine = Math.trunc(Number(body.engine));
    const durationSec = Math.trunc(Number(body.durationSec));
    if (!Number.isInteger(mapId) || mapId < 0 || mapId > 1000000)
        throw new HttpError(400, 'invalid', 'Invalid mapId.');
    if (!Number.isInteger(engine) || engine < 0 || engine > 32)
        throw new HttpError(400, 'invalid', 'Invalid engine.');
    if (!Number.isInteger(durationSec) || durationSec < 60 || durationSec > 14400)
        throw new HttpError(400, 'invalid', 'Match duration out of range (60..14400 s).');
    const layoutHash = typeof body.layoutHash === 'string'
        ? body.layoutHash.slice(0, 16)
        : (Number.isFinite(Number(body.layoutHash)) ? Math.trunc(Number(body.layoutHash)) >>> 0 : 0);

    const stamp = botTrueSkillStamp(account.xuid);
    const playerHash = botPlayerHash(account.xuid);
    const hs = body.hotspots && typeof body.hotspots === 'object' ? body.hotspots : {};
    const record = {
        version: 1,
        receivedAt: new Date(now).toISOString(),
        playerHash,
        client: clientOf(req),
        trueskill: stamp,
        mapId,
        layoutHash,
        engine,
        durationSec,
        teamGame: !!body.teamGame,
        authority: !!body.authority,
        players: Math.max(0, Math.min(16, Math.trunc(Number(body.players) || 0))),
        humans: Math.max(0, Math.min(16, Math.trunc(Number(body.humans) || 0))),
        bots: Math.max(0, Math.min(16, Math.trunc(Number(body.bots) || 0))),
        combat: body.combat && typeof body.combat === 'object' ? body.combat : {},
        topNodes: clampArray(body.topNodes, 128),
        usedLinks: clampArray(body.usedLinks, 256),
        hotspots: {
            falls: clampArray(hs.falls, 64),
            stuck: clampArray(hs.stuck, 64),
            flips: clampArray(hs.flips, 32),
            doubts: clampArray(hs.doubts, 64),
        },
    };
    const line = JSON.stringify(record) + '\n';
    if (Buffer.byteLength(line) > 65536)
        throw new HttpError(413, 'payload_too_large', 'Telemetry summary too large.');

    ensureBotTelemetryDirs();
    reserveTelemetry(Buffer.byteLength(line));
    // Publish one immutable summary. The collector can also rotate older append-only files.
    fs.mkdirSync(BOT_PENDING_DIR, { recursive: true, mode: 0o700 });
    const id = crypto.randomBytes(16).toString('hex');
    publishTelemetry(path.join(BOT_PENDING_DIR, 'm' + mapId + '_e' + engine + '_' + id + '.ndjson'), line);
    botTelemetryLast.set(account.xuid, now);
    return [200, { ok: true, skillBand: stamp.skillBand }];
}

// Opt-in numeric game diagnostics. Authenticate, but do not persist the account, IP or a player hash.
// The client retains completed reports until it receives a matching CRC after a successful write.
function routeDiagnostics(req, payload) {
    const account = authAccount(req);
    const now = Date.now();
    if (now - (diagnosticLast.get(account.xuid) || 0) < 60000)
        throw new HttpError(429, 'rate_limited', 'Retry diagnostics later.');
    if (req.headers['content-encoding'] !== 'gzip')
        throw new HttpError(415, 'invalid', 'Diagnostics require gzip.');
    let raw;
    try {
        raw = zlib.gunzipSync(payload, { maxOutputLength: DIAGNOSTIC_LIMIT });
    } catch {
        throw new HttpError(400, 'invalid', 'Invalid diagnostic compression.');
    }
    const word = i => raw.readUInt32LE(i * 4);
    if (raw.length < DIAGNOSTIC_PAGE || raw.length % 32 !== 0 || word(0) !== 0x58443348 ||
        word(1) !== 1 || word(2) !== DIAGNOSTIC_PAGE ||
        word(3) !== 2 || ![1, 2, 3, 4, 5, 7].includes(word(4)) || ![1, 2, 3].includes(word(7)) ||
        ![1, 2].includes(word(25)) || !(word(5) || word(6)))
        throw new HttpError(400, 'invalid', 'Invalid diagnostic header.');
    // 96 header and 128 metric words, 708 recent events, 128 pinned examples,
    // 128 incident events, then occurrence counts and per-weapon shot/hit counters.
    const types = word(84);
    if (!types || types > 127 || !word(85) || word(85) > 96 || word(64) > word(16) ||
        word(70) > word(16) || word(66) > 4 || word(67) > types || (word(72) & 1))
        throw new HttpError(400, 'invalid', 'Invalid diagnostic schema.');
    const positions = new Map(); // Only this page, at most 964 numeric entries.
    for (let i = 0; i < 708 + 128 + 128; ++i) {
        const k = 224 + i * 8, sequence = word(k), code = word(k + 3);
        if (sequence && (sequence > word(16) || !code || code > types ||
            (i < 708 ? (sequence - 1) % 708 !== i :
                i < 836 ? code !== i - 708 : (!word(64) || sequence !== word(64) + i - 836 - 80))))
            throw new HttpError(400, 'invalid', 'Invalid diagnostic timeline.');
        if (!sequence) continue;
        if (i === 916 && (word(67) !== code || word(65) !== word(k + 1)))
            throw new HttpError(400, 'invalid', 'Inconsistent incident anchor.');
        const previous = positions.get(sequence);
        if (previous !== undefined && raw.compare(raw, previous, previous + 32, k * 4, k * 4 + 32) !== 0)
            throw new HttpError(400, 'invalid', 'Inconsistent diagnostic event copies.');
        positions.set(sequence, k * 4);
    }
    // Optional older events, in increasing order and outside the 708-entry main ring.
    // The per-launch counters on a page already include them.
    let prior = Math.max(word(70), word(16) - 708 - DIAGNOSTIC_HISTORY);
    for (let offset = DIAGNOSTIC_PAGE; offset < raw.length; offset += 32) {
        const seq = raw.readUInt32LE(offset), type = raw.readUInt32LE(offset + 12);
        const pinned = positions.get(seq);
        if (seq <= prior || seq > word(16) - 708 || !type || type > types ||
            (pinned !== undefined && raw.compare(raw, pinned, pinned + 32, offset, offset + 32) !== 0))
            throw new HttpError(400, 'invalid', 'Invalid diagnostic history.');
        prior = seq;
    }
    const hash = crypto.createHash('sha256').update(raw).digest('hex');
    const name = path.join(DIAGNOSTIC_DIR, hash + '.h3d.gz');
    // Repack to discard gzip metadata. The trailer contains the CRC of the accepted bytes.
    const gz = zlib.gzipSync(raw, { level: 3 });
    fs.mkdirSync(DIAGNOSTIC_DIR, { recursive: true });
    if (!fs.existsSync(name)) {
        // Even if the operator is offline, stay below 64 MiB. Leave rejected reports on the client.
        reserveTelemetry(gz.length, true);
        publishTelemetry(name, gz);
    }
    diagnosticLast.set(account.xuid, now);
    return [200, { received: gz.readUInt32LE(gz.length - 8) }];
}

function routeBotRecording(req, rawBuf) {
    const account = authAccount(req);
    const now = Date.now();
    const last = botRecordingLast.get(account.xuid) || 0;
    if (BOT_TELEMETRY_MIN_INTERVAL_MS > 0 && now - last < BOT_TELEMETRY_MIN_INTERVAL_MS)
        throw new HttpError(429, 'rate_limited', 'Recording upload rate limited.');
    if (!Buffer.isBuffer(rawBuf) || !rawBuf.length)
        throw new HttpError(400, 'invalid', 'Recording payload too small.');
    if (rawBuf.length > BOT_RECORDING_MAX_BYTES)
        throw new HttpError(413, 'payload_too_large', 'Recording exceeds 1.5 MB limit.');

    const enc = String(req.headers['content-encoding'] || '').trim().toLowerCase();
    let raw, gzBuf;
    if (enc === 'gzip') {
        try {
            raw = zlib.gunzipSync(rawBuf, { maxOutputLength: BOT_RECORDING_MAX_RAW_BYTES });
        } catch {
            throw new HttpError(400, 'invalid', 'Invalid or oversized gzip stream.');
        }
        gzBuf = rawBuf;
    } else if (!enc || enc === 'identity') {
        raw = rawBuf;
        gzBuf = zlib.gzipSync(rawBuf);
    } else {
        throw new HttpError(415, 'unsupported_encoding', 'Only gzip or raw BREC recordings are accepted.');
    }

    if (raw.length < 44 || raw.readUInt32LE(0) !== 0x43455242)
        throw new HttpError(400, 'invalid', 'Missing BREC magic header.');
    const version = raw.readUInt16LE(4);
    const headerSize = raw.readUInt16LE(6);
    if (version !== 1 || headerSize < 44 || headerSize > raw.length)
        throw new HttpError(400, 'invalid', 'Unsupported BREC version or header.');
    // Only the chunk ordinal and payload length vary within a BREC v1 recording.
    // Verify the chain before reserving space or acknowledging the upload.
    let chunks = 0;
    for (let offset = 0; offset < raw.length; ++chunks) {
        if (chunks >= 64 || raw.length - offset < headerSize ||
            raw.readUInt16LE(offset + 24) !== chunks ||
            raw.compare(raw, 0, 24, offset, offset + 24) ||
            raw.compare(raw, 26, 32, offset + 26, offset + 32) ||
            raw.compare(raw, 36, 44, offset + 36, offset + 44))
            throw new HttpError(400, 'invalid', 'Inconsistent recording chunks.');
        const bytes = raw.readUInt32LE(offset + 32);
        if (!bytes || bytes > raw.length - offset - headerSize)
            throw new HttpError(400, 'invalid', 'Incomplete recording chunk.');
        offset += headerSize + bytes;
    }
    const mapId = raw.readInt32LE(8);
    const layoutHash = raw.readUInt32LE(12);
    const engine = raw.readInt32LE(16);
    const started = raw.readInt32LE(20);
    const teamGame = raw.readUInt8(26) !== 0;
    const authority = raw.readUInt8(27) !== 0;
    if (mapId < 0 || mapId > 1000000 || engine < 0 || engine > 32)
        throw new HttpError(400, 'invalid', 'Invalid BREC map or engine.');

    const durationHeader = Math.trunc(Number(req.headers['x-bot-duration'] || 0));
    const durationSec = Number.isFinite(durationHeader) ? Math.max(0, Math.min(14400, durationHeader)) : 0;
    const stamp = botTrueSkillStamp(account.xuid);
    const playerHash = botPlayerHash(account.xuid);
    const tag = `${now}_${playerHash}_m${mapId}_e${engine}_${crypto.randomBytes(3).toString('hex')}`;
    const meta = {
        version: 1,
        receivedAt: new Date(now).toISOString(),
        playerHash,
        client: clientOf(req),
        trueskill: stamp,
        mapId,
        layoutHash,
        engine,
        started,
        teamGame,
        authority,
        durationSec,
        compressedBytes: gzBuf.length,
        uncompressedBytes: raw.length,
        chunks,
        uncompressedSha256: crypto.createHash('sha256').update(raw).digest('hex'),
    };

    ensureBotTelemetryDirs();
    const metadata = JSON.stringify(meta);
    reserveTelemetry(gzBuf.length + Buffer.byteLength(metadata), false, 2);
    publishTelemetry(path.join(BOT_RECORDINGS_DIR, tag + '.rec.gz'), gzBuf,
        [path.join(BOT_RECORDINGS_DIR, tag + '.meta.json'), metadata]);
    botRecordingLast.set(account.xuid, now);
    return [200, { ok: true, bytes: gzBuf.length, skillBand: stamp.skillBand }];
}

// POST /xlive/v1/achievements {"achievements":[{"id":<n>,"earned":<unix seconds>},...]}: the signed-in player's
// earned achievements, all of them each time. Ids are the game's (1..255); one that is not a Halo 3 achievement (the
// 79 of the game's SPA) is not kept; a time that can't be right (before 2007 or in the future) becomes now. One earned
// already keeps its earliest time. The answer lists every one kept for the player, so a game on a new PC or a profile
// made again gets them back (from v0.21: older games read only `count`).
const HALO3_ACHIEVEMENT_IDS = new Set([6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
    31, 32, 33, 34, 35, 36, 37, 38, 40, 42, 43, 44, 45, 46, 48, 49,
    ...Array.from({ length: 92 - 51 + 1 }, (_, i) => 51 + i)]);
function routeAchievements(req, body) {
    const account = authAccount(req);
    const list = Array.isArray(body.achievements) ? body.achievements : null;
    if (!list || list.length > MAX_ACHIEVEMENTS)
        throw new HttpError(400, 'invalid', 'Expected up to 128 achievements.');
    const nowSeconds = Math.floor(Date.now() / 1000);
    const earned = { ...(achievementsOf.get(account.xuid) || {}) };
    let changed = false;
    for (const item of list) {
        const id = item && item.id;
        if (!Number.isInteger(id) || id < 1 || id > 255)
            throw new HttpError(400, 'invalid', 'Achievement ids are 1 to 255.');
        if (!HALO3_ACHIEVEMENT_IDS.has(id))
            continue;
        let t = Number(item.earned);
        if (!Number.isFinite(t) || t < 1167609600 || t > nowSeconds + 86400) // 2007-01-01
            t = nowSeconds;
        t = Math.floor(t);
        if (earned[id] === undefined || t < earned[id]) {
            earned[id] = t;
            changed = true;
        }
    }
    if (Object.keys(earned).length > MAX_ACHIEVEMENTS)
        throw new HttpError(400, 'invalid', 'Expected up to 128 achievements.');
    if (changed) {
        achievementsOf.set(account.xuid, earned);
        saveAchievements();
    }
    const kept = Object.keys(earned).map(Number).filter((id) => HALO3_ACHIEVEMENT_IDS.has(id)).sort((a, b) => a - b);
    return [200, { count: Object.keys(earned).length, achievements: kept.map((id) => ({ id, earned: earned[id] })) }];
}

// ---------------------------------------------------------------------------------------------------------------
// Beta builds: unreleased builds of the game for invited players only. The Windows launcher asks for them
// (port/packaging/update-windows.ps1); the game itself never does, and a launcher without a code never calls these.
//
// A player is invited with an access code, made with deploy/beta.js. A code names the build lines ("channels") it
// opens, and belongs to the first account that uses it: the launcher sends the player's own sign-in token (the one
// the game keeps on their PC), so a code that is passed on does not work for anyone else.
//
// The builds are the releases of a private GitHub repository, tagged vX.Y.Z-<channel>.<N>. This server reads that
// repository with a token of its own and, for a player whose code is good, hands out GitHub's own signed link to a
// file. The file itself goes from GitHub to the player and never through this server. The link is not a secret that
// reliably dies: GitHub's delivery network can keep serving a used link past its signed hour (see README).
//
//   POST /beta/v1/redeem   {"code":"..."}            -> {"gamertag","channels":[{"id","name"}]}
//   GET  /beta/v1/release?channel=<id>               -> {"channel":{"id","name"},"release":null | {"tag_name","body",
//                                                        "assets":[{"name","size","path"}]}}
//   GET  /beta/v1/asset?channel=<id>&id=<asset id>   -> {"url","name","size"}
// Every one takes "Authorization: Bearer <account token>"; the two GETs take the code in "X-Halo3-Beta-Code".
// A refusal is a 401, 403, 429 or 503 with {"error","detail"}; the detail is shown to the player as it is.
//
// Files in DATA_DIR:
//   beta.json          the build lines and the codes. Only deploy/beta.js writes it; it is read again when it changes.
//   beta-use.json      which account each code belongs to and when it was last used. Only this server writes it.
//   beta-log.ndjson    one line for everything that happened to a code
//   beta-github.token  the token that reads the private repository (or BETA_GITHUB_TOKEN)
// Environment: BETA_REPO (default below; beta.json's "repo" wins), BETA_GITHUB_API (a stand-in for GitHub, for tests).
const BETA_FILE = path.join(DATA_DIR, 'beta.json');
const BETA_USE_FILE = path.join(DATA_DIR, 'beta-use.json');
const BETA_LOG_FILE = path.join(DATA_DIR, 'beta-log.ndjson');
const BETA_TOKEN_FILE = path.join(DATA_DIR, 'beta-github.token');
const BETA_REPO = process.env.BETA_REPO || 'madebyjordan/halo-3-reloaded-beta';
const BETA_GITHUB_API = (process.env.BETA_GITHUB_API || 'https://api.github.com').replace(/\/+$/, '');
const BETA_LIST_MS = 60000; // how long the list of builds is trusted before GitHub is asked again
const BETA_GUESSES = 10; // wrong codes one address or one account may try in an hour
const BETA_TAG = /^v(\d{1,4})\.(\d{1,4})\.(\d{1,4})-([a-z][a-z0-9]{0,15})\.(\d{1,5})$/;
const BETA_CHANNEL = /^[a-z][a-z0-9]{0,15}$/;
const BETA_ASSET_NAME = /^[A-Za-z0-9][A-Za-z0-9._-]{0,79}$/;

let betaAdminCache = { stamp: '', data: { repo: BETA_REPO, channels: {}, codes: {} } };
function betaAdmin() {
    let st;
    try {
        st = fs.statSync(BETA_FILE);
    } catch {
        return { repo: BETA_REPO, channels: {}, codes: {} };
    }
    const stamp = `${st.mtimeMs}:${st.size}`;
    if (stamp !== betaAdminCache.stamp) {
        let data = { repo: BETA_REPO, channels: {}, codes: {} };
        try {
            const raw = JSON.parse(fs.readFileSync(BETA_FILE, 'utf8'));
            if (raw && typeof raw === 'object') {
                if (/^[\w.-]{1,64}\/[\w.-]{1,64}$/.test(String(raw.repo || '')))
                    data.repo = raw.repo;
                if (raw.channels && typeof raw.channels === 'object')
                    data.channels = raw.channels;
                if (raw.codes && typeof raw.codes === 'object')
                    data.codes = raw.codes;
            }
        } catch (e) {
            log('beta: beta.json could not be read:', e.message); // nobody gets in until it is mended
        }
        betaAdminCache = { stamp, data };
    }
    return betaAdminCache.data;
}

const betaUse = new Map(); // code -> { xuid, gamertag, firstUsed, lastUsed, launcher, tag, downloads }
try {
    for (const [code, use] of Object.entries(JSON.parse(fs.readFileSync(BETA_USE_FILE, 'utf8'))))
        betaUse.set(code, use);
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}
let betaUseTimer = null;
function writeBetaUseFile() {
    betaUseTimer = null;
    const tmp = BETA_USE_FILE + '.tmp';
    fs.writeFileSync(tmp, JSON.stringify(Object.fromEntries(betaUse), null, 1), { mode: 0o600 });
    fs.renameSync(tmp, BETA_USE_FILE);
}
function saveBetaUse() {
    if (!betaUseTimer)
        betaUseTimer = setTimeout(writeBetaUseFile, 200);
}

function betaLog(event, fields) {
    const line = JSON.stringify({ at: new Date().toISOString(), event, ...fields }) + '\n';
    try {
        if (fs.existsSync(BETA_LOG_FILE) && fs.statSync(BETA_LOG_FILE).size > 1048576)
            fs.renameSync(BETA_LOG_FILE, BETA_LOG_FILE + '.1');
        fs.appendFileSync(BETA_LOG_FILE, line, { mode: 0o600 });
    } catch (e) {
        log('beta: log not written:', e.message);
    }
    log('beta', event, JSON.stringify(fields));
}

// A code as it is kept: capitals and digits only, so it can be typed with or without its dashes.
const betaCode = (text) => String(text || '').toUpperCase().replace(/[^A-Z0-9]/g, '').slice(0, 32);

const betaWrong = new Map(); // address or xuid -> times of wrong codes
function betaGuessing(key, add) {
    const list = (betaWrong.get(key) || []).filter((t) => now() - t < 3600000);
    if (add)
        list.push(now());
    if (list.length)
        betaWrong.set(key, list);
    else
        betaWrong.delete(key);
    return list.length;
}

// The channels a code opens now: [{ id, name }].
function betaChannels(admin, entry) {
    return (Array.isArray(entry.channels) ? entry.channels : [])
        .filter((id) => BETA_CHANNEL.test(String(id)) && admin.channels[id] && !admin.channels[id].closed)
        .map((id) => ({ id, name: String(admin.channels[id].name || id).slice(0, 24) }));
}

// The account and the code of a request, or a refusal. The first account to use a code keeps it.
function betaAccess(req, rawCode) {
    // Not authAccount: that notes which game an account plays with, and a launcher is not a game.
    const bearer = /^Bearer (\S+)$/.exec(req.headers.authorization || '');
    const account = bearer && byToken.get(sha256(bearer[1]));
    if (!account)
        throw new HttpError(401, 'unauthorized', 'Play Halo 3 Online once with this gamertag, then enter the code again.');
    const code = betaCode(rawCode);
    const admin = betaAdmin();
    const entry = code.length >= 6 && Object.prototype.hasOwnProperty.call(admin.codes, code) ? admin.codes[code] : null;
    // Guessing is slowed down, but never the player whose code it already is (somebody else on their
    // network may be the one guessing).
    const theirs = entry && betaUse.has(code) && betaUse.get(code).xuid === account.xuid;
    if (!theirs && (betaGuessing(req.clientIp, false) >= BETA_GUESSES || betaGuessing(account.xuid, false) >= BETA_GUESSES))
        throw new HttpError(429, 'slow_down', 'Too many wrong codes. Wait an hour and try again.');
    if (!entry) {
        betaGuessing(req.clientIp, true);
        betaGuessing(account.xuid, true);
        betaLog('wrong code', { gamertag: account.gamertag, xuid: account.xuid });
        throw new HttpError(403, 'code_unknown', "That code isn't right. Check it and try again.");
    }
    const who = { code, for: entry.for || '', gamertag: account.gamertag, xuid: account.xuid };
    if (entry.revoked) {
        betaLog('refused: switched off', who);
        throw new HttpError(403, 'code_revoked', 'This access code has been switched off.');
    }
    let use = betaUse.get(code);
    if (use && entry.reset && !(use.firstUsed > entry.reset))
        use = undefined; // unlocked since: whoever uses it next keeps it
    if (use && use.xuid !== account.xuid) {
        betaLog('refused: belongs to another player', { ...who, owner: use.gamertag });
        throw new HttpError(403, 'code_taken', 'This access code belongs to another player. Ask for one of your own.');
    }
    if (!use) {
        use = { xuid: account.xuid, gamertag: account.gamertag, firstUsed: now(), downloads: 0 };
        betaUse.set(code, use);
        betaLog('first use', who);
    }
    use.gamertag = account.gamertag;
    use.lastUsed = now();
    const launcher = String(req.headers['x-halo3-launcher'] || '').trim();
    if (/^[0-9A-Za-z_.+-]{1,40}$/.test(launcher))
        use.launcher = launcher; // the build this player's launcher is on
    saveBetaUse();
    return { account, code, entry, use, admin, who };
}

function betaToken() {
    if (process.env.BETA_GITHUB_TOKEN)
        return process.env.BETA_GITHUB_TOKEN.trim();
    try {
        return fs.readFileSync(BETA_TOKEN_FILE, 'utf8').trim();
    } catch {
        return '';
    }
}

async function betaGitHub(pathAndQuery, accept) {
    const token = betaToken();
    if (!token)
        throw new HttpError(503, 'unavailable', 'Beta builds are not set up on this server yet.');
    const control = new AbortController();
    const timer = setTimeout(() => control.abort(), 8000);
    try {
        return await fetch(BETA_GITHUB_API + pathAndQuery, {
            headers: { Authorization: 'Bearer ' + token, Accept: accept, 'User-Agent': 'halo3-online-server',
                'X-GitHub-Api-Version': '2022-11-28' },
            redirect: 'manual', signal: control.signal,
        });
    } catch (e) {
        log('beta: GitHub did not answer:', e.message);
        throw new HttpError(503, 'unavailable', 'The beta builds could not be reached. Try again in a minute.');
    } finally {
        clearTimeout(timer);
    }
}

// The newest build of every channel: channel id -> { tag_name, name, body, published_at, assets: [{ id, name, size }] }.
// Kept a minute; when GitHub does not answer, the last list is used for up to an hour.
let betaList = { repo: '', at: 0, builds: new Map() };
async function betaBuilds(repo, fresh) {
    if (betaList.repo === repo && !fresh && now() - betaList.at < BETA_LIST_MS)
        return betaList.builds;
    let res;
    try {
        res = await betaGitHub(`/repos/${repo}/releases?per_page=100`, 'application/vnd.github+json');
        if (res.status !== 200) {
            log('beta: GitHub answered', res.status, 'to the list of builds');
            throw new HttpError(503, 'unavailable', 'The beta builds could not be reached. Try again in a minute.');
        }
    } catch (e) {
        if (betaList.repo === repo && now() - betaList.at < 3600000)
            return betaList.builds;
        throw e;
    }
    const builds = new Map();
    const order = new Map();
    for (const r of await res.json()) {
        const m = !r.draft && BETA_TAG.exec(String(r.tag_name || ''));
        if (!m)
            continue;
        // version first, then the build number within it
        const key = [+m[1], +m[2], +m[3], +m[5]];
        const best = order.get(m[4]);
        const differs = best ? key.findIndex((n, i) => n !== best[i]) : 0;
        if (best && (differs < 0 || key[differs] < best[differs]))
            continue;
        order.set(m[4], key);
        builds.set(m[4], {
            tag_name: r.tag_name, name: String(r.name || ''), body: String(r.body || ''), published_at: r.published_at || '',
            assets: (Array.isArray(r.assets) ? r.assets : [])
                .filter((a) => a && a.state !== 'new' && BETA_ASSET_NAME.test(String(a.name)) && Number.isInteger(a.id))
                .map((a) => ({ id: a.id, name: a.name, size: +a.size || 0 })),
        });
    }
    betaList = { repo, at: now(), builds };
    return builds;
}

async function routeBeta(req, m, p, url, body) {
    if (m === 'POST' && p === '/beta/v1/redeem') {
        const { account, entry, admin, who } = betaAccess(req, body.code);
        const channels = betaChannels(admin, entry);
        if (!channels.length) {
            betaLog('refused: beta finished', who);
            throw new HttpError(403, 'beta_closed', 'The beta this code was for has finished.');
        }
        betaLog('code checked', { ...who, channels: channels.map((c) => c.id) });
        return [200, { gamertag: account.gamertag, channels }];
    }
    if (m === 'GET' && (p === '/beta/v1/release' || p === '/beta/v1/asset')) {
        const { entry, use, admin, who } = betaAccess(req, req.headers['x-halo3-beta-code']);
        const asked = String(url.searchParams.get('channel') || '');
        const open = betaChannels(admin, entry);
        let channel = open.find((c) => c.id === asked);
        // A line that another has taken over (beta.js move): a code that opens the new line is answered with it,
        // and the launcher follows the new line from then on. A launcher older than the old line's last build (an
        // earlier build of it, or a release from before it) is first given that last build, as only a launcher
        // that knows about moving can follow the move.
        const next = !channel && BETA_CHANNEL.test(asked) && admin.channels[asked] && admin.channels[asked].next;
        if (next && open.some((c) => c.id === next)) {
            const last = (await betaBuilds(admin.repo, false)).get(asked);
            const launcher = String(req.headers['x-halo3-launcher'] || '').trim();
            const build = BETA_TAG.exec(launcher);
            const release = /^v(\d{1,4})\.(\d{1,4})\.(\d{1,4})(?:-\d+-g[0-9a-f]+)?$/.exec(launcher);
            const lastAt = last && BETA_TAG.exec(last.tag_name);
            const before = (m) => [1, 2, 3].reduce((r, i) => r !== 0 ? r : Math.sign(+m[i] - +lastAt[i]), 0) < 0;
            const behind = lastAt && (build ? build[4] === asked && build[0] !== last.tag_name : release && before(release));
            channel = behind
                ? { id: asked, name: String(admin.channels[asked].name || asked).slice(0, 24) }
                : open.find((c) => c.id === next);
        }
        if (!channel) {
            betaLog('refused: beta finished', { ...who, channel: String(url.searchParams.get('channel') || '').slice(0, 16) });
            throw new HttpError(403, 'beta_closed', 'This beta has finished.');
        }
        let build = (await betaBuilds(admin.repo, false)).get(channel.id);
        if (p === '/beta/v1/release') {
            if (build && use.tag !== build.tag_name) {
                use.tag = build.tag_name; // the newest build this player has been told of
                saveBetaUse();
            }
            return [200, {
                channel,
                release: build ? {
                    tag_name: build.tag_name, name: build.name, body: build.body, published_at: build.published_at,
                    assets: build.assets.map((a) => ({ name: a.name, size: a.size,
                        path: `/beta/v1/asset?channel=${channel.id}&id=${a.id}` })),
                } : null,
            }];
        }
        // Only a file of the channel's newest build is handed out: a code never reaches another channel's files.
        const id = +url.searchParams.get('id');
        let asset = build && build.assets.find((a) => a.id === id);
        if (!asset) {
            build = (await betaBuilds(admin.repo, true)).get(channel.id);
            asset = build && build.assets.find((a) => a.id === id);
        }
        if (!asset)
            throw new HttpError(403, 'gone', 'That build has been replaced by a newer one. Check for an update again.');
        const res = await betaGitHub(`/repos/${admin.repo}/releases/assets/${asset.id}`, 'application/octet-stream');
        const link = res.headers.get('location') || '';
        const allowed = BETA_GITHUB_API.startsWith('http://') ? /^https?:\/\//i : /^https:\/\//i;
        if (res.status !== 302 || !allowed.test(link)) {
            log('beta: GitHub answered', res.status, 'to a request for', asset.name);
            throw new HttpError(503, 'unavailable', 'The beta build could not be fetched. Try again in a minute.');
        }
        if (!/\.sha256$/.test(asset.name)) {
            use.downloads = (use.downloads || 0) + 1;
            saveBetaUse();
            betaLog('download', { ...who, channel: channel.id, tag: build.tag_name, file: asset.name });
        }
        return [200, { url: link, name: asset.name, size: asset.size }];
    }
    throw new HttpError(404, 'not_found', 'No such route.');
}

function routeWeb(p, url) {
    if (p === '/web/v1/players') {
        // gamertag search: names that start with the text first, then names that contain it
        const q = String(url.searchParams.get('q') || '').trim().toLowerCase().slice(0, 16);
        if (!q)
            return [200, { players: [] }];
        const found = [...accounts.values()]
            .map((a) => ({ a, at: a.gamertag.toLowerCase().indexOf(q) }))
            .filter((x) => x.at >= 0 && !offensiveGamertag(x.a.gamertag))
            .sort((x, y) => (x.at > 0) - (y.at > 0) || x.a.gamertag.localeCompare(y.a.gamertag))
            .slice(0, 8)
            .map((x) => ({ gamertag: x.a.gamertag, hasStats: stats.has(x.a.xuid) || odstCareers.has(x.a.xuid) }));
        return [200, { players: found }];
    }
    const pm = /^\/web\/v1\/players\/([^/]{1,48})$/.exec(p);
    if (pm) {
        let name = '';
        try {
            name = decodeURIComponent(pm[1]).trim().toLowerCase();
        } catch { /* a broken escape finds nobody */ }
        const account = byName.get(name);
        if (!account || offensiveGamertag(account.gamertag))
            throw new HttpError(404, 'not_found', 'No player with that gamertag.');
        return [200, serviceRecord(account)];
    }
    if (p === '/web/v1/leaderboard') {
        const rows = [];
        for (const [xuid, views] of stats) {
            const account = accounts.get(xuid);
            const g = views[1] || {}, custom = views[3] || {};
            const games = { ranked: statNumber(g[10]), social: statNumber(g[13]), custom: statNumber(custom[1]) };
            const played = games.ranked + games.social + games.custom;
            if (!account || !played || offensiveGamertag(account.gamertag))
                continue; // only players who have played a game
            rows.push({
                gamertag: account.gamertag, online: !!online(xuid), exp: statNumber(g[4]), expPenalty: statNumber(g[5]),
                highestSkill: statNumber(g[7]), played, games, lastPlayed: statDate(g[8]),
            });
        }
        rows.sort((a, b) => (b.exp - b.expPenalty) - (a.exp - a.expPenalty) || b.highestSkill - a.highestSkill ||
            b.played - a.played || a.gamertag.localeCompare(b.gamertag));
        // every player who has played (the website sorts them itself, by other columns too); the cap only keeps the
        // reply sane, and total is always the true count
        return [200, { players: rows.slice(0, 2000), total: rows.length }];
    }
    throw new HttpError(404, 'not_found', 'No such route.');
}

function storageAddress(req) {
    if (PUBLIC_IP)
        return Promise.resolve(PUBLIC_IP);
    const host = String(req.headers['x-forwarded-host'] || req.headers.host || '').replace(/:\d+$/, '');
    if (net.isIPv4(host))
        return Promise.resolve(host);
    return new Promise((resolve) => dns.lookup(host, { family: 4 }, (err, address) => resolve(err ? '' : address)));
}

async function handleApi(req, res, raw) {
    const url = new URL(req.url, 'http://x');
    const p = url.pathname;
    const P = p.toUpperCase();
    let body = {};
    if (raw.length) {
        try {
            body = JSON.parse(raw);
        } catch {
            throw new HttpError(400, 'invalid', 'Malformed JSON.');
        }
        if (!body || typeof body !== 'object')
            body = {};
    }
    if (req.managerAction)
        return routeManager(req, res, body);
    const version = +(req.headers['x-halo3-protocol-version'] || PROTOCOL_VERSION);
    req.title = requestTitle(req, p, body);
    const T = `/xlive/v1/titles/${req.title}`;
    const m = req.method;

    if (m === 'GET' && p.startsWith('/web/'))
        return routeWeb(p, url);
    if (m === 'GET' && p === '/status') {
        const notice = activeNotice();
        const on = onlinePlayers();
        return [200, {
            playersOnline: on.length,
            playersOnlineByGame: { halo3: on.filter((x) => x.title === TITLE).length,
                odst: on.filter((x) => x.title === ODST_TITLE).length },
            sessions: sessions.size, relayConsoles: relayByMac.size, accounts: accounts.size,
            dataThisMonthMB: Math.round(usage.bytes / 10485.76) / 100, monthlyLimitMB: MONTHLY_BYTES / 1048576,
            ...(notice ? { notice } : {}),
        }];
    }
    if (m === 'POST' && p === '/xlive/v1/accounts') {
        if (version > PROTOCOL_VERSION)
            throw new HttpError(426, 'upgrade', 'This server is older than your game.');
        return routeAccounts(req, body);
    }
    if (m === 'POST' && p === '/xlive/v1/players')
        return routePlayers(req, body);
    if (m === 'POST' && p === '/xlive/v1/relay/ticket')
        return routeRelayTicket(req);
    if (m === 'POST' && p === '/xlive/v1/achievements')
        return routeAchievements(req, body);
    if (m === 'POST' && p === '/xlive/v1/bots/telemetry')
        return routeBotTelemetry(req, body);
    if (m === 'POST' && p === '/xlive/v1/players/ports') {
        // cross-play: which game each player of a lobby plays with ("halo3online", "other"; "unknown" for an
        // xuid with no account here, such as a bot), so a Halo 3 Online host adds no bots for another port's player
        authAccount(req);
        const xuids = (Array.isArray(body.xuids) ? body.xuids : []).filter((x) => HEX16.test(String(x))).slice(0, 32);
        const ports = {};
        for (const x of xuids) {
            const xuid = upper(x);
            ports[xuid] = accounts.has(xuid) ? clientFor(xuid).port : 'unknown';
        }
        return [200, { ports }];
    }
    if (m === 'GET' && P === `${T}/SERVERS`.toUpperCase()) {
        authAccount(req);
        const address = await storageAddress(req);
        if (!address)
            throw new HttpError(503, 'unavailable', 'Title storage address unknown.');
        return [200, { servers: [{ address, port: STORAGE_PORT, flags: 0, description: '' }] }];
    }
    if (m === 'POST' && P === `${T}/SESSIONS`.toUpperCase())
        return routeCreate(req, body);
    if (m === 'POST' && P === `${T}/SESSIONS/SEARCH`.toUpperCase())
        return routeSearch(req, body);
    if (m === 'POST' && P === `${T}/STATS/READ`.toUpperCase()) {
        authAccount(req);
        if (req.title === ODST_TITLE) // nothing kept for ODST: every player starts from zero, as on its disc
            return [200, { views: (Array.isArray(body.specs) ? body.specs : []).slice(0, 8)
                .map((spec) => ({ viewId: spec ? Number(spec.viewId) || 0 : 0, rows: [] })) }];
        return routeStatsRead(body);
    }
    const sm = new RegExp(`^${T}/sessions/([0-9A-Fa-f]{16})(?:/([a-z]+))?$`, 'i').exec(p);
    if (sm) {
        const sid = upper(sm[1]);
        const other = sessions.get(sid);
        if (other && other.title !== (req.title || TITLE))
            throw new HttpError(404, 'not_found', 'No such session.'); // the other game's session
        if (!sm[2] && m === 'GET') {
            authAccount(req);
            return [200, full(sessionFor(sid))];
        }
        if (!sm[2] && m === 'DELETE') {
            const account = authAccount(req);
            const s = sessions.get(sid);
            if (s) {
                requireHost(account, s);
                deleteSession(sid, 'deleted by host');
            }
            return [200, {}];
        }
        if (sm[2] && m === 'POST')
            return routeSession(req, sid, sm[2].toLowerCase(), body);
    }
    if (m === 'GET' && p === '/xlive/v1/friends')
        return routeFriends(req);
    const fm = /^\/xlive\/v1\/friends\/(request|answer|remove)$/.exec(p);
    if (fm && m === 'POST')
        return routeFriendAction(req, fm[1], body);
    if (m === 'POST' && p.startsWith('/xlive/v1/social/'))
        return routeSocial(req, p.slice('/xlive/v1/social/'.length), body);
    if (m === 'GET' && p === '/xlive/v1/invites/poll') {
        req.guideSocial = url.searchParams.get('social') === '1';
        return routeInvites(req, 'poll', body);
    }
    const im = /^\/xlive\/v1\/invites\/(send|ack)$/.exec(p);
    if (im && m === 'POST')
        return routeInvites(req, im[1], body);
    if (p.startsWith('/beta/v1/'))
        return routeBeta(req, m, p, url, body);
    throw new HttpError(404, 'not_found', 'No such route.');
}

const apiHandler = (req, res) => {
    const path0 = String(req.url || '').split('?')[0];
    req.managerAction = MANAGER_ROUTE.exec(path0)?.[1];
    if (req.managerAction) {
        res.setHeader('Cache-Control', 'no-store');
        res.setHeader('Vary', 'Origin');
        const origin = req.headers.origin;
        if ((origin && !MOTD_ORIGINS.has(origin)) || (!origin && req.method !== 'GET')) {
            res.writeHead(403).end();
            return;
        }
        if (origin) {
            res.setHeader('Access-Control-Allow-Origin', origin);
            res.setHeader('Access-Control-Allow-Credentials', 'true');
        }
        if (req.method === 'OPTIONS') {
            res.writeHead(204, { 'Access-Control-Allow-Methods': req.managerAction === 'motd' ? 'GET, POST' : 'POST',
                'Access-Control-Allow-Headers': 'Content-Type, X-MOTD-CSRF' }).end();
            return;
        }
    }
    const isBotRecording = req.method === 'POST' && path0 === '/xlive/v1/bots/recordings';
    const isDiagnostics = req.method === 'POST' && path0 === '/xlive/v1/diagnostics';
    const maxBytes = isDiagnostics ? 416 * 1024 : isBotRecording ? BOT_RECORDING_MAX_BYTES : req.managerAction === 'motd' ? 88 * 1024 :
        req.managerAction ? 4096 : 65536;
    const chunks = [];
    let size = 0;
    let tooLarge = false;
    req.on('data', (c) => {
        size += c.length;
        if (size > maxBytes) {
            tooLarge = true;
            if ((!isBotRecording && !isDiagnostics && !req.managerAction) || size > maxBytes * 2)
                req.destroy();
        } else if (!tooLarge) {
            chunks.push(c);
        }
    });
    req.on('end', async () => {
        req.clientIp = String(req.headers['x-forwarded-for'] || req.socket.remoteAddress || '').split(',')[0].trim();
        let status, body;
        try {
            if (req.managerAction) {
                if (req.method !== 'POST' && !(req.method === 'GET' && req.managerAction === 'motd'))
                    throw new HttpError(405, 'method_not_allowed', 'Unsupported admin request.');
                if (req.method === 'POST' && !/^application\/json(?:\s*;|$)/i.test(req.headers['content-type'] || ''))
                    throw new HttpError(415, 'invalid', 'Send JSON.');
            }
            if (tooLarge)
                throw new HttpError(413, 'payload_too_large', 'Request body exceeds limit.');
            if (isDiagnostics)
                [status, body] = routeDiagnostics(req, Buffer.concat(chunks));
            else if (isBotRecording)
                [status, body] = routeBotRecording(req, Buffer.concat(chunks));
            else
                [status, body] = await handleApi(req, res, Buffer.concat(chunks).toString('utf8'));
        } catch (e) {
            if (e instanceof HttpError) {
                status = e.status;
                body = e.body;
            } else {
                log('error', req.method, req.url, e.stack);
                status = 500;
                body = { error: 'server_error', detail: 'Server error.' };
            }
        }
        const text = JSON.stringify(body);
        const headers = { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(text) };
        if (path0.startsWith('/xlive/v1/social/') || path0 === '/xlive/v1/invites/poll')
            headers['Cache-Control'] = 'private, no-store';
        if (path0 === '/status' || path0.startsWith('/web/')) {
            // public, read-only numbers the website (halo3online.net) reads from the visitor's browser
            headers['Access-Control-Allow-Origin'] = '*';
            headers['Cache-Control'] = 'public, max-age=30';
        }
        res.writeHead(status, headers);
        res.end(text);
        countOut(text.length + 120);
        if (VERBOSE)
            log('api', req.clientIp, req.method, req.url, status);
    });
};
const api = TLS_CERT
    ? require('https').createServer({ cert: fs.readFileSync(TLS_CERT), key: fs.readFileSync(TLS_KEY) }, apiHandler)
    : http.createServer(apiHandler);
api.keepAliveTimeout = 30000;
api.headersTimeout = 35000;

// ---------------------------------------------------------------------------------------------------------------
// H3RL UDP relay (big-endian): REGISTER/ACK tells each console its public address; PUNCH_REQUEST introduces two
// consoles so they can connect directly; DATA is forwarded unchanged when they cannot.

const RELAY_MAGIC = 0x4833524c;
const relay = dgram.createSocket('udp4');
const macHex = (b, off) => b.subarray(off, off + 6).toString('hex').toUpperCase();

function relayHeader(type, macBuf) {
    const b = Buffer.alloc(12);
    b.writeUInt32BE(RELAY_MAGIC, 0);
    b[4] = 1;
    b[5] = type;
    if (macBuf)
        macBuf.copy(b, 6);
    return b;
}

function ipv4ToU32(ip) {
    return ip.split('.').reduce((n, x) => (n * 256) + (+x), 0);
}

function sendPunchPeer(to, aboutMac, about) {
    const b = Buffer.concat([relayHeader(4, Buffer.from(aboutMac, 'hex')), Buffer.alloc(6)]);
    b.writeUInt32BE(ipv4ToU32(about.address), 12);
    b.writeUInt16BE(about.port, 16);
    relay.send(b, to.port, to.address);
    countOut(b.length);
}

const registered = (mac, rinfo) => {
    const r = relayByMac.get(mac);
    return r && r.expires > now() && r.address === rinfo.address && r.port === rinfo.port ? r : null;
};

relay.on('message', (msg, rinfo) => {
    if (msg.length < 12 || msg.readUInt32BE(0) !== RELAY_MAGIC || msg[4] !== 1 || rinfo.family !== 'IPv4')
        return;
    const type = msg[5];
    const mac = macHex(msg, 6);
    if (type === 1 && msg.length >= 30) { // REGISTER
        const xuid = msg.subarray(12, 20).toString('hex').toUpperCase();
        const n = msg.readUInt16BE(28);
        if (n > 128 || msg.length < 30 + n)
            return;
        if (!checkTicket(msg.subarray(30, 30 + n).toString('latin1'), xuid))
            return;
        relayByMac.set(mac, { xuid, address: rinfo.address, port: rinfo.port, expires: now() + RELAY_REGISTRATION_MS });
        const ack = Buffer.alloc(20);
        ack.writeUInt32BE(RELAY_MAGIC, 0);
        ack[4] = 1;
        ack[5] = 2;
        ack.writeUInt32BE(ipv4ToU32(rinfo.address), 6);
        ack.writeUInt16BE(rinfo.port, 10);
        msg.copy(ack, 12, 20, 28);
        relay.send(ack, rinfo.port, rinfo.address);
        countOut(ack.length);
    } else if (type === 3 && msg.length >= 18) { // PUNCH_REQUEST
        const from = registered(mac, rinfo);
        const targetMac = macHex(msg, 12);
        const target = relayByMac.get(targetMac);
        if (!from || !target || target.expires <= now() || targetMac === mac)
            return;
        sendPunchPeer(from, targetMac, target);
        sendPunchPeer(target, mac, from);
    } else if (type === 7 && msg.length > 18) { // DATA
        if (!registered(mac, rinfo))
            return;
        const target = relayByMac.get(macHex(msg, 12));
        if (target && target.expires > now() && relayAllowed()) {
            relay.send(msg, target.port, target.address);
            countOut(msg.length);
        }
    }
});

// ---------------------------------------------------------------------------------------------------------------
// Game results: at the end of a game its host uploads the whole carnage report (game_lsp_submit_multiplayer_result,
// tu/blamlibxbox/game_lsp_statistics.cpp) to /upload_server/stats.ashx on the title storage server, as it once did to
// Bungie.net for its service records. The body: { size, version (1), uncompressed size } as three 32-bit words, then the
// zlib-compressed file. The file is a run of BLF chunks, each a 12-byte header { type, size, major, minor } and its
// data. The chunks read here (offsets from the chunk's start; sizes the game checks at compile time):
//   mpgd  game description: teams enabled at 12, unique id at 13 (8 bytes), map name at 285 (32 UTF-16 characters)
//   mpmo  matchmaking options: playlist name at 14 (32 UTF-16 characters), ranked at 78; no name in a custom game
//   mppl  players, 0x11f0 bytes: 16 of 0x11e bytes from 16: exists at 0, the configuration from the client at 10 (its
//         name: 16 UTF-16 characters; its xuid at +0x40), standing at 0x11a, final score at 0x11c
//   mps1  statistics, 0x4190 bytes: 16 of 0x418 bytes from 16: 51 game statistics, 58 medals, 49 achievements, then
//         61 damage reporting types (one per weapon or vehicle) of { active, pad, kills, deaths, betrayals, suicides,
//         headshots }. Every statistic is a halfword holding its value in the high 15 bits.
//   mps2  optional player-vs-player statistics, 0x410 bytes: 16 by 16 pairs of { kills, deaths } from 16.
// The PC port writes them in its own little-endian order, so a chunk type ('mppl') reads backwards; a port that keeps
// the console's memory writes them big-endian. Either is read.

// the game's medal statistics, in its order (g_game_results_medal_statistic_definitions, less "medeal-"; the last
// three are unused)
const MEDALS = ['extermination', 'perfection', 'multiple-kill-2', 'multiple-kill-3', 'multiple-kill-4',
    'multiple-kill-5', 'multiple-kill-6', 'multiple-kill-7', 'multiple-kill-8', 'multiple-kill-9', 'multiple-kill-10',
    '5-kills-in-a-row', '10-kills-in-a-row', '15-kills-in-a-row', '20-kills-in-a-row', '25-kills-in-a-row',
    '30-kills-in-a-row', 'sniper-kill-5', 'sniper-kill-10', 'shotgun-kill-5', 'shotgun-kill-10', 'collision-kill-5',
    'collision-kill-10', 'sword-kill-5', 'sword-kill-10', 'juggernaut-kill-5', 'juggernaut-kill-10', 'zombie-kill-5',
    'zombie-kill-10', 'human-kill-5', 'human-kill-10', 'human-kill-15', 'koth-kill-5', 'shotgun-kill-sword',
    'vehicle-impact-kill', 'vehicle-hijack', 'aircraft-hijack', 'deadplayer-kill', 'player-kill-spreeplayer',
    'spartanlaser-kill', 'stickygrenade-kill', 'sniper-kill', 'bashbehind-kill', 'bash-kill', 'flame-kill',
    'driver-assist-gunner', 'assault-bomb-planted', 'assault-player-kill-carrier', 'vip-player-kill-vip',
    'juggernaut-player-kill-juggernaut', 'oddball-carrier-kill-player', 'ctf-flag-captured',
    'ctf-flag-player-kill-carrier', 'ctf-flag-carrier-kill-player', 'infection-survive'];
// game statistics (e_game_results_statistic)
const STAT_WON = 2, STAT_TIED = 3, STAT_SCORE = 7, STAT_KILLS = 8, STAT_ASSISTS = 9, STAT_DEATHS = 10,
    STAT_BETRAYALS = 11, STAT_SUICIDES = 12, STAT_SPREE = 13;
const COMBAT_MAX = 1023; // individual kill and death counters, g_game_results_statistic_definitions
const MAX_UPLOAD = 12 + 0x9ff4; // s_webstats_upload_buffer

function blfChunk(file, type, lowest, highest, le) {
    const tag = Buffer.from(le ? [...type].reverse().join('') : type, 'latin1');
    for (let at = file.indexOf(tag); at >= 0 && at + 12 <= file.length; at = file.indexOf(tag, at + 1)) {
        const size = le ? file.readInt32LE(at + 4) : file.readInt32BE(at + 4);
        if (size >= lowest && size <= highest && at + size <= file.length)
            return file.subarray(at, at + size);
    }
    return null;
}

// UTF-16 text of at most `count` characters, to its first 0
function blfText(chunk, at, count, le) {
    if (!chunk || at + count * 2 > chunk.length)
        return '';
    const raw = Buffer.from(chunk.subarray(at, at + count * 2));
    if (!le)
        raw.swap16();
    const text = raw.toString('utf16le');
    const end = text.indexOf('\0');
    return (end >= 0 ? text.slice(0, end) : text).trim();
}

function parseGameResult(body) {
    if (body.length < 16 || body.length > MAX_UPLOAD)
        return null;
    let file = null;
    for (const inflate of [zlib.inflateSync, zlib.inflateRawSync]) {
        try {
            file = inflate(body.subarray(12), { maxOutputLength: 1 << 20 });
            break;
        } catch { /* try the other */ }
    }
    if (!file)
        return null;
    const le = !!blfChunk(file, 'mppl', 0x11f0, 0x11f0, true);
    const roster = blfChunk(file, 'mppl', 0x11f0, 0x11f0, le);
    const statistics = blfChunk(file, 'mps1', 0x4190, 0x4190, le);
    if (!roster || !statistics)
        return null;
    const description = blfChunk(file, 'mpgd', 378, 1024, le);
    const options = blfChunk(file, 'mpmo', 82, 1024, le);
    const pairs = blfChunk(file, 'mps2', 0x410, 0x410, le);
    const u16 = (b, at) => (le ? b.readUInt16LE(at) : b.readUInt16BE(at));
    const id = description && description.readBigUInt64LE(13) !== 0n
        ? description.subarray(13, 21).toString('hex')
        : crypto.createHash('sha256').update(statistics).digest('hex').slice(0, 16);
    // the game's own clock (game_results.cpp): Unix seconds when it started (its "end_reason" field, 366, set once the
    // game starts) and finished (371, after a valid flag at 370); null when either is missing or makes no sense
    const i32 = (b, at) => (le ? b.readInt32LE(at) : b.readInt32BE(at));
    const started = description && description[365] ? i32(description, 366) : 0;
    const finished = description && description[370] ? i32(description, 371) : 0;
    const game = {
        id,
        seconds: started > 0 && finished >= started && finished - started < 6 * 3600 ? finished - started : null,
        map: blfText(description, 285, 32, le),
        playlist: blfText(options, 14, 32, le),
        ranked: !!(options && options[78]),
        teams: !!(description && description[12]),
        players: [],
    };
    for (let i = 0; i < 16; i++) {
        const p = 16 + i * 0x11e, s = 16 + i * 0x418;
        if (!roster[p])
            continue;
        const stat = (k) => u16(statistics, s + k * 2) >> 1;
        const xuid = (le ? roster.readBigUInt64LE(p + 10 + 0x40) : roster.readBigUInt64BE(p + 10 + 0x40))
            .toString(16).toUpperCase().padStart(16, '0');
        const medals = {};
        MEDALS.forEach((name, m) => {
            const n = stat(51 + m);
            if (n)
                medals[name] = n;
        });
        const weapons = {};
        for (let d = 0; d < 61; d++) {
            const at = s + 316 + d * 12;
            // The container has 15 value bits but individual kill/death counters only use 10. Ignore an
            // impossible field rather than letting it inflate an otherwise good summary.
            const rawKills = u16(statistics, at + 2) >> 1, rawDeaths = u16(statistics, at + 4) >> 1;
            const kills = rawKills <= COMBAT_MAX ? rawKills : 0, deaths = rawDeaths <= COMBAT_MAX ? rawDeaths : 0;
            const headshots = u16(statistics, at + 10) >> 1;
            if (statistics[at] && (kills || deaths || headshots))
                weapons[d] = [kills, deaths, headshots];
        }
        // A second count for a saturated summary. These pairs can omit environmental deaths and include
        // friendly kills, so use them only to corroborate a count, never as the career totals themselves.
        let versus = null;
        if (pairs && (stat(STAT_KILLS) >= COMBAT_MAX || stat(STAT_DEATHS) >= COMBAT_MAX)) {
            versus = { kills: 0, deaths: 0 };
            for (let j = 0; j < 16; j++) {
                const at = 16 + (i * 16 + j) * 4;
                if (j !== i)
                    versus.kills += u16(pairs, at) >> 1;
                versus.deaths += u16(pairs, at + 2) >> 1;
            }
            versus.kills = Math.max(0, versus.kills - stat(STAT_BETRAYALS));
        }
        game.players.push({
            xuid, name: blfText(roster, p + 10, 16, le), standing: roster[p + 0x11a],
            score: le ? roster.readInt16LE(p + 0x11c) : roster.readInt16BE(p + 0x11c),
            won: stat(STAT_WON) > 0, tied: stat(STAT_TIED) > 0, kills: stat(STAT_KILLS), deaths: stat(STAT_DEATHS),
            assists: stat(STAT_ASSISTS), betrayals: stat(STAT_BETRAYALS), suicides: stat(STAT_SUICIDES),
            spree: stat(STAT_SPREE), medals, weapons, versus,
        });
    }
    return game;
}

// The game normally counts each kill/death twice (game_statborg.cpp). Some reports lose all or part of the
// breakdown. Others have a saturated summary counter and an undercount in the other column. Reconcile one
// match at a time, before adding it to either the career or the recent list. Leave the original for idle checks.
function careerPlayer(p) {
    let kills = 0, deaths = 0;
    for (const [k, d] of Object.values(p.weapons)) {
        kills += k;
        deaths += d;
    }
    if (p.kills === kills && p.deaths === deaths)
        return p;
    const total = (summary, detail, otherShort, versus) => {
        if (summary > COMBAT_MAX)
            return detail;
        if (summary === COMBAT_MAX && detail < summary && (versus === undefined || versus < summary) &&
            (otherShort || (detail > 0 && versus === detail)))
            return detail;
        return Math.max(summary, detail);
    };
    const k = total(p.kills, kills, p.deaths < deaths, p.versus?.kills);
    const d = total(p.deaths, deaths, p.kills < kills, p.versus?.deaths);
    const weapons = { ...p.weapons };
    if (k > kills || d > deaths) {
        // Damage type 0 is "unknown" (Other on the site). Keep its reported counts and headshots too.
        const [oldKills, oldDeaths, heads] = weapons[0] || [0, 0, 0];
        weapons[0] = [oldKills + k - kills, oldDeaths + d - deaths, heads];
    }
    return { ...p, kills: k, deaths: d, weapons };
}

// Each matchmaking game's result file as it came (the whole carnage report: its game type, every player's numbers and
// the game's events), kept a while in DATA_DIR/results to check matches against their game type's rules. At most
// RESULT_FILES_KEPT files (about 40 KB each), none older than GAME_KEEP_MS.
const RESULTS_DIR = path.join(DATA_DIR, 'results');
const RESULT_FILES_KEPT = 1500;
function keepResultFile(game, body, t) {
    try {
        fs.mkdirSync(RESULTS_DIR, { recursive: true });
        fs.writeFileSync(path.join(RESULTS_DIR, `${t}_${game.id}.bin`), body, { mode: 0o600 });
        const files = fs.readdirSync(RESULTS_DIR).filter((f) => /^\d+_[0-9a-f]+\.bin$/.test(f)).sort();
        files.forEach((f, i) => {
            if (i < files.length - RESULT_FILES_KEPT || t - Number(f.split('_')[0]) > GAME_KEEP_MS)
                fs.unlinkSync(path.join(RESULTS_DIR, f));
        });
    } catch (e) {
        log('game result file not kept:', e.message);
    }
}

// A game result counts once, for the players in it who have an account here, and only when it comes from the machine
// of one of those players (the storage connection has no sign-in: its address must be one a player signed in from)
// and this server saw those players in a session together. Returns why not, or null.
function routeGameResult(body, ip) {
    let game = null;
    try {
        game = parseGameResult(body);
    } catch { /* a broken file */ }
    if (!game)
        return 'not a game result';
    if (countedGames.has(game.id))
        return 'counted already';
    const seen = new Set();
    const known = game.players.filter((p) => {
        const account = accounts.get(p.xuid);
        if (seen.has(p.xuid) || !account || guestNumber(p.xuid) !== 0 || account.gamertag.toLowerCase() !== p.name.toLowerCase())
            return false;
        seen.add(p.xuid);
        return true;
    });
    if (!known.length)
        return 'no players with accounts';
    const senders = known.filter((p) => players.has(p.xuid) && players.get(p.xuid).ip === ip);
    if (!senders.length)
        return 'not sent by a player in it';
    if (senders.every((p) => titleOf(p.xuid) !== TITLE))
        return 'not a Halo 3 game'; // ODST's games are not kept in Halo 3's careers
    if (![...matches.values()].some((m) => known.every((p) => m.players.has(p.xuid))))
        return 'its players were not in a session together';
    const t = now();
    countedGames.set(game.id, t);
    for (const [id, when] of countedGames)
        if (t - when > GAME_KEEP_MS)
            countedGames.delete(id);
    const at = new Date(t).toISOString();
    for (const player of known) {
        const p = careerPlayer(player);
        const c = careers.get(p.xuid) || { games: 0, won: 0, tied: 0, kills: 0, deaths: 0, assists: 0, betrayals: 0,
            suicides: 0, headshots: 0, bestSpree: 0, score: 0, medals: {}, weapons: {}, recent: [] };
        c.games++;
        c.won += p.won ? 1 : 0;
        c.tied += p.tied ? 1 : 0;
        for (const k of ['kills', 'deaths', 'assists', 'betrayals', 'suicides'])
            c[k] += p[k];
        c.score += Math.max(0, p.score);
        c.bestSpree = Math.max(c.bestSpree, p.spree);
        let medals = 0, headshots = 0;
        for (const [name, n] of Object.entries(p.medals)) {
            c.medals[name] = (c.medals[name] || 0) + n;
            medals += n;
        }
        for (const [d, [kills, deaths, heads]] of Object.entries(p.weapons)) {
            const w = c.weapons[d] || (c.weapons[d] = [0, 0, 0]);
            w[0] += kills;
            w[1] += deaths;
            w[2] += heads;
            headshots += heads;
        }
        c.headshots += headshots;
        c.recent.unshift({ at, map: game.map, playlist: game.playlist, ranked: game.ranked, teams: game.teams,
            won: p.won, tied: p.tied, place: p.standing + 1, score: p.score, kills: p.kills, deaths: p.deaths,
            assists: p.assists, medals });
        c.recent.length = Math.min(c.recent.length, RECENT_GAMES);
        careers.set(p.xuid, c);
    }
    saveCareers();
    log('game result:', JSON.stringify(game.map), JSON.stringify(game.playlist || 'custom game'), 'for',
        known.map((p) => JSON.stringify(accounts.get(p.xuid).gamertag)).join(', '),
        ...(game.seconds === null ? [] : ['(' + game.seconds + ' s)']));
    if (game.playlist)
        keepResultFile(game, body, t);
    noteIdlePlayers(known, t);
    return null;
}

// Halo 3: ODST's results (s_blffile_webstats_campaign_result, game_lsp_submit_campaign_result), which every ODST
// machine sends at the end of each Firefight game (game over, quit or restart) and of each campaign mission won.
// The PC ports' layout: little-endian, with Halo 3's game_options shape ('gmop', the options at +0x10), the scoring
// ('cmrp', s_campaing_metagame_globals at +0x10) and the deaths ('cmrs', at +0x10). It names no xuid or gamertag:
// the options say which machine sent it and which machine each player is on. The numbers are those of ODST's own
// post-game screen (c_gui_campaign_metagame_data::get_integer_value).
const ODST_GMOP_SIZE = 0xf920; // Halo 3's is 0xf820: its campaign results come here too, and are not ODST's
const ODST_TICKS_PER_SECOND = 30;
const RECENT_ODST = 10;
function parseOdstResult(body) {
    if (body.length < 16 || body.length > MAX_UPLOAD)
        return null;
    let file = null;
    for (const inflate of [zlib.inflateSync, zlib.inflateRawSync]) {
        try {
            file = inflate(body.subarray(12), { maxOutputLength: 1 << 20 });
            break;
        } catch { /* try the other */ }
    }
    const gmop = file && blfChunk(file, 'gmop', ODST_GMOP_SIZE, ODST_GMOP_SIZE, true);
    const cmrp = file && blfChunk(file, 'cmrp', 0x2448, 0x2448, true);
    const cmrs = file && blfChunk(file, 'cmrs', 0x78, 0x78, true);
    if (!gmop || !cmrp || !cmrs)
        return null;
    const o = gmop.subarray(16), g = cmrp.subarray(16);
    if (o.readInt32LE(0) !== 1)
        return null; // not a campaign game (Firefight is one)
    const hex = (b, at, n) => b.subarray(at, at + n).toString('hex').toUpperCase();
    const game = {
        hash: crypto.createHash('sha256').update(gmop).update(cmrp).update(cmrs).digest('hex').slice(0, 24),
        map: o.readInt32LE(0x20), insertion: o.readInt16LE(0x13e), difficulty: o.readInt16LE(0x13c),
        scoring: !!o[0x142], firefight: !!o[0x143], skulls: [o.readUInt32LE(0x240), o.readUInt32LE(0x244)],
        seconds: Math.round(Math.max(0, cmrs.readInt32LE(16)) / ODST_TICKS_PER_SECOND),
        localMachine: o[0xe684] ? hex(o, 0xe685, 6) : '',
        // the game's options.players: which machine each is on, and the identifier its scoring row has
        options: [],
        timeMultiplier: g.readFloatLE(0x2430), finalScore: Math.round(g.readFloatLE(0x2434)),
        rows: [],
    };
    if (game.difficulty < 0 || game.difficulty > 3)
        return null;
    for (let j = 0; j < 16; j++) {
        const at = 0xe690 + j * 0x128;
        if (o[at])
            game.options.push({ index: j, userIndex: o.readInt16LE(at + 2), machine: hex(o, at + 8, 6),
                identifier: hex(o, at + 0xe, 8) });
    }
    const valid = !!cmrp[12];
    for (let i = 0; valid && i < 4; i++) {
        const p = 0x68 + i * 0x3f0, s = 24 + i * 0x18;
        const identifier = hex(g, p, 8);
        if (/^0+$/.test(identifier))
            continue; // no player in this row (carnage_report_has_player)
        const scaled = g.readInt32LE(p + 0x3ec);
        game.rows.push({
            index: i, identifier,
            score: Math.round(scaled / (game.timeMultiplier || 1)), // before the time bonus, as the game shows it
            kills: g.readInt32LE(p + 0x3e0), medals: g.readInt32LE(p + 0x3e4),
            // infantry, leader, hero, specialist, light, heavy, giant, standard (the game's sums[] order)
            killsBy: [0, 1, 2, 3, 4, 5, 6, 7].map((k) => g.readInt16LE(p + 0x3d0 + k * 2)),
            deaths: hex(cmrs, s, 8) === identifier ? cmrs.readInt32LE(s + 8) : 0,
            betrayals: hex(cmrs, s, 8) === identifier ? cmrs.readInt32LE(s + 12) : 0,
        });
    }
    return game;
}

// An ODST result counts once, for the one ODST player signed in from the machine that sent it (by its address, and
// its network card when the game says which machine it is), with that player's own row of the scoring.
function routeOdstResult(body, ip) {
    let game = null;
    try {
        game = parseOdstResult(body);
    } catch { /* a broken file */ }
    if (!game)
        return 'not an ODST result';
    let senders = [...players.values()].filter((p) => p.ip === ip && guestNumber(p.xuid) === 0 &&
        accounts.has(p.xuid) && online(p.xuid) && titleOf(p.xuid) === ODST_TITLE);
    const cardOf = (p) => String(p.mac || '').replace(/[^0-9A-F]/g, '');
    if (game.localMachine && senders.some(cardOf)) // the machine's network card (each game's heartbeat says it)
        senders = senders.filter((p) => cardOf(p) === game.localMachine);
    if (senders.length !== 1)
        return senders.length ? 'more than one ODST player at that address' : 'no ODST player at that address';
    const xuid = senders[0].xuid;
    const key = `${game.hash}:${xuid}`;
    if (odstGames.has(key))
        return 'counted already';
    // this machine's signed-in player: the first local one in the options, and the scoring row with its identifier
    const mine = game.options.filter((x) => !game.localMachine || x.machine === game.localMachine)
        .sort((a, b) => a.userIndex - b.userIndex)[0];
    let row = null;
    if (mine) {
        const same = game.rows.filter((r) => r.identifier === mine.identifier);
        row = same.length === 1 ? same[0] : same.find((r) => r.index === mine.index) || null;
    } else if (game.rows.length === 1) {
        row = game.rows[0];
    }
    const t = now();
    odstGames.set(key, t);
    for (const [id, when] of odstGames)
        if (t - when > GAME_KEEP_MS)
            odstGames.delete(id);
    const totals = () => ({ games: 0, seconds: 0, score: 0, kills: 0, deaths: 0, betrayals: 0, medals: 0,
        killsBy: [0, 0, 0, 0, 0, 0, 0, 0] });
    const c = odstCareers.get(xuid) || { firefight: totals(), campaign: totals(), arenas: {}, missions: {}, recent: [] };
    const mode = game.firefight ? c.firefight : c.campaign;
    mode.games++;
    mode.seconds += game.seconds;
    if (row) {
        mode.score += Math.max(0, row.score);
        for (const k of ['kills', 'deaths', 'betrayals', 'medals'])
            mode[k] += Math.max(0, row[k]);
        row.killsBy.forEach((n, k) => { mode.killsBy[k] += Math.max(0, n); });
    }
    const score = game.scoring ? game.finalScore : null; // the team's, with the time bonus: the score the game ends on
    if (game.firefight) {
        const where = `${game.map}/${game.insertion}`;
        const a = c.arenas[where] || (c.arenas[where] = { games: 0, best: 0, bestDifficulty: 0, kills: 0 });
        a.games++;
        a.kills += row ? Math.max(0, row.kills) : 0;
        if (score !== null && score > a.best) {
            a.best = score;
            a.bestDifficulty = game.difficulty;
        }
    } else {
        const m = c.missions[game.map] || (c.missions[game.map] = { completed: 0, hardest: 0, best: 0 });
        m.completed++;
        m.hardest = Math.max(m.hardest, game.difficulty);
        if (score !== null)
            m.best = Math.max(m.best, score);
    }
    c.recent.unshift({ at: new Date(t).toISOString(), firefight: game.firefight, map: game.map,
        insertion: game.insertion, difficulty: game.difficulty, skulls: game.skulls,
        players: Math.max(1, game.rows.length), seconds: game.seconds, score,
        ...(row ? { kills: row.kills, deaths: row.deaths, medals: row.medals } : {}) });
    c.recent.length = Math.min(c.recent.length, RECENT_ODST);
    odstCareers.set(xuid, c);
    saveOdst();
    log('odst result:', game.firefight ? 'firefight' : 'mission', game.map, 'for',
        JSON.stringify(accounts.get(xuid).gamertag), row ? '' : '(no scoring row)');
    return null;
}

// ---------------------------------------------------------------------------------------------------------------
// title storage: the game's own HTTP/1.0 client (no Host header, needs an exact "Content-Length: n" header)

const TITLE_PREFIX = /^\/storage\/title\/tracked\/(\d+)\/[^/]+\/(.+)$/;
const storageCache = new Map(); // storage root + relative path -> Buffer | null
const hopperFilePatched = new Map(); // storage root -> whether its matchmaking_hopper_011.bin was patched
const playlistIds = new Map(); // storage root -> ordered hopper identifiers, including empty playlists
const storageExpiry = new Map(); // cache key -> ms after which the cached copy is built again

// The title storage a game of this build is served: Title Update 2 games (12070) their own tree once there is one.
function storageRoot(build) {
    return build === '12070' && fs.existsSync(path.join(STORAGE_DIR_12070, 'default_hoppers')) ? STORAGE_DIR_12070 : STORAGE_DIR;
}

// Locate a BLF chunk (and check _eof auth) using the exact header rules of network_blf_find_chunk_in_file.
function blfLocateChunk(buf, targetType, targetMajor) {
    if (!buf || buf.length < 77)
        return null;
    const be = buf.readUInt16BE(12) === 0xfffe;
    const le = !be && buf.readUInt16LE(12) === 0xfffe;
    if (!be && !le)
        return null;
    const tagAt = (at) => {
        const s = buf.subarray(at, at + 4).toString('latin1');
        return le ? [...s].reverse().join('') : s;
    };
    const i32 = (at) => (le ? buf.readInt32LE(at) : buf.readInt32BE(at));
    const i16 = (at) => (le ? buf.readInt16LE(at) : buf.readInt16BE(at));
    const blfSize = i32(4);
    if (tagAt(0) !== '_blf' || i16(8) !== 1 || blfSize < 48 || blfSize > buf.length)
        return null;
    let at = blfSize, found = null, eofAuth = -1;
    while (at + 12 <= buf.length) {
        const type = tagAt(at), size = i32(at + 4), major = i16(at + 8), minor = i16(at + 10);
        if (size < 12 || at + size > buf.length || major < 0 || minor < 0)
            return null;
        if (type === targetType && major === targetMajor)
            found = { payloadStart: at + 12, payloadEnd: at + size };
        if (type === '_eof') {
            if (size < 17)
                return null;
            eofAuth = buf[at + 16];
            break;
        }
        at += size;
    }
    return found && eofAuth !== -1 ? { le, ...found, eofAuth } : null;
}

// Patch matchmaking_hopper_011.bin ('mhcf' v11 bitstream, exact layout of multiplayer_game_hopper_decode in
// tu/blamlibxbox/multiplayer_game_hopper.cpp) as it is served:
//  - ranked hoppers' maximum_skill_level_match_delta[0..49] widened to at least targetDelta (0 leaves them);
//  - Bungie's weekend rotation carried on. Bungie ran the weekend playlists by date: each has a start and end time in
//    the file (Thursday 18:00 to Monday 09:00 UTC, Double EXP), and the game hides and refuses a playlist outside
//    its window by the player's own clock. Their last file dates twelve weekends in turn (2 Sep to 22 Nov 2010). Once
//    every dated window in the file has passed, the same order repeats: each window moves on by whole turns of the
//    rotation (from the first start to the last start, plus a week) to its current or next turn. A file with any
//    window still to come is served as it is.
// Only modifies the copy if the whole table parses and passes every validation check, so a corrupt or unknown file
// stays untouched. nextChangeMs is when the served copy next changes (a window ends and moves on), else 0.
const FILETIME_UNIX_EPOCH = 116444736000000000n; // 1601-01-01 to 1970-01-01 in 100 ns units
const FILETIME_WEEK = 7n * 24n * 3600n * 10000000n;
function patchHopperFile(buf, targetDelta, nowMs = Date.now()) {
    const unchanged = { data: buf, changed: false, widened: 0, rolled: 0, nextChangeMs: 0 };
    const loc = blfLocateChunk(buf, 'mhcf', 11);
    if (!loc || loc.eofAuth !== 0)
        return unchanged;
    const payload = buf.subarray(loc.payloadStart, loc.payloadEnd);
    const totalBits = payload.length * 8;
    let bitPos = 0, valid = true;
    const readBits = (n) => {
        if (!valid || n < 0 || n > 32 || bitPos + n > totalBits) { valid = false; return 0; }
        let v = 0;
        for (let i = 0; i < n; i++) {
            const b = bitPos + i;
            v = v * 2 + ((payload[b >> 3] >> (7 - (b & 7))) & 1);
        }
        bitPos += n;
        return v;
    };
    const skipBits = (n) => {
        if (!valid || n < 0 || bitPos + n > totalBits) { valid = false; return; }
        bitPos += n;
    };
    const skipString = (maxLen) => {
        for (let i = 0; i < maxLen; i++) {
            if (readBits(8) === 0)
                return;
        }
        valid = false;
    };
    const categoryCount = readBits(3);
    valid = valid && categoryCount >= 0 && categoryCount <= 4;
    for (let c = 0; valid && c < categoryCount; c++) {
        skipBits(16 + 6);
        skipString(32);
    }
    const hopperCount = readBits(6);
    valid = valid && hopperCount >= 0 && hopperCount <= 32;
    const patches = [], windows = [], ids = [];
    const readTime = () => {
        const hi = readBits(32), lo = readBits(32);
        return (BigInt(hi) << 32n) | BigInt(lo);
    };
    for (let h = 0; valid && h < hopperCount; h++) {
        skipString(32);
        skipBits(160);
        ids.push(readBits(16));
        skipBits(16);
        const hopperType = readBits(2);
        valid = valid && hopperType >= 0 && hopperType < 4;
        const isFfa = hopperType === 0 || hopperType === 1;
        const isRanked = hopperType === 1 || hopperType === 3;
        skipBits(6 + 5 + 16);
        const timeBit = bitPos, startTime = readTime(), endTime = readTime();
        if (startTime && endTime)
            windows.push({ timeBit, startTime, endTime });
        valid = valid && (!startTime || !endTime || startTime < endTime);
        skipBits(32 + 17 + 17 + 17 + 17 + 4 + 4);
        const accessBit = readBits(4) - 1;
        const accountAccess = readBits(2);
        valid = valid && (accessBit === -1 || (accessBit >= 0 && accessBit < 8));
        valid = valid && accountAccess >= 0 && accountAccess < 3;
        skipBits(9);
        const rStats = readBits(2), rLang = readBits(2), rCountry = readBits(2);
        skipBits(1 + 4);
        valid = valid && rStats < 4 && rLang < 4 && rCountry < 4;
        const statsW = readBits(2), langF = readBits(2), countryF = readBits(2), gzF = readBits(2);
        valid = valid && statsW < 3 && langF < 3 && countryF < 3 && gzF < 3;
        const quitterPct = readBits(7);
        skipBits(4);
        valid = valid && quitterPct < 101;
        const rematchTimer = readBits(10), rematchGroup = readBits(2);
        valid = valid && rematchTimer < 1001 && rematchGroup < 3;
        skipBits(7 + 4 + 4 + 4 + 10 + 10 + 10);
        for (let i = 0; valid && i < 16; i++)
            valid = valid && readBits(7) < 101;
        skipBits(2 + 2 + 49 * 32);
        for (let d = 0; valid && d < 50; d++) {
            const atBit = bitPos;
            const cur = readBits(6);
            if (isRanked && cur < targetDelta)
                patches.push({ atBit, value: BigInt(targetDelta), bits: 6 });
        }
        skipBits(32 + 32 + 32 + 1);
        for (let w = 0; valid && w < 16; w++)
            valid = valid && readBits(7) < 101;
        if (isFfa) {
            const minP = readBits(4) + 1, maxP = readBits(4) + 1;
            valid = valid && minP >= 2 && minP <= 16 && maxP >= 2 && maxP <= 16;
        } else if (isRanked) {
            const teams = readBits(3) + 1, minT = readBits(3) + 1, maxT = readBits(3) + 1;
            skipBits(3);
            const bigThresh = readBits(4) + 1, bigImbal = readBits(3);
            skipBits(1);
            valid = valid && teams >= 2 && teams <= 8 && minT >= 1 && minT <= 8 && maxT >= 1 && minT <= maxT &&
                teams * maxT <= 16 && bigThresh >= 1 && bigThresh <= 16 && bigImbal <= 6;
        } else {
            const teams = readBits(3) + 1, minT = readBits(3) + 1, maxT = readBits(3) + 1;
            skipBits(2);
            valid = valid && teams >= 2 && teams <= 8 && minT >= 1 && minT <= 8 && maxT >= 1 && minT <= maxT &&
                teams * maxT <= 16;
        }
    }
    if (!valid)
        return unchanged;
    const widened = patches.length;
    const now = BigInt(Math.floor(nowMs)) * 10000n + FILETIME_UNIX_EPOCH;
    let rolled = 0, nextChange = 0n;
    if (windows.length && windows.every((w) => w.endTime <= now)) {
        const starts = windows.map((w) => w.startTime);
        const first = starts.reduce((a, b) => (a < b ? a : b)), last = starts.reduce((a, b) => (a > b ? a : b));
        const cycle = ((last - first) / FILETIME_WEEK + 1n) * FILETIME_WEEK;
        for (const w of windows) {
            const turns = (now - w.endTime) / cycle + 1n; // to the first turn that ends after now
            const start = w.startTime + turns * cycle, end = w.endTime + turns * cycle;
            patches.push({ atBit: w.timeBit, value: start, bits: 64 }, { atBit: w.timeBit + 64, value: end, bits: 64 });
            rolled++;
            if (!nextChange || end < nextChange)
                nextChange = end;
        }
    }
    if (!patches.length)
        return { ...unchanged, ids };
    const out = Buffer.from(buf);
    const outPayload = out.subarray(loc.payloadStart, loc.payloadEnd);
    for (const { atBit, value, bits } of patches) {
        for (let i = 0; i < bits; i++) {
            const b = atBit + i, bit = (value >> BigInt(bits - 1 - i)) & 1n;
            const mask = 1 << (7 - (b & 7));
            outPayload[b >> 3] = bit ? (outPayload[b >> 3] | mask) : (outPayload[b >> 3] & ~mask);
        }
    }
    const nextChangeMs = nextChange ? Number((nextChange - FILETIME_UNIX_EPOCH) / 10000n) : 0;
    return { data: out, changed: true, widened, rolled, nextChangeMs, ids };
}

// The on-disk hashes in manifest_001.bin ('onfm' v1) are stale for dynamic files. The game still caches untracked
// files for their normal lifetime, including the 10 minutes requested by the Service Record.
function stripManifestEntries(buf, suffixes) {
    const loc = blfLocateChunk(buf, 'onfm', 1);
    if (!loc || loc.eofAuth !== 0)
        return buf;
    const payloadLen = loc.payloadEnd - loc.payloadStart;
    if (payloadLen < 4)
        return buf;
    const count = loc.le ? buf.readInt32LE(loc.payloadStart) : buf.readInt32BE(loc.payloadStart);
    if (count <= 0 || count > 512 || 4 + count * 100 > payloadLen)
        return buf;
    const kept = [];
    for (let i = 0; i < count; i++) {
        const start = loc.payloadStart + 4 + i * 100;
        const raw = buf.subarray(start, start + 80);
        const nul = raw.indexOf(0);
        const p = raw.subarray(0, nul >= 0 ? nul : 80).toString('latin1').toLowerCase();
        if (!suffixes.some((suffix) => p.endsWith(suffix)))
            kept.push(buf.subarray(start, start + 100));
    }
    if (kept.length === count)
        return buf;
    const out = Buffer.from(buf);
    if (loc.le)
        out.writeInt32LE(kept.length, loc.payloadStart);
    else
        out.writeInt32BE(kept.length, loc.payloadStart);
    for (let i = 0; i < kept.length; i++)
        kept[i].copy(out, loc.payloadStart + 4 + i * 100);
    out.fill(0, loc.payloadStart + 4 + kept.length * 100, loc.payloadStart + 4 + count * 100);
    return out;
}

// Single-chunk, unauthenticated, big-endian BLF. Payload begins at byte 60. _eof records its own offset.
function titleStorageBlf(type, major, payloadLength) {
    const end = 60 + payloadLength;
    const out = Buffer.alloc(end + 17);
    function header(at, tag, size, version, minor) {
        out.write(tag, at, 'ascii');
        out.writeUInt32BE(size, at + 4);
        out.writeUInt16BE(version, at + 8);
        out.writeUInt16BE(minor, at + 10);
    }
    header(0, '_blf', 48, 1, 2);
    out.writeUInt16BE(0xfffe, 12);
    header(48, type, 12 + payloadLength, major, 1);
    header(end, '_eof', 17, 1, 1);
    out.writeUInt32BE(end, end + 12);
    return out;
}

// c_gui_start_menu_hq_service_record reads a byte count followed by UTF-8 and supplies the terminating NUL.
function serviceRecordMotd(message) {
    const text = motdPayload(message.title, message.body);
    const out = titleStorageBlf('motd', 1, 4 + text.length);
    out.writeUInt32BE(text.length, 60);
    text.copy(out, 64);
    return out;
}

// Generate the unauthenticated mmhs v3.1 file on demand. A cached snapshot (including the
// sample shipped in some storage trees) would freeze both the UI and low-population search.
function liveHopperStatistics(root) {
    storageFile('matchmaking_hopper_011.bin', root);
    const humans = new Set(onlinePlayers().filter((p) => p.title === TITLE).map((p) => p.xuid));
    const current = new Map();
    for (const session of sessions.values()) {
        const id = Number(session.properties.get('10000015')?.value);
        if (session.title !== TITLE || !humans.has(session.hostXuid) || !(session.flags & 8) ||
            !Number.isInteger(id) || id <= 0 || id >= 0xffff)
            continue;
        // A host may also be listed as a member. Migration can briefly leave two sessions.
        for (const xuid of [session.hostXuid, ...session.members.keys()])
            if (humans.has(xuid) && (!current.has(xuid) || current.get(xuid).created <= session.created))
                current.set(xuid, { id, created: session.created });
    }
    const counts = new Map((playlistIds.get(root) || []).map((id) => [id, 0]));
    for (const { id } of current.values())
        counts.set(id, (counts.get(id) || 0) + 1);

    const out = Buffer.alloc(48 + 12 + 260 + 17);
    function header(at, type, size, major, minor) {
        out.write(type, at, 'ascii');
        out.writeUInt32BE(size, at + 4);
        out.writeUInt16BE(major, at + 8);
        out.writeUInt16BE(minor, at + 10);
    }
    header(0, '_blf', 48, 1, 2);
    out.writeUInt16BE(0xfffe, 12);
    header(48, 'mmhs', 272, 3, 1);
    out.writeUInt32BE(humans.size, 60);
    let at = 64;
    for (const [id, count] of counts) {
        if (at >= 320) break;
        out.writeUInt32BE(id, at);
        out.writeUInt32BE(count, at + 4);
        at += 8;
    }
    header(320, '_eof', 17, 1, 1);
    out.writeUInt32BE(320, 332);
    return out;
}

function storageFile(rel, root = STORAGE_DIR) {
    if (rel.toLowerCase() === 'dynamic_hopper_statistics.bin')
        return liveHopperStatistics(root);
    // Check before the static cache, including cached 404s. No active override restores each locale's own files.
    if (/^[a-z]{2,3}\/(?:blue_)?motd(?:\.bin|_image\.jpg)$/i.test(rel)) {
        const { current } = motdAt(now());
        if (current && rel.toLowerCase().endsWith('.bin')) return serviceRecordMotd(current);
        if (current?.image) return Buffer.from(current.image, 'base64');
    }
    const key = root + '|' + rel;
    if (storageCache.has(key) && !(storageExpiry.get(key) <= Date.now()))
        return storageCache.get(key);
    let data = null;
    if (!rel.split('/').some((part) => part === '..' || part === '' || part.startsWith('.'))) {
        try {
            data = fs.readFileSync(path.join(root, 'default_hoppers', ...rel.split('/')));
        } catch { /* 404 */ }
    }
    if (data) {
        const lowerRel = rel.toLowerCase();
        if (lowerRel === 'matchmaking_hopper_011.bin') {
            const patched = patchHopperFile(data, RANKED_SKILL_MATCH_DELTA);
            playlistIds.set(root, patched.ids || []);
            data = patched.data;
            hopperFilePatched.set(root, patched.changed);
            if (patched.widened)
                log('title storage: widened ranked skill match delta in', rel, 'to', RANKED_SKILL_MATCH_DELTA);
            if (patched.rolled)
                log(`title storage: weekend rotation: ${patched.rolled} dated playlists moved to their current or next ` +
                    `turn; next change ${new Date(patched.nextChangeMs).toISOString()}`);
            if (patched.nextChangeMs)
                storageExpiry.set(key, patched.nextChangeMs);
            else
                storageExpiry.delete(key);
        } else if (lowerRel === 'manifest_001.bin') {
            const dynamic = ['dynamic_hopper_statistics.bin', '/motd.bin', '/motd_image.jpg', '/blue_motd.bin', '/blue_motd_image.jpg'];
            storageFile('matchmaking_hopper_011.bin', root);
            if (hopperFilePatched.get(root))
                dynamic.push('matchmaking_hopper_011.bin');
            data = stripManifestEntries(data, dynamic);
        }
    }
    storageCache.set(key, data);
    return data;
}

function storageReply(sock, status, body) {
    countOut(body.length + 80);
    const reason = { 200: 'OK', 404: 'Not Found', 400: 'Bad Request', 500: 'Internal Server Error' }[status] || 'Error';
    sock.end(Buffer.concat([
        Buffer.from(`HTTP/1.1 ${status} ${reason}\r\nContent-Length: ${body.length}\r\nConnection: close\r\n\r\n`),
        body,
    ]));
}

// The file in an upload and its type. The game sends it as the one file of a form (Content-Type multipart/form-data,
// the file's own type in its part's headers); a plain body is taken as it is.
function uploadPart(head, body) {
    const type = (/\r\ncontent-type:\s*([^\r]*)/i.exec(head) || [])[1] || '';
    const boundary = (/^multipart\/form-data;.*boundary="?([^";]+)"?/i.exec(type) || [])[1];
    if (!boundary)
        return { type, data: body };
    const open = body.indexOf('--' + boundary);
    const start = open < 0 ? -1 : body.indexOf('\r\n\r\n', open);
    if (start < 0)
        return { type: '', data: Buffer.alloc(0) };
    const partHead = body.subarray(open, start).toString('latin1');
    const close = body.indexOf('\r\n--' + boundary, start + 4);
    return {
        type: (/\r\ncontent-type:\s*([^\r]*)/i.exec(partHead) || [])[1] || '',
        data: body.subarray(start + 4, close < 0 ? body.length : close),
    };
}

// ---------------------------------------------------------------------------------------------------------------
// File Share, Bungie.net's part of the Service Record: each player's slots of maps, game types and screenshots, which
// anyone can look through and download in game. The game asks /gameapi/Files*.ashx on this storage server, in plain
// "Key: value" lines (tu/networkinglibxbox/online_files.cpp). It uploads each file already compressed (_blf, chdr, the
// content chunk raw or as a _cmp, _eof) and gets the same bytes back on download. It checks nothing in a download, so
// every upload is checked here before anyone else can have it. Films and clips are not taken: they would use up the
// server's monthly data. The share is the free one retail had: 6 slots, 25 MB.
const FILESHARE_FILE = path.join(DATA_DIR, 'fileshare.json');
const FILESHARE_DIR = path.join(DATA_DIR, 'fileshare');
const SHARE_SLOTS = 6;
const SHARE_QUOTA_BYTES = 25 * 1024 * 1024; // of the files' uncompressed sizes, as the game counts it
const SHARE_PARTIAL_MS = 3 * 24 * 3600 * 1000; // an upload that never came frees its slot
const SHARE_TYPE_NAMES = ['', 'GameVariantCtf', 'GameVariantSlayer', 'GameVariantOddball', 'GameVariantKing',
    'GameVariantJuggernaut', 'GameVariantTerritories', 'GameVariantAssault', 'GameVariantInfection', 'GameVariantVip',
    'MapVariant', 'Film', 'FilmClip', 'Screenshot'];
const fourcc = (s) => s.split('').reduce((v, c) => v * 256 + c.charCodeAt(0), 0); // the game's 'abcd' constants
const BLF = { blf: fourcc('_blf'), eof: fourcc('_eof'), cmp: fourcc('_cmp'), chdr: fourcc('chdr'), athr: fourcc('athr'),
    mpvr: fourcc('mpvr'), mapv: fourcc('mapv'), scnd: fourcc('scnd'), scnc: fourcc('scnc') };
// what each file type may hold: its content chunk, and the largest that chunk and the uploaded file may be. A screenshot
// is shown before download through a buffer of 0x4D800 bytes (simulation_view.cpp), so it can be no bigger.
const shareKind = (type) => type >= 1 && type <= 9 ? { chunk: BLF.mpvr, chunkMax: 0x1000, fileMax: 0x2000 }
    : type === 10 ? { chunk: BLF.mapv, chunkMax: 0x20000, fileMax: 0x20000 }
    : type === 13 ? { chunk: BLF.scnd, chunkMax: 0x4D800, fileMax: 0x4D800 } : null;

const shares = new Map(); // owner xuid -> Map: slot -> { serverId, state 'Partial' | 'Ready', fileType, size, fullSize, ... }
try {
    for (const [xuid, slots] of Object.entries(JSON.parse(fs.readFileSync(FILESHARE_FILE, 'utf8'))))
        shares.set(xuid, new Map(Object.entries(slots).map(([slot, rec]) => [+slot, rec])));
} catch (e) {
    if (e.code !== 'ENOENT')
        throw e;
}
let sharesTimer = null;
function saveShares() {
    if (sharesTimer)
        return;
    sharesTimer = setTimeout(() => {
        sharesTimer = null;
        const tmp = FILESHARE_FILE + '.tmp';
        fs.writeFileSync(tmp, JSON.stringify(Object.fromEntries([...shares].filter(([, slots]) => slots.size)
            .map(([xuid, slots]) => [xuid, Object.fromEntries(slots)]))), { mode: 0o600 });
        fs.renameSync(tmp, FILESHARE_FILE);
    }, 1000);
}
const shareFilePath = (owner, serverId) => path.join(FILESHARE_DIR, owner, serverId + '.blf');

// a player's slots, with uploads that never came dropped
function shareOf(owner) {
    const slots = shares.get(owner) || new Map();
    for (const [slot, rec] of slots)
        if (rec.state === 'Partial' && now() - rec.created > SHARE_PARTIAL_MS) {
            slots.delete(slot);
            saveShares();
        }
    return slots;
}

function deleteShareSlot(owner, slot) {
    const rec = shareOf(owner).get(slot);
    if (!rec)
        return;
    shares.get(owner).delete(slot);
    saveShares();
    fs.rm(shareFilePath(owner, rec.serverId), { force: true }, () => {});
}

// The metadata in a file's chdr chunk (s_saved_game_item_metadata_packed at +0x10), or a reason it is not one the game
// itself would load (saved_game_metadata_is_valid: nothing after a string's end, padding zero, no survival).
function shareMetadata(c) {
    const m = c.subarray(0x10);
    const zeroAfterEnd = (from, bytes, width) => {
        let end = from;
        while (end < from + bytes && (width === 2 ? m.readUInt16LE(end) : m[end]))
            end += width;
        return end < from + bytes && m.subarray(end, from + bytes).every((b) => b === 0) ? end : -1;
    };
    const nameEnd = zeroAfterEnd(0x08, 0x20, 2), descEnd = zeroAfterEnd(0x28, 0x80, 1),
        authorEnd = zeroAfterEnd(0xa8, 0x10, 1);
    if (nameEnd < 0 || descEnd < 0 || authorEnd < 0)
        return 'a name, description or author runs over';
    if (m[0xbd] || m[0xbe] || m[0xbf] || m.readInt16LE(0xee) !== 0)
        return 'bad metadata padding';
    const line = (s) => s.replace(/[\x00-\x1f\x7f]/g, ' '); // one line each in the catalogue
    return {
        uniqueId: m.readBigUInt64LE(0).toString(16).toUpperCase().padStart(16, '0'),
        name: line(m.subarray(0x08, nameEnd).toString('utf16le')),
        description: line(m.subarray(0x28, descEnd).toString('utf8')),
        author: line(m.subarray(0xa8, authorEnd).toString('latin1')),
        fileType: m.readInt32LE(0xb8),
        authorOnline: m[0xbc] ? 1 : 0,
        authorXuid: m.readBigInt64LE(0xc0).toString(),
        sizeBytes: Number(m.readBigUInt64LE(0xc8)),
        date: m.readBigInt64LE(0xd0).toString(),
        lengthSeconds: m.readInt32LE(0xd8),
        campaignId: m.readInt32LE(0xdc),
        mapId: m.readInt32LE(0xe0),
        gameEngineType: m.readInt32LE(0xe4),
        campaignDifficulty: m.readInt32LE(0xe8),
        gameId: m.readBigInt64LE(0xf0).toString(),
    };
}

// Check an uploaded file the way the game will read it, and return its metadata or why it was turned down: one _blf
// in this machine's byte order first, one valid chdr of the file type said, one content chunk of that type (raw, or a
// _cmp that inflates to exactly it), maybe an athr, and last a plain (unauthenticated) _eof.
// The game's upload file is written through a buffered writer that flushes whole 4 KB blocks, so the BLF is followed
// by zeros up to a 4 KB boundary (seen: 9445 bytes of file in a 12288-byte upload). Cut the file at its _eof when
// everything after it is zero; anything else is left for checkShareFile to turn down.
function shareTrimPadding(data) {
    let pos = 0;
    while (pos + 12 <= data.length) {
        const type = data.readUInt32LE(pos), size = data.readUInt32LE(pos + 4);
        if (size < 12 || pos + size > data.length)
            return data;
        pos += size;
        if (type === BLF.eof)
            return data.subarray(pos).every((b) => b === 0) ? data.subarray(0, pos) : data;
    }
    return data;
}

function checkShareFile(data, fileType, fullSize) {
    const kind = shareKind(fileType);
    let meta = null, content = 0, camera = 0, pos = 0, ended = false;
    while (pos < data.length) {
        if (pos + 12 > data.length)
            return 'a chunk runs past the end';
        const type = data.readUInt32LE(pos), size = data.readUInt32LE(pos + 4), major = data.readInt16LE(pos + 8);
        if (size < 12 || pos + size > data.length)
            return 'a chunk runs past the end';
        const c = data.subarray(pos, pos + size);
        if (pos === 0) {
            if (type !== BLF.blf || size !== 0x30 || major !== 1 || c.readInt16LE(12) !== -2)
                return 'not a little-endian BLF file';
        } else if (type === BLF.blf) {
            return 'two _blf chunks';
        } else if (type === BLF.eof) {
            // total_file_size is not checked: the game writes the length before the footer when it copies a file
            // (saved_game_files) but leaves it 0 in the files it saves itself, and only checks it for CRC or signed
            // files. Uploads must carry no authentication (type 0, the 17-byte footer).
            if (size !== 17 || pos + size !== data.length || c[16] !== 0)
                return 'a bad _eof';
        } else if (type === BLF.chdr) {
            if (meta || major !== 9 || size !== 0x108)
                return 'a bad chdr';
            meta = shareMetadata(c);
            if (typeof meta === 'string')
                return meta;
        } else if (type === BLF.athr) {
            // who built the file: kept as it is
        } else if (type === BLF.scnc && kind.chunk === BLF.scnd) {
            // Title Update 2 screenshots: the camera the shot was taken with (one chunk, version 2, 0x170 bytes)
            if (camera++ || content || major !== 2 || size !== 0x170)
                return 'a bad scnc';
        } else {
            let inner = c;
            if (type === BLF.cmp) {
                const want = size >= 17 ? c.readUInt32LE(13) : 0;
                if (size < 17 || c[12] !== 0 || want < 12 || want > kind.chunkMax)
                    return 'a bad _cmp';
                try {
                    inner = zlib.inflateSync(c.subarray(17), { maxOutputLength: want });
                } catch {
                    return 'a _cmp that does not inflate';
                }
                if (inner.length !== want || inner.readUInt32LE(4) !== want)
                    return 'a _cmp of the wrong size';
            }
            if (content++ || inner.readUInt32LE(0) !== kind.chunk || inner.length > kind.chunkMax)
                return 'not the content its file type says';
        }
        pos += size;
        ended = type === BLF.eof;
    }
    if (!ended)
        return 'no _eof at the end';
    if (!meta || !content)
        return 'no chdr or no content';
    if (meta.fileType !== fileType || meta.sizeBytes !== fullSize)
        return 'its chdr does not match the upload';
    return meta;
}

// the catalogue of one player's share, as the game parses it (online_files.cpp, in this order, CRLF lines)
function shareCatalogue(owner) {
    const slots = shareOf(owner);
    const lines = [`QuotaBytes: ${SHARE_QUOTA_BYTES}`, `QuotaSlots: ${SHARE_SLOTS}`, `SlotCount: ${SHARE_SLOTS}`,
        `VisibleSlots: ${SHARE_SLOTS}`, 'SubscriptionHash: 0', 'Message: '];
    for (let slot = 0; slot < SHARE_SLOTS; slot++) {
        const rec = slots.get(slot);
        lines.push(`StartSlot: ${slot}`, `  Guid: ${rec ? rec.serverId : ''}`, `  State: ${rec ? rec.state : 'Empty'}`);
        if (rec && rec.state === 'Partial')
            lines.push(`  SizeBytes: ${rec.fullSize}`);
        else if (rec) {
            const m = rec.meta;
            lines.push(`  Name: ${m.name}`, `  Description: ${m.description}`, `  Author: ${m.author}`,
                `  AuthorXuid: ${m.authorXuid}`, `  AuthorXuidIsOnline: ${m.authorOnline}`, `  SizeBytes: ${m.sizeBytes}`,
                `  FileType: ${SHARE_TYPE_NAMES[rec.fileType]}`, `  SecondsPast19700101: ${m.date}`,
                `  LengthSeconds: ${m.lengthSeconds}`, `  CampaignID: ${m.campaignId}`, `  MapID: ${m.mapId}`,
                `  GameEngineType: ${m.gameEngineType}`, `  CampaignDifficulty: ${m.campaignDifficulty}`,
                `  GameID: ${m.gameId}`);
        }
        lines.push('EndSlot');
    }
    return Buffer.from(lines.join('\r\n') + '\r\n', 'utf8');
}

// One /gameapi request: [status, body]. 400 tells the game to give the transfer up for good, 500 to try it later.
// Every caller must be a player with an account who is online from the address the request comes from; only a share's
// owner may change it.
function routeGameApi(name, query, headers, body, head, ip) {
    const xuidOf = (s) => /^[0-9a-f]{16}$/i.test(s || '') ? s.toUpperCase() : null;
    const arg = (key) => query.get(key) !== null ? query.get(key) : headers[key.toLowerCase()];
    const user = xuidOf(arg('userId')), owner = xuidOf(arg('shareId'));
    const slot = Number.parseInt(arg('slot'), 10), serverId = String(arg('serverId') || '').toUpperCase();
    const text = (s) => [200, Buffer.from(s)];
    const fail = (status, why) => {
        if (why)
            log('file share:', name, why, 'from', user ? (accounts.get(user) || {}).gamertag || user : '?');
        return [status, Buffer.alloc(0)];
    };
    if (!user || !accounts.has(user) || guestNumber(user) !== 0 || !online(user) || players.get(user).ip !== ip)
        return fail(404);
    if (titleOf(user) !== TITLE)
        return fail(404); // File Share is Halo 3's: an ODST film or screenshot is no use there (not yet one of its own)
    const own = owner === user;
    const rec = owner && Number.isInteger(slot) ? shareOf(owner).get(slot) : null;
    const found = rec && rec.serverId === serverId;
    switch (name.toLowerCase()) {
    case 'filesgetcatalog':
        return owner ? [200, shareCatalogue(owner)] : fail(400);
    case 'filesnewupload': {
        const fileType = +query.get('fileType'), size = +query.get('compressedSize'),
            fullSize = +query.get('uncompressedSize'), kind = shareKind(fileType);
        if (!own || !(slot >= 0 && slot < SHARE_SLOTS))
            return fail(400, 'not their own share');
        if (!kind)
            return fail(400, 'file type ' + fileType + ' not taken');
        if (!(size > 0 && size <= kind.fileMax && fullSize > 0))
            return fail(400, 'a file of ' + size + ' bytes');
        if (rec && rec.state === 'Ready')
            return fail(400, 'slot ' + slot + ' is taken');
        const others = [...shareOf(owner)].filter(([s]) => s !== slot).map(([, r]) => r);
        if (others.reduce((t, r) => t + r.fullSize, 0) + fullSize > SHARE_QUOTA_BYTES)
            return fail(400, 'share full');
        const id = crypto.randomBytes(8).toString('hex').toUpperCase();
        if (!shares.has(owner))
            shares.set(owner, new Map());
        if (rec)
            deleteShareSlot(owner, slot);
        shares.get(owner).set(slot, { serverId: id, state: 'Partial', fileType, size, fullSize, created: now() });
        saveShares();
        return text(id); // the id alone: the game takes the whole body as it
    }
    case 'filesgetuploadprogress':
        // always from the start: the game's resume of an upload reads past the end of its file for anything else
        return own && found && rec.state === 'Partial' ? text('0') : fail(400);
    case 'filesupload': {
        if (!own || !found || rec.state !== 'Partial')
            return fail(400, 'no upload waiting for ' + serverId);
        const part = uploadPart(head, body);
        const data = part.data.length === rec.size ? shareTrimPadding(part.data) : null;
        const meta = data ? checkShareFile(data, rec.fileType, rec.fullSize) : 'not the size it said';
        if (typeof meta === 'string') {
            deleteShareSlot(owner, slot);
            return fail(400, 'upload turned down: ' + meta);
        }
        const file = shareFilePath(owner, rec.serverId);
        fs.mkdirSync(path.dirname(file), { recursive: true, mode: 0o700 });
        fs.writeFileSync(file + '.tmp', data, { mode: 0o600 });
        fs.renameSync(file + '.tmp', file);
        Object.assign(rec, { state: 'Ready', size: data.length, meta, uploaded: now() });
        saveShares();
        log('file share:', JSON.stringify(accounts.get(user).gamertag), 'shared', SHARE_TYPE_NAMES[rec.fileType],
            JSON.stringify(meta.name), 'in slot', slot);
        return text('ok');
    }
    case 'filesstagefordownload':
        if (!found || rec.state !== 'Ready')
            return fail(400);
        // the screenshot viewer fetches this with nothing else sent, so it names everything
        return text(`Size: ${rec.size}\r\nFullSize: ${rec.fullSize}\r\nInitialUrl: /gameapi/FilesDownload.ashx?` +
            `userId=${user}&shareId=${owner}&slot=${slot}&serverId=${rec.serverId}\r\n`);
    case 'filesdownload':
    case 'filesresumedownload': {
        if (!found || rec.state !== 'Ready')
            return fail(400);
        if (MONTHLY_BYTES && usage.month === month() && usage.bytes >= MONTHLY_BYTES)
            return fail(500); // the month's data is used up: the game tries again later
        const start = Number.parseInt(headers.startposition || '0', 10);
        let data;
        try {
            data = fs.readFileSync(shareFilePath(owner, rec.serverId));
        } catch {
            return fail(500, 'file missing: ' + rec.serverId);
        }
        return start >= 0 && start < data.length ? [200, data.subarray(start)] : fail(400);
    }
    case 'filesdelete':
        if (own && found)
            deleteShareSlot(owner, slot);
        return text('ok');
    default:
        return fail(404);
    }
}

// the extra lines the game sends with a transfer, name: "value" (http_stream.cpp)
function requestHeaders(head) {
    const out = {};
    for (const line of head.split('\r\n').slice(1)) {
        const m = /^([^:]+):\s*"?(.*?)"?\s*$/.exec(line);
        if (m)
            out[m[1].trim().toLowerCase()] = m[2];
    }
    return out;
}

const storage = net.createServer((sock) => {
    let buf = Buffer.alloc(0);
    sock.setTimeout(15000, () => sock.destroy());
    sock.on('error', () => {});
    sock.on('data', (c) => {
        buf = Buffer.concat([buf, c]);
        if (buf.length > 1 << 20)
            return sock.destroy();
        const end = buf.indexOf('\r\n\r\n');
        if (end < 0)
            return;
        const head = buf.subarray(0, end).toString('latin1');
        const [method, target] = head.split('\r\n')[0].split(' ');
        const length = +((/\r\ncontent-length:\s*(\d+)/i.exec(head) || [])[1] || 0);
        if (buf.length < end + 4 + length)
            return; // wait for the whole POST body
        sock.removeAllListeners('data');
        const p = (target || '').split('?')[0];
        const api = /^\/gameapi\/(\w+)\.ashx$/i.exec(p);
        if (api) {
            let status = 500, reply = Buffer.alloc(0);
            try {
                [status, reply] = routeGameApi(api[1], new URLSearchParams(target.split('?')[1] || ''),
                    requestHeaders(head), buf.subarray(end + 4, end + 4 + length), head, plainIp(sock.remoteAddress));
            } catch (e) {
                log('file share:', api[1], 'failed:', e.message);
            }
            storageReply(sock, status, reply);
        } else if (method === 'GET') {
            const m = TITLE_PREFIX.exec(p);
            const data = m ? storageFile(m[2], storageRoot(m[1])) : null;
            storageReply(sock, data ? 200 : 404, data || Buffer.alloc(0));
        } else if (method === 'POST' && /^\/upload_server\/stats\.ashx$/i.test(p)) {
            // the game sends its campaign results and matchmaking quality here too: Halo 3's multiplayer games and
            // ODST's Firefight games and missions are kept. Always DONE: the game would only send it again.
            const part = uploadPart(head, buf.subarray(end + 4, end + 4 + length));
            if (/x-halo3-multi/i.test(part.type)) {
                const why = routeGameResult(part.data, plainIp(sock.remoteAddress));
                if (why)
                    log('game result not kept:', why);
            } else if (/x-halo3-campaign/i.test(part.type)) {
                const why = routeOdstResult(part.data, plainIp(sock.remoteAddress));
                if (why && why !== 'not an ODST result') // Halo 3's campaign results are not kept
                    log('odst result not kept:', why);
            }
            storageReply(sock, 200, Buffer.from('DONE'));
        } else {
            storageReply(sock, 404, Buffer.alloc(0));
        }
        if (VERBOSE)
            log('storage', method, p);
    });
});

// ---------------------------------------------------------------------------------------------------------------
// housekeeping: consoles that stopped heartbeating take their sessions with them

setInterval(() => {
    const t = now();
    for (const [sid, s] of sessions)
        if (!online(s.hostXuid) && t - s.created > PLAYER_TIMEOUT_MS)
            deleteSession(sid, 'host offline');
    for (const [xuid, p] of players)
        if (t - p.lastSeen > PLAYER_TIMEOUT_MS * 5)
            players.delete(xuid);
    for (const [sid, m] of matches)
        if (t - m.touched > MATCH_KEEP_MS) {
            matches.delete(sid);
            saveStats();
        }
    for (const [mac, r] of relayByMac)
        if (r.expires <= t)
            relayByMac.delete(mac);
    for (const [ip, list] of creations)
        if (!list.some((x) => t - x < 3600000))
            creations.delete(ip);
    for (const [xuid, list] of requestTimes)
        if (!list.some((x) => t - x < 3600000))
            requestTimes.delete(xuid);
    for (const [xuid, list] of invitesTo) {
        const waiting = list.filter((i) => i.expires > t);
        if (waiting.length)
            invitesTo.set(xuid, waiting);
        else
            invitesTo.delete(xuid);
    }
}, 10000).unref();

api.listen(API_PORT, API_HOST, () => log(`api on ${TLS_CERT ? 'https' : 'http'}://${API_HOST}:${API_PORT}`));
relay.bind(RELAY_PORT, () => log(`relay on udp ${RELAY_PORT}`));
storage.listen(STORAGE_PORT, () => log(`title storage on tcp ${STORAGE_PORT} from ${STORAGE_DIR}`));
for (const s of [api, storage])
    s.on('error', (e) => { log('fatal', e.message); process.exit(1); });
relay.on('error', (e) => { log('fatal', e.message); process.exit(1); });
