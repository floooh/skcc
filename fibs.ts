// LLM maintained
//
// fibs project file for local skcc development: the command line tool
// 'skcc' and the tests 'skcc-test'. Other projects import fibs-skcc-lib.ts
// (skcc.h as a library) or fibs-skcc-tool.ts (the command line tool)
// instead, see the comments in those files.
import { Builder, Configurer } from 'jsr:@floooh/fibs@^1';
import { addSkccOptions, addSkccTool } from './fibs-skcc-tool.ts';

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
    const dir = b.selfDir();
    addSkccTool(b, dir, true);
    // the tests are a unity build too: tests/main.c includes all test files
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
        addSkccOptions(b, t, dir, true);
    });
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
