// LLM maintained
import { Builder, Configurer, TargetBuilder } from 'jsr:@floooh/fibs@^1';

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

// Adds the targets skcc (command line tool) and, with tests, skcc-test. dir
// is the skcc root directory. Other projects call this to build skcc as a tool
// (fibs-extras/sokolskcc.ts), so all paths are absolute and all options are on
// the targets. Both targets are unity builds: one translation unit with the
// skcc.h implementation (src/app/unity.h); the other .c files are included,
// not compiled on their own.
export function addTargets(b: Builder, dir: string, tests: boolean): void {
    const options = (t: TargetBuilder) => {
        t.addIncludeDirectories([dir, `${dir}/src`]);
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
        // libm is a separate library on Linux
        if (b.isLinux()) {
            t.addLibraries(['m']);
        }
    };

    b.addTarget('skcc', 'plain-exe', (t) => {
        t.setDir(dir);
        t.addSources(['skcc.h', 'src/app/main.c']);
        options(t);
    });

    if (tests) {
        b.addTarget('skcc-test', 'plain-exe', (t) => {
            t.setDir(`${dir}/tests`);
            t.addSources(['main.c']);
            t.addIncludeDirectories([`${dir}/tests`]);
            // forward slashes: Windows backslashes are escapes in a C string
            const fwdDir = dir.replaceAll('\\', '/');
            t.addCompileDefinitions({ SKCC_TEST_DIR: `\\"${fwdDir}/tests\\"` });
            // optional: a local sokol_gfx.h for the SKCC_SOKOL_GLUE tests
            const sokolDir = sokolGfxDir();
            if (sokolDir) {
                t.addIncludeDirectories([sokolDir]);
                t.addCompileDefinitions({ SKCC_TEST_SOKOL: '1' });
            }
            options(t);
        });
    }
}

// directory with sokol_gfx.h: env SKCC_SOKOL_DIR, or ~/projects/sokol; undefined when not found
function sokolGfxDir(): string | undefined {
    const home = Deno.env.get('HOME') ?? Deno.env.get('USERPROFILE') ?? '';
    const dir = Deno.env.get('SKCC_SOKOL_DIR') ?? `${home}/projects/sokol`;
    try {
        Deno.statSync(`${dir}/sokol_gfx.h`);
        return dir;
    } catch {
        return undefined;
    }
}
