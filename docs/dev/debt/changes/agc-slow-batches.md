# libSceAgcDriver

## add Functional

- [Slow GPU batches](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GpuPace.cpp) (libSceAgcDriver): on macOS and iOS a command buffer that runs for some seconds is stopped as a hang and the device is lost. The driver gives compute programs from slow batches command buffers of their own (`APS5_SLOW_BATCH_MS`). Slow batches are only found after they ran, so the first one is not split, and a batch that is slow because of its draws is not split at all. A slow direct dispatch is run in parts if that is faster, but its first run is whole, and it stays in one command buffer. An indirect dispatch, one whose program keeps shared or scratch memory in a buffer, and one that is split into its waves always stay whole. A program whose groups wait for groups with a higher index would not end in parts. Closes when: slow work is measured before it can hang, and indirect dispatches are recorded in parts with counts the GPU splits.
