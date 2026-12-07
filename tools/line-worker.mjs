// One line per native request and reply. Browse additionally sends a startup banner.
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';

export function createLineWorker(exe, args, { name, banner = false, onClose = () => {} }) {
    const child = spawn(exe, args, { stdio: ['pipe', 'pipe', 'ignore'], windowsHide: true });
    const pending = [];
    let closed = false;
    const end = (error) => {
        if (closed) return;
        closed = true;
        child.kill();
        onClose();
        for (const request of pending.splice(0)) request.reject(error);
    };
    const receive = () => new Promise((resolve, reject) => pending.push({ resolve, reject }));
    const ready = banner ? receive() : undefined;
    const lines = createInterface({ input: child.stdout, crlfDelay: Infinity });
    lines.on('line', (line) => {
        const next = pending.shift();
        if (next) next.resolve(line);
    });
    child.on('error', end);
    child.stdin.on('error', end);
    child.on('close', () => end(new Error(`${name} worker closed`)));
    // `line` is one request as text, without a newline.
    const sendLine = (line) => {
        if (closed || pending.length >= 8) return Promise.reject(new Error(`${name} session unavailable or busy`));
        const result = receive();
        child.stdin.write(line + '\n');
        return result;
    };
    return {
        ready,
        sendLine,
        send: (message) => sendLine(JSON.stringify(message)),
        close: () => end(new Error(`${name} session closed`)),
    };
}
