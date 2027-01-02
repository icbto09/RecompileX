# libSceAgcDriver

## add Functional

- **[Native multisample depth publication pending clears]:** [`DepthSurface.cpp`](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) realizes tracked full fills and armed HTILE clears for publishable D32 owners. Publication synchronizes matching queued HTILE mask dispatches without holding the surface list lock. Unarmed, discarded and unsupported fast-clear transitions, mask clears with a separate stencil plane, partial or mixed HTILE/stencil fills and guest writes that race the HTILE clear itself are still rejected. Writes over the planes that an armed full clear replaces end the owner at a publication without a store, and a draw starts from the clear; a rewritten HTILE does so only after a fill noted with its pattern, not after a clear dispatch. Sample-preserving D16/D16S8 publication remains unsupported. A queued HTILE dispatch still cannot be settled on a thread without its active recorder.
