// The name a machine's timing baselines go by (perf/baselines/<id>.json, perf/k0/<id>.json): what the numbers depend on, not what the machine is called, because
// this repository is public. One rule for both users: K0 imports it, and CMake runs this file to set SUB0PERF_HOST (docs/TESTING.md, "Performance").
import { arch, cpus, platform } from 'node:os';
import { pathToFileURL } from 'node:url';

const SYSTEMS = { win32: 'windows', darwin: 'macos', linux: 'linux' };

const slug = (s) => s.toLowerCase().replace(/\((r|tm|c)\)/g, '').replace(/@.*$/, '').replace(/\b(cpu|processor|\d+-core)\b/g, '')
    .replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '');

/** `<system>-<arch>-<cpu model>-<logical cpus>t`, for example `linux-x64-amd-epyc-7763-8t`. Two machines of one specification share it. */
export function platformId({ system, arch: a, cpu, logicalCpus }) {
    return [SYSTEMS[system] ?? slug(system), slug(a), slug(cpu ?? '') || 'unknown-cpu', `${logicalCpus}t`].join('-');
}

export const thisPlatform = () => {
    const c = cpus();
    return platformId({ system: platform(), arch: arch(), cpu: c[0]?.model ?? '', logicalCpus: c.length });
};

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) process.stdout.write(thisPlatform());
