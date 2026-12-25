# libSceAgcDriver

## add Functional

- [Images a dispatch replaces](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver): with `APS5_PROVEN_OVERWRITE`, which the iOS player sets, pending results and depth surfaces inside an image that a dispatch provably overwrites are dropped before the dispatch is recorded. If recording it fails afterwards, those results are lost; on the console the memory would still hold them. A dropped image whose DCC keys read as a clear code returns to that clear color at its next use, where the console would read the replacing dispatch's bytes through the old keys. Draws that cover a whole target are not proved and still store what lies beneath.
