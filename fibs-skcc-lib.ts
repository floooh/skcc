// LLM maintained
//
// fibs module for projects that use skcc.h as a library. Import it with:
//
//   c.addImport({
//       name: 'skcc',
//       url: 'https://github.com/floooh/skcc',
//       files: ['fibs-skcc-lib.ts'],
//   });
//
// It adds the interface target 'skcc-lib': the include directory src/
// (for '#include "skcc.h"') and libm on Linux. A target that depends on
// 'skcc-lib' compiles the implementation in one of its own source files
// (#define SKCC_IMPL and at least one SKCC_ENABLE_*, see src/skcc.h).
//
// This module can be imported together with fibs-skcc-tool.ts (the
// command line tool, target 'skcc'): no names collide.
import { Builder } from 'jsr:@floooh/fibs@^1';

export function build(b: Builder): void {
    addSkccLib(b, b.selfDir());
}

// Adds the interface target 'skcc-lib'. dir is the skcc root directory.
export function addSkccLib(b: Builder, dir: string): void {
    b.addTarget('skcc-lib', 'interface', (t) => {
        t.setDir(dir);
        t.addIncludeDirectories([`${dir}/src`]);
        // libm is a separate library on Linux
        if (b.isLinux()) {
            t.addLibraries(['m']);
        }
    });
}
