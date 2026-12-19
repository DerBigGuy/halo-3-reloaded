// Run by smoke.js on both sides of its server restart.
'use strict';
const assert = require('assert');
const { execFileSync } = require('child_process');
const fs = require('fs');
const path = require('path');

// A solid grey baseline JPEG. The single zero code in each Huffman table encodes no change and end of block.
// Pad with a comment to exercise the editor's full 60 KiB upload (larger than the normal API body limit).
function imageFixture() {
    const jpeg = Buffer.concat([
        Buffer.from('ffd8ffdb004300', 'hex'), Buffer.alloc(64, 1),
        Buffer.from('ffc000110800be01dc03011100021100031100', 'hex'),
        Buffer.from('ffc400140001', 'hex'), Buffer.alloc(16),
        Buffer.from('ffc400141001', 'hex'), Buffer.alloc(16),
        Buffer.from('ffda000c03010002000300003f00', 'hex'), Buffer.alloc(60 * 24 * 6 / 8),
        Buffer.from('ffd9', 'hex'),
    ]);
    const comment = Buffer.alloc(0xf000 - jpeg.length);
    comment.writeUInt16BE(0xfffe);
    comment.writeUInt16BE(comment.length - 2, 2);
    return Buffer.concat([jpeg.subarray(0, 2), comment, jpeg.subarray(2)]);
}

function checkBlf({ head, body }, expected) {
    const length = Buffer.byteLength(expected);
    const eof = 64 + length;
    assert.ok(head.startsWith('HTTP/1.1 200 OK\r\nContent-Length: ' + (eof + 17) + '\r\n'));
    assert.strictEqual(body.length, eof + 17);
    assert.strictEqual(body.toString('hex', 0, 14), '5f626c660000003000010002fffe');
    assert.strictEqual(body.toString('ascii', 48, 52), 'motd');
    assert.strictEqual(body.readUInt32BE(52), 16 + length);
    assert.strictEqual(body.readUInt32BE(56), 0x00010001);
    assert.strictEqual(body.readUInt32BE(60), length);
    assert.strictEqual(body.toString('utf8', 64, eof), expected);
    assert.strictEqual(body.toString('hex', eof, eof + 12), '5f656f660000001100010001');
    assert.strictEqual(body.readUInt32BE(eof + 12), eof);
    assert.strictEqual(body[eof + 16], 0);
}

