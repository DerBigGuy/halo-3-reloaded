// Exercise the maintenance command against synthetic files only. No running service is needed.
'use strict';
const assert = require('assert/strict');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawnSync } = require('child_process');
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'h3-careers-'));
const script = path.join(__dirname, '..', 'deploy', 'repair-careers.js');
const save = (name, data) => {
    const file = path.join(dir, name);
    fs.writeFileSync(file, JSON.stringify(data));
    return file;
};
const run = (...args) => spawnSync(process.execPath, [script, dir, ...args], { encoding: 'utf8' });
const game = (t, kills, deaths) => ({ at: new Date(t * 1000).toISOString(), map: 'Narrows', kills, deaths });
const good = { games: 1, kills: 10, deaths: 2, weapons: { 11: [10, 2, 2] }, recent: [game(1, 10, 2)] };
const broken = { games: 2, kills: 11, deaths: 1025, weapons: { 11: [28, 6, 5] },
    recent: [game(2, 1, 1023), ...good.recent] };
const older = { ...broken, games: 12, kills: 51, deaths: 1055, weapons: { 11: [68, 36, 12] },
    recent: Array.from({ length: 10 }, (_, i) => game(12 - i, 4, 3)) };
const incomplete = { ...good, weapons: { 0: [1, 1, 1], 11: [5, 0, 1] } };
const original = { players: { normal: good, missing: incomplete, latest: broken, old: older }, games: { match: 123 } };
const file = save('careers.json', original);
const before = save('before.json', { players: { latest: good, old: good } });
const after = save('after.json', { players: { latest: broken, old: broken } });
const windowArgs = ['--window', before, after];
const read = () => JSON.parse(fs.readFileSync(file, 'utf8'));
try {
    for (const args of [[], ['--window', after, before]]) {
        const rejected = run(...args, '--apply');
        assert.notEqual(rejected.status, 0);
        assert.match(rejected.stderr, /Ambiguous/);
        assert.deepEqual(read(), original, 'no partial changes when evidence is missing');
    }
    const preview = run(...windowArgs);
    assert.equal(preview.status, 0, preview.stderr);
    assert.equal(JSON.parse(preview.stdout).corrected.length, 2);
    assert.deepEqual(read(), original, 'preview is read only');
    const applied = run(...windowArgs, '--apply');
    assert.equal(applied.status, 0, applied.stderr);
    const expected = structuredClone(original);
    expected.players.missing.weapons[0] = [5, 2, 1];
    Object.assign(expected.players.latest, { kills: 28, deaths: 6 });
    expected.players.latest.recent[0] = game(2, 18, 4);
    Object.assign(expected.players.old, { kills: 68, deaths: 36 });
    assert.deepEqual(read(), expected);
    const again = run(...windowArgs, '--apply');
    assert.equal(again.status, 0, again.stderr);
    assert.equal(JSON.parse(again.stdout).corrected.length, 0);
    assert.deepEqual(read(), expected);
    const backups = fs.readdirSync(dir).filter((name) => name.startsWith('careers.json.before-repair-'));
    assert.equal(backups.length, 1);
    assert.deepEqual(JSON.parse(fs.readFileSync(path.join(dir, backups[0]), 'utf8')), original);
    console.log('career repair tests passed');
} finally {
    for (const name of fs.readdirSync(dir))
        fs.unlinkSync(path.join(dir, name));
    fs.rmdirSync(dir);
}
