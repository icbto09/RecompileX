# libSceAgcDriver

## change [Buffer destruction on MoltenVK]

- [Buffer destruction on MoltenVK](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DeferredDestruction.cpp) (libSceAgcDriver): MoltenVK makes every live `SHADER_DEVICE_ADDRESS` buffer resident, unretained, in each command buffer that uses device addresses, also in ones submitted after its release ([KhronosGroup/MoltenVK#2876](https://github.com/KhronosGroup/MoltenVK/issues/2876)). On MoltenVK, such buffers and the memory they were bound to are therefore destroyed only while the graphics queue is idle: a submission waits for that once 512 objects wait or the oldest has waited 100 ms. Buffers created without a device address, and memory that never held one with it, are destroyed at once. An object the wrapped functions did not create also waits. `APS5_NO_DEFERRED_DESTRUCTION=1` turns the waiting off; remove it once MoltenVK fixes #2876.
