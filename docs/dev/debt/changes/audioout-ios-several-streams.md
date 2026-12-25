# libSceAudioOut

## add Functional

- [Several sound streams on iOS](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) - SDL allows one stream on a driver that only has a default output, and marks CoreAudio on iOS so. The build-time [patch](../../../cmake/PatchSdlCoreAudio.cmake) to SDL2 74be4c2836da0940f0144d0d97852606f9ab11e9 lists the output as a device instead, so each AudioOut port and AudioOut2 context opens its own audio queue. It has not been compiled for iOS or heard yet. Capture stays limited to one stream. Builds with `ANYPS5_USE_SYSTEM_DEPS=ON` use the system SDL2.
