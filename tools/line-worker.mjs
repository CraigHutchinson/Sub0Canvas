// One line per native request and reply. Answers come in order, or, of a worker started with `tagged`, as `<n> <answer>` in the order they are ready,
// n counting the lines sent to it from 1.
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';

export function createLineWorker(exe, args, { name, most = 8, tagged = false, onClose = () => {} }) {
    const child = spawn(exe, args, { stdio: ['pipe', 'pipe', 'ignore'], windowsHide: true });
    const pending = new Map();   // request number to its promise, oldest first
    let sent = 0;
    let closed = false;
    const end = (error) => {
        if (closed) return;
        closed = true;
        child.kill();
        onClose();
        for (const request of pending.values()) request.reject(error);
        pending.clear();
    };
    const lines = createInterface({ input: child.stdout, crlfDelay: Infinity });
    lines.on('line', (line) => {
        let number = pending.keys().next().value;
        let answer = line;
        if (tagged) {
            const space = line.indexOf(' ');
            number = Number(line.slice(0, space));
            answer = line.slice(space + 1);
            // What cannot be matched would leave a caller waiting for ever.
            if (space < 1 || !pending.has(number)) return end(new Error(`${name} worker answered no request`));
        }
        pending.get(number)?.resolve(answer);
        pending.delete(number);
    });
    child.on('error', end);
    child.stdin.on('error', end);
    child.on('close', () => end(new Error(`${name} worker closed`)));
    // `line` is one request as text, without a newline.
    const sendLine = (line) => {
        if (closed || pending.size >= most) return Promise.reject(new Error(`${name} session unavailable or busy`));
        const result = new Promise((resolve, reject) => pending.set(++sent, { resolve, reject }));
        child.stdin.write(line + '\n');
        return result;
    };
    return {
        sendLine,
        send: (message) => sendLine(JSON.stringify(message)),
        close: () => end(new Error(`${name} session closed`)),
    };
}
