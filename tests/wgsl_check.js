// LLM maintained
// validates WGSL files with Deno's WebGPU (wgpu/naga): deno run --unstable-webgpu --allow-read wgslcheck.js file...
const adapter = await navigator.gpu.requestAdapter();
if (!adapter) { console.error("no adapter"); Deno.exit(2); }
// all adapter features: enable extensions like dual_source_blending
const device = await adapter.requestDevice({ requiredFeatures: [...adapter.features] });
let bad = 0;
for (const f of Deno.args) {
    const code = Deno.readTextFileSync(f);
    device.pushErrorScope("validation");
    device.createShaderModule({ code });
    const err = await device.popErrorScope();
    if (err) { console.log(`${f}: ${err.message}`); bad++; }
}
Deno.exit(bad ? 1 : 0);
