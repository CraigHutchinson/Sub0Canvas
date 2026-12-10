#!/usr/bin/env node
'use strict';

import fs from 'node:fs';
import {
    join,
    resolve,
} from 'node:path';


// A second group after two blank lines.
import './side-effect.js';
const lazy = require('./lazy.js');

export default function main(args = process.argv) {
    const text = `a { brace } ${args.map((a) => `}${a}{`).join('')}`;
    const pattern = /[{}]+/g;
    return text.replace(pattern, '');
}

export const arrow = (x) => x * 2;
export const wide = async ({
    a,
    b,
}) => {
    await lazy(a);
    return b;
};
export * from './more.js';
