import { total } from './util.js';

const LIMIT = 3;

// Adds the values the caller passes, up to the limit.
export function start(values) {
    const kept = values.slice(0, LIMIT);
    return total(kept);
}

export class Counter {
    count = 0;

    add(value) {
        this.count += value;
        return this.count;
    }

    reset() {
        this.count = 0;
    }
}
