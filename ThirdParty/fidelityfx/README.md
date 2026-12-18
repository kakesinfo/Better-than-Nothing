# AMD FidelityFX Shadow Denoiser

These GPU headers are unmodified copies from **AMD FidelityFX SDK 1.1.4**
(commit `c6efa6bf7f2027b3ec94f28578bb5965eabb9e55`), under the MIT license
reproduced in `LICENSE.txt`.

Source: https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/v1.1.4

The renderer uses the official Shadow Denoiser tile-classification, temporal
reprojection and spatial-filter algorithms. `Shaders/rtshadows/` contains only
the Vulkan resource-binding adapter and entry points needed by this project.

This chain is used for ray-traced shadows. Bend screen-space shadows write
directly to their output target and do not use this denoiser. AO uses the
project's continuous mean/variance spatio-temporal filter in
`Shaders/ao/ao_denoise.comp` instead. Converting continuous AO into Bernoulli
samples for this binary shadow chain added temporal flicker, especially in
GTAO, so that adapter is not used for AO.

This is the classical open-source spatio-temporal Shadow Denoiser, not the
newer closed-source, DX12-only **FSR Ray Regeneration** provider from FSR SDK
2.x.
