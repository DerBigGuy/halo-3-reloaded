#!/usr/bin/env node
// Audit career counters. Only use --apply with the service stopped. A pair of careers.json snapshots
// brackets a suspect match after it has fallen off the latest ten. No account file or gamertags needed.
'use strict';
const fs = require('fs');
const path = require('path');

const MAX = 1023;
const count = (n) => Number.isSafeInteger(n) && n >= 0;
function gap(c) {
    let { kills, deaths } = c;
    if (!count(kills) || !count(deaths) || !count(c.games) || !Array.isArray(c.recent))
        throw Error('Invalid career totals');
    for (const [k, d, h] of Object.values(c.weapons)) {
        if (!count(k) || !count(d) || !count(h))
            throw Error('Invalid damage breakdown');
        kills -= k;
        deaths -= d;
    }
    return [kills, deaths];
}

// Never replace lifetime counts from a partial breakdown. A correction needs a clean starting point,
// the same opposite-signed discrepancy in the snapshot and today, and exactly one saturated game.
function correction(c, before, after, dk, dd) {
    if (!before || !after || before.games >= after.games || after.games > c.games || gap(before).some(Boolean))
        return null;
    const [ak, ad] = gap(after);
    if (ak !== dk || ad !== dd || dk * dd >= 0)
        return null;
    const games = after.recent.slice(0, after.games - before.games)
        .filter((g) => g.kills === MAX || g.deaths === MAX);
    if (games.length !== 1)
        return null;
    const g = games[0];
    if (!(Date.parse(g.at) > Date.parse(before.recent[0]?.at) &&
        Date.parse(c.recent[0]?.at) >= Date.parse(after.recent[0]?.at)))
        return null;
    const kills = g.kills - dk, deaths = g.deaths - dd;
    if (!count(kills) || !count(deaths) || kills >= MAX || deaths >= MAX)
        return null;
    const row = c.recent.find((x) => x.at === g.at);
    if (row && (row.kills !== g.kills || row.deaths !== g.deaths || row.map !== g.map))
        return null;
    const change = { at: g.at, map: g.map, reported: [g.kills, g.deaths], corrected: [kills, deaths] };
    c.kills -= dk;
    c.deaths -= dd;
    if (row)
        Object.assign(row, { kills, deaths });
    return change;
}

function repair(players, before = {}, after = {}) {
    const result = { checked: 0, corrected: [], incomplete: 0, unknownKills: 0, unknownDeaths: 0, unresolved: 0 };
    for (const [id, c] of Object.entries(players)) {
        result.checked++;
        const [dk, dd] = gap(c);
        if (!dk && !dd)
            continue;
        if (dk < 0 || dd < 0) {
            const change = correction(c, before[id], after[id], dk, dd);
            if (!change) {
                result.unresolved++;
                continue;
            }
            result.corrected.push(change);
        } else {
            // A missing damage type does not mean the kill or death never happened.
            if ([...c.recent, ...(after[id]?.recent || [])].some((g) => (dk && g.kills >= MAX) || (dd && g.deaths >= MAX))) {
                result.unresolved++;
                continue;
            }
            const other = c.weapons[0] || (c.weapons[0] = [0, 0, 0]);
            other[0] += dk;
            other[1] += dd;
            result.unknownKills += dk;
            result.unknownDeaths += dd;
            result.incomplete++;
        }
        if (gap(c).some(Boolean))
            throw Error('Repair did not balance the career');
    }
    return result;
}

function main(args) {
    const apply = args.at(-1) === '--apply';
    if (apply)
        args.pop();
    if (args.length !== 1 && (args.length !== 4 || args[1] !== '--window'))
        throw Error('Usage: node repair-careers.js DATA_DIR [--window BEFORE.json AFTER.json] [--apply]');
    const file = path.join(args[0], 'careers.json');
    const original = fs.readFileSync(file, 'utf8');
    const data = JSON.parse(original);
    const history = (f) => f ? JSON.parse(fs.readFileSync(f, 'utf8')).players : {};
    const result = repair(data.players, history(args[2]), history(args[3]));
    console.log(JSON.stringify(result));
    if (result.unresolved)
        throw Error('Ambiguous career data. No changes written. Check the saved reports or supply a closer window.');
    if (!apply || (!result.corrected.length && !result.incomplete))
        return;
    if (fs.readFileSync(file, 'utf8') !== original)
        throw Error('Career file changed. Stop the service before applying.');
    const backup = file + '.before-repair-' + Date.now();
    fs.copyFileSync(file, backup, fs.constants.COPYFILE_EXCL);
    const tmp = file + '.repair-' + process.pid;
    fs.writeFileSync(tmp, JSON.stringify(data), { flag: 'wx', mode: 0o600 });
    fs.renameSync(tmp, file);
    console.log('Backup saved to ' + backup);
}

main(process.argv.slice(2));
