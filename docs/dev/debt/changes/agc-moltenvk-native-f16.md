# libSceAgcDriver

## add Functional

- [Native f16 arithmetic on MoltenVK](../../../core/libs/prx/libSceAgcDriver/Execution/src/Float16ArithmeticProbe.cpp) (libSceAgcDriver) - MoltenVK does not report that 16-bit floats keep denormals, so the driver measures it at startup and uses native f16 when every probe result matches the emulation. The probe has run on llvmpipe only, treated like MoltenVK (823,296 results match, and a forced difference withdraws native f16). No Apple GPU has run it yet.
