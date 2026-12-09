// LLM maintained
//
// fibs module for projects that build the skcc command line tool. Import
// it with:
//
//   c.addImport({
//       name: 'skcc',
//       url: 'https://github.com/floooh/skcc',
//       files: ['fibs-skcc-tool.ts'],
//   });
//
// It adds the executable target 'skcc'. The tool is a unity build: one
// translation unit (src/app/main.c includes src/app/unity.h with the
// skcc.h implementation and all tool modules).
//
// This module can be imported together with fibs-skcc.ts (skcc.h as the
// interface target 'skcc-lib'): no names collide.
import { Builder, TargetBuilder } from 'jsr:@floooh/fibs@^1';

export function build(b: Builder): void {
    addSkccTool(b, b.selfDir());
}

// Adds the executable target 'skcc'. dir is the skcc root directory.
// werror: warnings are errors in debug builds (local development only).
export function addSkccTool(b: Builder, dir: string, werror = false): void {
    b.addTarget('skcc', 'plain-exe', (t) => {
        t.setDir(dir);
        t.addSources(['src/skcc.h', 'src/app/main.c']);
        addSkccOptions(b, t, dir, werror);
    });
}

// Compiler options of the skcc tool and the skcc tests.
export function addSkccOptions(b: Builder, t: TargetBuilder, dir: string, werror: boolean): void {
    t.addIncludeDirectories([`${dir}/src`]);
    if (b.isMsvc()) {
        t.addCompileOptions(['/W4', '/std:c11', '/wd4100']);
        t.addCompileDefinitions({ _CRT_SECURE_NO_WARNINGS: '1' });
    } else {
        t.addCompileOptions(['-std=c99', '-Wall', '-Wextra', '-Wpedantic', '-Wshadow', '-Wno-unused-parameter']);
        if (b.isClang()) {
            // dead code after a noreturn call (MSVC warns with C4702)
            t.addCompileOptions(['-Wunreachable-code-return']);
        }
        if (werror) {
            t.addCompileOptions({ opts: ['-Werror'], buildMode: 'debug' });
        }
    }
    // libm is a separate library on Linux
    if (b.isLinux()) {
        t.addLibraries(['m']);
    }
}
