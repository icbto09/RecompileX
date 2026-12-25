# libSceAgcDriver

## add Functional

- [Mesh shaders on MoltenVK](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (libSceAgcDriver) - the released MoltenVK 1.4.2 has no `VK_EXT_mesh_shader`, so geometry programs fail there. The Mac player build uses [MoltenVK with an unmerged upstream change](../../../tools/ios/build-moltenvk.sh). Metal limits a mesh group's shared variables and staged outputs to 32 KiB together. Vulkan has no such combined limit, so the driver cannot check it and Metal refuses the pipeline. Not run on a device yet.
- [Memory limit of an iOS process](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MemoryBudget.cpp) (libSceAgcDriver) - on iOS the device-local budget is at most the reported usage plus what `os_proc_available_memory` still allows, less 384 MiB, and host imports count as usage. The reserve is an estimate. A title that allocates more than that within a second can still be ended by iOS, since the caches read the budget once a second.
