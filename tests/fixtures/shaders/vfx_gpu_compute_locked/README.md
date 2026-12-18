# Vulkan reflection captures

The original compute capture has its own provenance in `provenance.json`.
The four additional pairs exercise the parser with actual DXC output.
They confer no production tool approval or device qualification.

Use DXC v1.10.2611 on Linux x86-64 (release archive SHA-256
`71ee050836a94a9086dd8dfae37c7aa82e7bec55743f4601c3c38d6fb648f005`).
From the repository root, run the following with DXC, spirv-val and SPIRV-Cross on PATH.

```sh
for t in "sort cs VfxGpuSortMain sort" "draw vs VfxGpuOrderedVSMain ordered" "draw vs VfxGpuVSMain direct" "draw ps VfxGpuPSMain particle";
do set -- $t;
f=tests/fixtures/shaders/vfx_gpu_compute_locked/$4;
dxc -nologo -HV 2021 -Ges -Zpc -Gis -O3 -spirv -fspv-target-env=vulkan1.3 -fvk-use-gl-layout -T $2_6_0 -E "$3" assets/shaders/runtime/vfx_gpu_$1.hlsl -Fo "$f.spv";
spirv-val --target-env vulkan1.3 "$f.spv";
spirv-cross "$f.spv" --reflect --output "$f.json";
done
```
