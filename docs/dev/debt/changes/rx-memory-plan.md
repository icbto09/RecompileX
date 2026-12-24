# recompiler

## add Functional

- [Memory plan for PRAGMATA](../../../core/recompiler/src/MemoryPlan.cpp) (iPhone translation) - PPSA02530 hard-codes 133 GiB of graphics addresses that iOS cannot map, so [its plan](../../../tools/ios/convert/memory-plans/PPSA02530.txt) moves four areas and shrinks three: 112 to 31 GiB, 12 to 4 GiB and 8 to 4 GiB. The game reserves more of the largest area than it maps: 12 GiB ran out at the start screen, and how much a level needs is not measured. Nothing in the arena reserves the areas, and an ordinary allocation that does not fit in the 1.9 GiB below them could land in one. The plan needs a `libc` that leaves the host at most 16 GiB of address space.
