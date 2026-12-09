// LLM maintained
//
// fibs module for projects that build the skcc command line tool and use
// it as the shader compiler of their sokol_gfx.h shaders. Import it with:
//
//   c.addImport({
//       name: 'skcc',
//       url: 'https://github.com/floooh/skcc',
//       files: ['fibs-skcc-tool.ts'],
//   });
//
// It adds:
//
// - the command 'fibs skcc install': builds the target 'skcc' in a host
//   release config and copies the tool to the project's sdk directory.
//   Run it once, and again after 'fibs update' changes the skcc import.
// - the job 'sokolskcc': runs the installed skcc, with the same arguments
//   as the 'sokolshdc' job of fibs-extras.
//
// The target 'skcc' is only added while 'fibs skcc install' runs (the
// active config can be a cross-compile config). The tool is a unity
// build: src/app/main.c includes the skcc.h implementation and all tool
// modules.
//
// This module can be imported together with fibs-skcc-lib.ts (skcc.h as the
// interface target 'skcc-lib'): no names collide.
import { Builder, Config, Configurer, conf, log, Project, proj, Schema, Target, TargetBuilder, util } from 'jsr:@floooh/fibs@^1';
import { basename } from 'jsr:@std/path@^1';

// skcc root directory (the import directory of this module), set in configure()
let skccRootDir = '';

// true only while 'fibs skcc install' runs: build() adds the target 'skcc'
let installing = false;

// warn only once per fibs run
let warned = false;

export function configure(c: Configurer): void {
    skccRootDir = c.selfDir();
    c.addCommand({ name: 'skcc', help: cmdHelp, run: cmdRun });
    c.addJob({ name: 'sokolskcc', help: jobHelp, validate: jobValidate, build: jobBuild });
}

