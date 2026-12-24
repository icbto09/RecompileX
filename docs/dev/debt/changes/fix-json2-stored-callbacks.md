# libSceNpCommon

## add Functional

- [Unconverted guest functions in other libraries](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - `libSceJson2` converts the allocator methods and allocation functions it reads from guest memory with `rx::GuestCallable`. Still unconverted with `APS5_RX_GUEST`: the stream, notify and destroy methods and the allocator functions that `libSceNpCommon` reads from guest objects. Callbacks declared as `void*` in `libSceRazorCpu`, `libSceGameLiveStreaming`, `libSceHttp2`, `libSceNpTrophy2` and `libSceNpManager` need the same check before a library calls them.