module.exports = async function testMotd({ call, rawStorageBytes, dir, storageDir, a, guest }) {
    const data = path.join(dir, 'data');
    const email = 'community@example.test';
    const manage = (command, address = email) => execFileSync(process.execPath,
        [path.join(__dirname, '..', 'server.js'), 'motd-manager', command, ...(command === 'list' ? [] : [address])],
        { env: { ...process.env, DATA_DIR: data }, stdio: ['ignore', 'pipe', 'pipe'], encoding: 'utf8' }).trim();
    const route = '/admin/v1/motd';
    const origin = { Origin: 'https://halo3online.net' };
    const login = (password, address = email) =>
        call('POST', '/admin/v1/login', { email: address, password }, undefined, origin, true);
    function session([status, result, headers]) {
        assert.strictEqual(status, 200, result?.detail);
        const [cookie] = headers['set-cookie'];
        assert.match(cookie, /^__Host-h3_motd=[\w-]{43};/);
        for (const flag of ['Secure', 'HttpOnly', 'SameSite=Strict', 'Path=/', 'Max-Age=604800'])
            assert.ok(cookie.includes(flag));
        assert.ok(!cookie.includes('Domain='));
        assert.strictEqual(headers['cache-control'], 'no-store');
        const sessionCookie = cookie.split(';')[0];
        assert.ok(result.csrf && !JSON.stringify(result).includes(sessionCookie.split('=')[1]));
        return { ...origin, Cookie: sessionCookie, 'X-MOTD-CSRF': result.csrf };
    }
    const read = (headers) => call('GET', route, undefined, undefined, headers, true);
    const storage = (file, build = '11855') => rawStorageBytes('GET /storage/title/tracked/' + build +
        '/default_hoppers/' + file + ' HTTP/1.0\r\n\r\n');
    const register = async (options, xuid = a.xuid) => {
        const [status, reply] = await call('POST', '/xlive/v1/players', { xuid, machineId: a.machineId, macAddress: a.macHex, ...options },
            xuid === a.xuid ? a.token : undefined);
        assert.strictEqual(status, 200);
        return reply;
    };
    const heartbeat = async (xuid) => (await register({}, xuid)).notice;
    const startup = { newInstance: true, startupMotd: true };
    const [preflight, , cors] = await call('OPTIONS', route, undefined, undefined, origin, true);
    assert.strictEqual(preflight, 204);
    assert.strictEqual(cors['access-control-allow-origin'], origin.Origin);
    assert.strictEqual(cors['access-control-allow-credentials'], 'true');
    assert.match(cors['access-control-allow-headers'], /X-MOTD-CSRF/);
    assert.match(cors['access-control-allow-methods'], /POST/);
    assert.strictEqual((await call('GET', route))[0], 401);
    assert.strictEqual((await call('POST', route, { action: 'clear' }, a.token, origin))[0], 401);
    assert.strictEqual((await call('POST', '/admin/v1/login', {}))[0], 403);
    assert.strictEqual((await call('GET', '/admin/v1/login', undefined, undefined, origin))[0], 405);
    assert.strictEqual((await call('POST', '/admin/v1/signup', {}, undefined, origin))[0], 404);
    assert.throws(() => manage('add', 'invalid'));
    const issued = manage('add', email.toUpperCase());
    assert.throws(() => manage('add'), 'case-insensitive duplicate');
    assert.strictEqual(manage('list'), email);
    assert.ok(!fs.readFileSync(path.join(data, 'motd-accounts.json'), 'utf8').includes(issued));
    assert.strictEqual((await call('GET', route, undefined, issued))[0], 401, 'password is not a bearer key');
    const bad = await login('incorrect');
    assert.strictEqual(bad[0], 401);
    assert.deepStrictEqual((await login(issued, 'other@example.test'))[1], bad[1]);
    const first = session(await login(issued, email.toUpperCase()));
    const [blocked, , headers] = await read({ ...first, Origin: 'https://other.example' });
    assert.strictEqual(blocked, 403);
    assert.strictEqual(headers['access-control-allow-origin'], undefined);
    assert.strictEqual((await call('PUT', route, {}, undefined, first))[0], 405);
    assert.strictEqual((await call('POST', route, {}, undefined, { ...origin, Cookie: first.Cookie }))[0], 403);
    const [ok, initial, authHeaders] = await read(first);
    assert.strictEqual(ok, 200);
    assert.strictEqual(authHeaders['cache-control'], 'no-store');
    assert.strictEqual(authHeaders['access-control-allow-origin'], origin.Origin);
    assert.strictEqual(initial.manager, email);
    assert.strictEqual(initial.current, null);
    assert.strictEqual(initial.scheduled, null);
    let state = initial, auth = first;
    const save = async (changes, expect = 200) => {
        const [status, result] = await call('POST', route, { revision: state.revision, ...changes }, undefined, auth);
        assert.strictEqual(status, expect, result?.detail);
        if (status === 200) state = result;
    };
    const message = { action: 'publish', title: 'Community night', body: 'José hosts!\nJoin us |n at 19:00.' };
    const broadcast = { text: 'Big Team Battle is live!', hint: 'Check the Service Record', minutes: 15 };
    for (const patch of [{ title: ' ' }, { body: '<player>' }, { title: 'a\nb' }, { title: 'é'.repeat(32) },
        { body: 'é'.repeat(250) }, { body: '|'.repeat(250) }, { body: '\ud800' }, { body: '\u{1f4e2}' },
        { body: '\ue300' }, { expiresAt: -1 }, { image: 'not JPEG' },
        { startupPopup: 'yes' }, { startupPopup: true, body: '1\n2\n3\n4\n5\n6\n7' },
        { image: 'A'.repeat(81921) }, { broadcast: { ...broadcast, text: 'a'.repeat(128) } },
        { broadcast: { ...broadcast, minutes: -1 } }, { broadcast: { ...broadcast, hint: 'é'.repeat(32) } },
        { action: 'schedule', startsAt: Date.now() - 1 }, { action: 'schedule', startsAt: Date.now() + 60000, expiresAt: 1 }])
        await save({ ...message, ...patch }, 400);
    const local = path.join(storageDir, 'default_hoppers', 'en');
    fs.mkdirSync(local, { recursive: true });
    fs.writeFileSync(path.join(local, 'motd.bin'), 'original');
    assert.strictEqual((await storage('en/motd.bin')).body.toString(), 'original');
    assert.match((await storage('jpn/blue_motd_image.jpg', '12070')).head, /404/);
    const jpg = imageFixture();
    const wrong = Buffer.from(jpg);
    wrong.writeUInt16BE(4000, wrong.indexOf(Buffer.from('ffc00011', 'hex')) + 7);
    await save({ ...message, image: wrong.toString('base64') }, 400);
    await save({ ...message, image: jpg.toString('base64'), broadcast, startupPopup: true });
    assert.strictEqual(state.current.manager, email, 'the issued password can publish without being changed');
    const second = session(await login(issued));
    const change = (password, newPassword) =>
        call('POST', '/admin/v1/password', { password, newPassword }, undefined, auth, true);
    const chosen = 'A test-only new password 321';
    assert.strictEqual((await change('wrong', chosen))[0], 400);
    assert.strictEqual((await change(issued, 'short'))[0], 400);
    auth = session(await change(issued, chosen));
    assert.strictEqual((await read(first))[0], 401);
    assert.strictEqual((await read(second))[0], 401, 'changing password revokes other sessions');
    assert.strictEqual((await login(issued))[0], 401);
    assert.ok(!fs.readFileSync(path.join(data, 'motd-accounts.json'), 'utf8').includes(chosen));
    const signedOut = await call('POST', '/admin/v1/logout', {}, undefined, auth, true);
    assert.strictEqual(signedOut[0], 200);
    assert.match(signedOut[2]['set-cookie'][0], /Max-Age=0/);
    assert.strictEqual((await read(auth))[0], 401);
    auth = session(await login(chosen));
    await save({ action: 'clear', revision: initial.revision }, 409);
    const expected = 'Community night\rJosé hosts!\rJoin us ||n at 19:00.';
    checkBlf(await storage('en/motd.bin'), expected);
    checkBlf(await storage('jpn/blue_motd.bin', '12070'), expected);
    assert.ok((await storage('jpn/blue_motd_image.jpg', '12070')).body.equals(jpg));
    assert.ok((await storage('fr/motd_image.jpg')).body.equals(jpg));
    const toast = await heartbeat();
    assert.deepStrictEqual(toast, { id: state.current.broadcast.id, title: message.title, text: broadcast.text,
        hint: broadcast.hint, expiresAt: state.current.startsAt + 900000 });
    assert.deepStrictEqual(await heartbeat(), toast, 'same id on repeated heartbeats');
    assert.strictEqual(await heartbeat(guest), undefined);
    assert.deepStrictEqual(await register(startup, guest), {}, 'no second popup for guests');
    assert.deepStrictEqual(await register({ newInstance: true }), { notice: toast }, 'old clients get only the toast');
    assert.deepStrictEqual(await register({ startupMotd: true }), { notice: toast }, 'no art on heartbeats');
    assert.deepStrictEqual(await register({ ...startup, titleId: '4D530877' }), { notice: toast });
    const popup = await register(startup);
    assert.deepStrictEqual(popup, { notice: toast, startupMotd: { title: message.title,
        body64: Buffer.from(message.body).toString('base64'), image: jpg.toString('base64'), broadcastId: toast.id } });
    assert.ok(Buffer.byteLength(JSON.stringify(popup)) < 88 * 1024, 'fits the startup response buffer');
    const status = (await call('GET', '/status'))[1];
    assert.deepStrictEqual(status.notice, toast);
    assert.ok(!JSON.stringify(status).includes('community'), 'manager details stay private');
    const maintenance = path.join(data, 'notice.json');
    fs.writeFileSync(maintenance, JSON.stringify({ id: 'planned', text: 'Restarting' }));
    assert.strictEqual((await heartbeat()).id, 'planned');
    const duringMaintenance = await register(startup);
    assert.strictEqual(duringMaintenance.notice.id, 'planned');
    assert.strictEqual(duringMaintenance.startupMotd.broadcastId, toast.id, 'maintenance remains a separate notification');
    await save({ ...message, action: 'schedule', startsAt: Date.now() + 60000 });
    const pending = (await register(startup)).startupMotd;
    // the server is another process: its clock may read a few milliseconds behind this one
    assert.ok(pending.validForMs > 0 && pending.validForMs <= 60050, `a queued replacement limits the old popup (${pending.validForMs} ms)`);
    await save({ action: 'cancel' });
    await save({ action: 'stop' });
    assert.strictEqual(state.maintenance, true);
    assert.strictEqual((await heartbeat()).id, 'planned', 'the editor cannot clear maintenance');
    assert.strictEqual((await register(startup)).startupMotd.title, message.title, 'stopping a toast keeps the popup');
    fs.unlinkSync(maintenance);
    assert.strictEqual(await heartbeat(), undefined);
    checkBlf(await storage('en/motd.bin'), expected);
    await save({ ...message, broadcast });
    assert.notStrictEqual((await heartbeat()).id, toast.id, 'explicit republish can send again');
    assert.strictEqual((await register(startup)).startupMotd, undefined, 'popup delivery is optional');
    await save({ ...message, action: 'schedule', startsAt: Date.now() + 60000 });
    await save({ action: 'clear' });
    assert.strictEqual(await heartbeat(), undefined);
    assert.ok(state.scheduled);
    await save({ action: 'cancel' });
    assert.strictEqual(state.scheduled, null);
    assert.strictEqual((await storage('en/motd.bin')).body.toString(), 'original');
    assert.match((await storage('jpn/blue_motd_image.jpg', '12070')).head, /404/);
    const body = 'a'.repeat(509);
    await save({ action: 'publish', title: 'A', body });
    checkBlf(await storage('en/motd.bin'), 'A\r' + body);
    assert.strictEqual(await heartbeat(), undefined);
    // The existing restart in smoke.js waits 1.3 s to flush other files. The successor will be due by then.
    await save({ ...message, action: 'schedule', startsAt: Date.now() + 1000, broadcast, startupPopup: true });
    const queued = state.scheduled;
    assert.strictEqual((await register(startup)).startupMotd, undefined, 'queued announcements stay private');
    checkBlf(await storage('en/motd.bin'), 'A\r' + body);
    return async () => {
        assert.strictEqual((await read(auth))[0], 401, 'server restart expires sessions');
        auth = session(await login(chosen));
        const [status, loaded] = await read(auth);
        assert.strictEqual(status, 200);
        assert.strictEqual(loaded.scheduled, null);
        assert.deepStrictEqual(loaded.current, queued);
        assert.deepStrictEqual((await call('GET', '/status'))[1].notice, queued.broadcast);
        checkBlf(await storage('en/motd.bin'), expected);
        await save({ action: 'clear' }, 409);
        state = loaded;
        const expiresAt = Date.now() + 300;
        await save({ ...message, expiresAt, broadcast, startupPopup: true });
        assert.strictEqual(state.current.broadcast.expiresAt, expiresAt);
        const { startupMotd } = await register(startup);
        assert.strictEqual(startupMotd.image, undefined);
        // the server's clock can read a few ms behind this process's
        assert.ok(startupMotd.validForMs > 0 && startupMotd.validForMs <= 350, String(startupMotd.validForMs));
        await new Promise((resolve) => setTimeout(resolve, 350));
        assert.strictEqual((await call('GET', '/status'))[1].notice, undefined);
        assert.strictEqual((await register(startup)).startupMotd, undefined);
        assert.strictEqual((await storage('en/motd.bin')).body.toString(), 'original');
        const reset = manage('reset');
        assert.strictEqual((await read(auth))[0], 401, 'a reset revokes active sessions immediately');
        assert.strictEqual((await login(chosen))[0], 401);
        auth = session(await login(reset));
        const otherEmail = 'second@example.test';
        const other = session(await login(manage('add', otherEmail), otherEmail));
        assert.strictEqual((await read(other))[1].manager, otherEmail);
        const staleTab = { ...auth, Cookie: other.Cookie };
        assert.strictEqual((await call('POST', route, { action: 'clear', revision: state.revision },
            undefined, staleTab))[0], 403, 'a tab cannot publish as a different signed-in manager');
        manage('revoke');
        assert.strictEqual((await read(auth))[0], 401);
        assert.strictEqual((await read(other))[0], 200, 'managers have independent accounts');
        assert.strictEqual(manage('list'), otherEmail);
        for (let i = 0; i < 5; i++) assert.strictEqual((await login('wrong', otherEmail))[0], 401);
        const limited = await login('wrong', otherEmail);
        assert.strictEqual(limited[0], 429);
        assert.ok(+limited[2]['retry-after'] > 0);
        manage('revoke', otherEmail);
    };
};
