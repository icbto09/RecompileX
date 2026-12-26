# libSceAgcDriver

## add Functional

- [Slow GPU batches](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GpuPace.cpp) (libSceAgcDriver): on macOS and iOS a command buffer that runs for some seconds is stopped as a hang and the device is lost. The driver gives compute programs from slow batches command buffers of their own (`APS5_SLOW_BATCH_MS`). Slow batches are only found after they ran, so the first one is not split, and a batch that is slow because of its draws is not split at all. One dispatch that takes too long on its own still loses the device. Closes when: such a dispatch is recorded in parts, for an indirect one with counts the GPU splits.