export function build(b: Builder): void {
    if (installing) {
        addSkccTool(b, b.selfDir());
    }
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

// --- command 'fibs skcc install' ---

function cmdHelp(): void {
    log.helpCmd([
        'skcc install',
    ], 'build the skcc shader compiler for the host platform');
}

async function cmdRun(p: Project, args: string[]): Promise<void> {
    if (args[1] === 'install') {
        await install(p);
    } else {
        throw new Error(`unknown skcc subcommand, type 'fibs help skcc'`);
    }
}

function installDir(p: Project): string {
    return `${p.sdkDir()}/skcc`;
}

function installPath(p: Project): string {
    return `${installDir(p)}/skcc${p.isHostWindows() ? '.exe' : ''}`;
}

function stampPath(p: Project): string {
    return `${installDir(p)}/commit.txt`;
}

// Builds the target 'skcc' in a host release config of the project, copies
// the exe to the sdk dir, then restores the active config.
async function install(p: Project): Promise<void> {
    const activeConfig = p.activeConfig();
    const hostConfig = await findHostConfig(p);
    log.info(`building skcc with config ${hostConfig.name}`);
    installing = true;
    try {
        await proj.configureTargets(hostConfig);
        await proj.generate();
        await proj.build({ buildTarget: 'skcc' });
    } finally {
        // the generated cmake files must match the active config again
        installing = false;
        await proj.configureTargets(activeConfig);
        await proj.generate();
    }
    const src = `${p.distDir(hostConfig.name)}/skcc${p.isHostWindows() ? '.exe' : ''}`;
    util.ensureDir(installDir(p));
    Deno.copyFileSync(src, installPath(p));
    Deno.writeTextFileSync(stampPath(p), headCommit(skccRootDir) ?? '');
    log.info(`skcc installed to ${installPath(p)}`);
}

// first valid release config for the host platform
async function findHostConfig(p: Project): Promise<Config> {
    let names: string[];
    if (p.isHostWindows()) {
        names = ['win-msvc-release'];
    } else if (p.isHostMacOS()) {
        names = ['macos-ninja-release', 'macos-make-release'];
    } else {
        names = ['linux-ninja-release', 'linux-make-release'];
    }
    for (const name of names) {
        const config = p.config(name);
        if ((await conf.validate(p, config, { silent: true, abortOnError: false })).valid) {
            return config;
        }
    }
    throw new Error(`no valid host config to build skcc (tried: ${names.join(', ')})`);
}

// commit hash of a git checkout, read from the .git directory
function headCommit(dir: string): string | undefined {
    try {
        const head = Deno.readTextFileSync(`${dir}/.git/HEAD`).trim();
        if (!head.startsWith('ref: ')) {
            return head;
        }
        const ref = head.slice(5);
        if (util.fileExists(`${dir}/.git/${ref}`)) {
            return Deno.readTextFileSync(`${dir}/.git/${ref}`).trim();
        }
        for (const line of Deno.readTextFileSync(`${dir}/.git/packed-refs`).split('\n')) {
            const [hash, name] = line.trim().split(' ');
            if (name === ref) {
                return hash;
            }
        }
    } catch (_err) {
        // not a git checkout
    }
    return undefined;
}

// warns when skcc is missing or older than the skcc import
function checkInstall(p: Project): boolean {
    if (!util.fileExists(installPath(p))) {
        if (!warned && !installing) {
            log.warn(`skcc not installed, run 'fibs skcc install'`);
            warned = true;
        }
        return false;
    }
    const commit = headCommit(skccRootDir);
    if (!warned && (commit !== undefined) && util.fileExists(stampPath(p))) {
        if (Deno.readTextFileSync(stampPath(p)).trim() !== commit) {
            log.warn(`skcc is older than the skcc import, run 'fibs skcc install'`);
            warned = true;
        }
    }
    return true;
}

// --- job 'sokolskcc' ---

// generator version for the output (--genver)
const VERSION = 1;

type JobArgs = {
    srcDir?: string;
    outDir?: string;
    src: string;
    out?: string;
    slang?: string;
    fmt?: string;
    defines?: string[];
    module?: string;
    reflection?: boolean;
    errfmt?: string;
};

const jobSchema: Schema = {
    srcDir: { type: 'string', optional: true, desc: 'optional source dir (default: target source dir)' },
    outDir: { type: 'string', optional: true, desc: 'optional output dir (default: target build dir)' },
    src: { type: 'string', optional: false, desc: 'GLSL source path (relative to srcDir)' },
    out: { type: 'string', optional: true, desc: 'optional output filename relative to outDir (default: derived from src' },
    slang: { type: 'string', optional: true, desc: 'optional shader language (default: derived from build config)' },
    fmt: { type: 'string', optional: true, desc: 'optional output format (default: sokol)' },
    defines: { type: 'string[]', optional: true, desc: 'optional shader compilation defines' },
    module: { type: 'string', optional: true, desc: 'optional module prefix override' },
    reflection: { type: 'boolean', optional: true, desc: 'enable/disable reflection generation (default: false)' },
    errfmt: { type: 'string', optional: true, desc: 'optional error output format' },
};

function jobHelp(): void {
    log.helpJob('sokolskcc', 'run the skcc shader compiler (sokolshdc compatible arguments)', jobSchema);
}

function jobValidate(args: unknown) {
    return util.validate(args, jobSchema);
}

function jobBuild(p: Project, c: Config, t: Target, args: unknown) {
    const {
        srcDir = t.dir,
        outDir = p.targetBuildDir(t.name, c.name),
        src,
        out = `${basename(src)}.h`,
        slang = defaultSlang(p),
        fmt = 'sokol',
        defines,
        module,
        reflection = false,
        errfmt,
    } = util.safeCast<JobArgs>(args, jobSchema);
    const input = `${srcDir}/${src}`;
    const output = `${outDir}/${out}`;
    const skcc = installPath(p);
    const installed = checkInstall(p);
    const skccArgs = [
        '--input',
        input,
        '--output',
        output,
        '--genver',
        `${VERSION}`,
        '--slang',
        slang,
        '--errfmt',
        errFmt(p, errfmt),
        '--format',
        fmt,
        '--bytecode',
    ];
    if (defines !== undefined) {
        skccArgs.push('--defines', defines.join(':'));
    }
    if (module !== undefined) {
        skccArgs.push('--module', module);
    }
    if (reflection === true) {
        skccArgs.push('--reflection');
    }
    return {
        name: 'sokolskcc',
        // skcc is an input: shaders are compiled again after 'fibs skcc install'
        // (only when it exists: job inputs must exist)
        inputs: installed ? [input, skcc] : [input],
        outputs: [output],
        addOutputsToTargetSources: true,
        commands: [[skcc, ...skccArgs]],
    };
}

// shader language from the sokol_gfx backend define or the platform
// (the same rules as the sokolshdc job of fibs-extras)
function defaultSlang(p: Project): string {
    if (p.findCompileDefinition('SOKOL_GLCORE')) {
        return p.isMacOS() ? 'glsl410' : 'glsl430';
    } else if (p.findCompileDefinition('SOKOL_GLES3')) {
        return p.isAndroid() ? 'glsl310es' : 'glsl300es';
    } else if (p.findCompileDefinition('SOKOL_D3D11')) {
        return 'hlsl5';
    } else if (p.findCompileDefinition('SOKOL_METAL')) {
        return p.isMacOS() ? 'metal_macos' : 'metal_ios:metal_sim';
    } else if (p.findCompileDefinition('SOKOL_WGPU')) {
        return 'wgsl';
    } else if (p.findCompileDefinition('SOKOL_VULKAN')) {
        return 'spirv_vk';
    }
    switch (p.platform()) {
        case 'macos':
            return 'metal_macos';
        case 'ios':
            return 'metal_ios:metal_sim';
        case 'windows':
            return 'hlsl5';
        case 'emscripten':
        case 'android':
            return 'glsl300es';
        default:
            return 'glsl430';
    }
}

// error format: the argument, or the format of the compiler
function errFmt(p: Project, errfmt: string | undefined): string {
    if (errfmt !== undefined) {
        return errfmt;
    }
    return p.isMsvc() ? 'msvc' : 'gcc';
}
