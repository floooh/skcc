// LLM maintained
import { Builder, Configurer } from 'jsr:@floooh/fibs@^1';

// module groups under src/, in dependency order
const GROUPS = ['base', 'front', 'spirv', 'opt', 'back', 'out', 'driver'];

export function configure(_c: Configurer): void {
}

export function build(b: Builder): void {
    b.setProjectName('skcc');
    if (b.isMsvc()) {
        b.addCompileOptions(['/W4', '/std:c11', '/wd4100']);
        b.addCompileDefinitions({ _CRT_SECURE_NO_WARNINGS: '1' });
    } else {
        b.addCompileOptions(['-std=c99', '-Wall', '-Wextra', '-Wpedantic', '-Wshadow', '-Wno-unused-parameter']);
        b.addCompileOptions({ opts: ['-Werror'], buildMode: 'debug' });
    }

    // all modules except the CLI entry point
    b.addTarget('skcc-lib', 'lib', (t) => {
        t.setDir('src');
        t.addSources(GROUPS.flatMap((g) => listSources(b, `src/${g}`).map((f) => `${g}/${f}`)));
        t.addIncludeDirectories({ dirs: ['.'], scope: 'public' });
    });

    // libm is a separate library on Linux
    const libs = b.isLinux() ? ['skcc-lib', 'm'] : ['skcc-lib'];

    b.addTarget('skcc', 'plain-exe', (t) => {
        t.setDir('src/app');
        t.addSources(listSources(b, 'src/app'));
        t.addLibraries(libs);
    });

    b.addTarget('skcc-test', 'plain-exe', (t) => {
        t.setDir('tests');
        t.addSources(listSources(b, 'tests'));
        t.addLibraries(libs);
        // forward slashes: Windows backslashes are escapes in a C string
        const dir = b.projectDir().replaceAll('\\', '/');
        t.addCompileDefinitions({ SKCC_TEST_DIR: `\\"${dir}/tests\\"` });
    });
}

// list .c and .h files in a project-relative directory (sorted, no recursion)
function listSources(b: Builder, dir: string): string[] {
    const res: string[] = [];
    for (const e of Deno.readDirSync(`${b.projectDir()}/${dir}`)) {
        if (e.isFile && (e.name.endsWith('.c') || e.name.endsWith('.h'))) {
            res.push(e.name);
        }
    }
    return res.sort();
}
