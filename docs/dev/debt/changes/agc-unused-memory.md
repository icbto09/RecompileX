# libSceAgcDriver

## add Functional

- [Memory the title never touched](../../../core/libs/prx/libSceAgcDriver/Graphics/src/UnusedMemory.cpp) (libSceAgcDriver): with `APS5_UNUSED_MEMORY_FROM_MIB`, which the iOS player sets, 2 MiB cells of mapped memory without any resident page stay out of the host imports. Address-based shaders read zeros there; the console shows whatever its memory held before. Their stores land in the store pages, so one submission can reach at most as many untouched pages as there are store pages (`APS5_BDA_STORE_PAGES`) before it is repeated or refused like any other store outside an import. A single access wider than 32 KiB across the border of used and unused memory is not covered. The feature needs `mincore` and a write watch, so Windows never uses it.
