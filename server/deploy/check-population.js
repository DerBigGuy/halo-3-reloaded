// Read-only check of the two public endpoints used by Halo 3 clients.
'use strict';
const http = require('http');
const https = require('https');

function read(url, limit) {
    return new Promise((resolve, reject) => {
        const client = url.protocol === 'https:' ? https : http;
        const request = client.get(url, { agent: false }, response => {
            response.on('error', reject);
            if (response.statusCode !== 200) {
                response.destroy();
                reject(new Error(url.pathname + ' returned HTTP ' + response.statusCode));
                return;
            }
            const chunks = [];
            let size = 0;
            response.on('data', chunk => {
                size += chunk.length;
                if (size > limit) response.destroy(new Error('Unexpected response size'));
                else chunks.push(chunk);
            });
            response.on('end', () => resolve(Buffer.concat(chunks)));
        });
        request.setTimeout(8000, () => request.destroy(new Error('Population request timed out')));
        request.on('error', reject);
    });
}

async function checkPopulation(api, storage) {
    const status = new URL('/status', api);
    const file = new URL('/storage/title/tracked/11855/default_hoppers/dynamic_hopper_statistics.bin', storage);
    async function online() {
        const n = JSON.parse(await read(status, 65536)).playersOnlineByGame?.halo3;
        if (!Number.isSafeInteger(n) || n < 0) throw new Error('Missing Halo 3 status count');
        return n;
    }
    const before = await online();
    const bytes = await read(file, 337);
    if (bytes.length !== 337 || bytes.toString('ascii', 48, 52) !== 'mmhs')
        throw new Error('Unexpected matchmaking statistics format');
    const total = bytes.readUInt32BE(60);
    const sample = [108, 19, 109, 3, 106, 2, 125, 2, 127, 2, 114, 1];
    let frozen = total === 32;
    for (let i = 0; i < 64; ++i)
        frozen = frozen && bytes.readUInt32BE(64 + i * 4) === (sample[i] ?? 0);
    if (frozen) throw new Error('Legacy 32-player sample in title storage. Halo 3 status reports ' + before);
    if (total !== before) {
        const after = await online();
        if (total !== after)
            throw new Error('Title storage reports ' + total + ', Halo 3 status before/after ' + before + '/' + after);
    }
    return total;
}

module.exports = checkPopulation;
if (require.main === module) {
    const [, , api = 'http://127.0.0.1:8080', storage = 'http://127.0.0.1:8000'] = process.argv;
    checkPopulation(api, storage).then(n => console.log('Halo 3 total matches title storage:', n))
        .catch(error => { console.error(error.message); process.exitCode = 1; });
}
