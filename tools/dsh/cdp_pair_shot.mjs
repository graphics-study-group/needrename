// Capture a page twice, five seconds apart, in one session.
//
// The frame-freeze symptom is a picture that never changes while the page runs unpaused,
// so the evidence is two captures from the same live page that differ. cdp_shot.mjs loads
// the page once and captures once; this one captures twice with a gap.
//
// Usage: node cdp_pair_shot.mjs <devtools-http-base> <page-url> <out-1.png> <out-2.png> [wait-ms] [width] [height]

const base = process.argv[2] ?? 'http://127.0.0.1:9222';
const pageUrl = process.argv[3];
const out1 = process.argv[4];
const out2 = process.argv[5];
const waitMs = Number.parseInt(process.argv[6] ?? '20000', 10);
const width = Number.parseInt(process.argv[7] ?? '900', 10);
const height = Number.parseInt(process.argv[8] ?? '700', 10);

if (!pageUrl || !out1 || !out2) {
    console.error('usage: node cdp_pair_shot.mjs <base> <url> <out1> <out2> [wait-ms] [width] [height]');
    process.exit(2);
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

async function findPageTarget() {
    const deadline = Date.now() + 30000;
    while (Date.now() < deadline) {
        try {
            const response = await fetch(`${base}/json`);
            const targets = await response.json();
            const page = targets.find((t) => t.type === 'page' && t.webSocketDebuggerUrl);
            if (page) {
                return page;
            }
        } catch {
            // The browser is still starting.
        }
        await sleep(250);
    }
    throw new Error('no page target appeared on the debugging endpoint');
}

function makeCdp(ws) {
    let nextId = 1;
    const pending = new Map();
    ws.addEventListener('message', (event) => {
        const message = JSON.parse(event.data);
        if (message.id !== undefined) {
            const entry = pending.get(message.id);
            if (entry) {
                pending.delete(message.id);
                if (message.error) {
                    entry.reject(new Error(`${entry.method}: ${message.error.message}`));
                } else {
                    entry.resolve(message.result);
                }
            }
        } else if (message.method === 'Runtime.consoleAPICalled') {
            const text = message.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
            console.log(`[console.${message.params.type}] ${text}`);
        } else if (message.method === 'Log.entryAdded') {
            console.log(`[log.${message.params.entry.level}] ${message.params.entry.text}`);
        }
    });
    return (method, params = {}) => {
        const id = nextId++;
        return new Promise((resolve, reject) => {
            pending.set(id, { resolve, reject, method });
            ws.send(JSON.stringify({ id, method, params }));
        });
    };
}

const target = await findPageTarget();
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((resolve, reject) => {
    ws.addEventListener('open', resolve, { once: true });
    ws.addEventListener('error', reject, { once: true });
});

const cdp = makeCdp(ws);
await cdp('Page.enable');
await cdp('Runtime.enable');
await cdp('Log.enable');
await cdp('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 1, mobile: false });

const { writeFile } = await import('node:fs/promises');
const capture = async (path) => {
    const shot = await cdp('Page.captureScreenshot', { format: 'png', captureBeyondViewport: false });
    await writeFile(path, Buffer.from(shot.data, 'base64'));
    console.log(`captured ${path}`);
};

await cdp('Page.navigate', { url: pageUrl });
await sleep(waitMs);
await capture(out1);
await sleep(5000);
await capture(out2);
ws.close();
process.exit(0);
