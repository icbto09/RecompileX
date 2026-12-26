# libkernel

## add Functional

- [Direct memory in a file](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) (libkernel) - on iOS and macOS a temporary file can back direct memory (`APS5_DIRECT_MEMORY_FOLDER`), so that it does not count against the memory limit of the process. The pages still take the phone's memory while the GPU imports them. A piece that the title maps twice, or that an import holds, stays outside the file, and pieces in the file are not renewed when the title fills them with zeros. The file grows with every new piece; released ranges are only punched out. Closes when: imports of memory that nothing reads can be dropped, so that the system can write it to storage
