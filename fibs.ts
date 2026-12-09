// LLM maintained
import { Builder, Configurer, TargetBuilder } from 'jsr:@floooh/fibs@^1';

// module groups under src/, in dependency order
const GROUPS = ['base', 'front', 'spirv', 'opt', 'back', 'out', 'driver'];

export function configure(c: Configurer): void {
    // VSCode configs (macos-vscode-debug, ...) and the vscode opener
    c.addImport({
        name: 'extras',
        url: 'https://github.com/floooh/fibs-extras',
        files: ['vscode.ts'],
    });
}

export function build(b: Builder): void {
    b.setProjectName('skcc');
    addTargets(b, b.selfDir(), true);
}

// Adds the targets skcc-lib, skcc and (with tests) skcc-test. dir is the
// skcc root directory. Other projects call this to build skcc as a tool
// (fibs-extras/sokolskcc.ts), so all paths are absolute and all options
// are on the targets.
export function addTargets(b: Builder, dir: string, tests: boolean): void {
    const options = (t: TargetBuilder) => {
        if (b.isMsvc()) {
            t.addCompileOptions(['/W4', '/std:c11', '/wd4100']);
            t.addCompileDefinitions({ _CRT_SECURE_NO_WARNINGS: '1' });
        } else {
            t.addCompileOptions(['-std=c99', '-Wall', '-Wextra', '-Wpedantic', '-Wshadow', '-Wno-unused-parameter']);
            if (b.isClang()) {
                // dead code after a noreturn call (MSVC warns with C4702)
                t.addCompileOptions(['-Wunreachable-code-return']);
            }
            t.addCompileOptions({ opts: ['-Werror'], buildMode: 'debug' });
        }
    };

    // all modules except the CLI entry point
    b.addTarget('skcc-lib', 'lib', (t) => {
        t.setDir(`${dir}/src`);
        t.addSources(GROUPS.flatMap((g) => listSources(`${dir}/src/${g}`).map((f) => `${g}/${f}`)));
        t.addIncludeDirectories({ dirs: [`${dir}/src`], scope: 'public' });
        options(t);
    });

    // libm is a separate library on Linux
    const libs = b.isLinux() ? ['skcc-lib', 'm'] : ['skcc-lib'];

    b.addTarget('skcc', 'plain-exe', (t) => {
        t.setDir(`${dir}/src/app`);
        t.addSources(listSources(`${dir}/src/app`));
        t.addLibraries(libs);
        options(t);
    });

    if (tests) {
        b.addTarget('skcc-test', 'plain-exe', (t) => {
            t.setDir(`${dir}/tests`);
            t.addSources(listSources(`${dir}/tests`));
            t.addLibraries(libs);
            // forward slashes: Windows backslashes are escapes in a C string
            const fwdDir = dir.replaceAll('\\', '/');
            t.addCompileDefinitions({ SKCC_TEST_DIR: `\\"${fwdDir}/tests\\"` });
            options(t);
        });
    }
}

// list .c and .h files in a directory (sorted, no recursion)
function listSources(dir: string): string[] {
    const res: string[] = [];
    for (const e of Deno.readDirSync(dir)) {
        if (e.isFile && (e.name.endsWith('.c') || e.name.endsWith('.h'))) {
            res.push(e.name);
        }
    }
    return res.sort();
}
