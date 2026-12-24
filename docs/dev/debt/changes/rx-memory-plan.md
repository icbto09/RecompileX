# recompiler

## add Functional

- [Memory plan for PRAGMATA](../../../core/recompiler/src/MemoryPlan.cpp) (iPhone translation) - PPSA02530 hard-codes 133 GiB of graphics addresses that iOS cannot map, so [its plan](../../../tools/ios/convert/memory-plans/PPSA02530.txt) moves four areas and shrinks three: 112 to 12 GiB, 12 to 4 GiB and 8 to 4 GiB. How much of each area the game uses is not measured, so areas 1 and 2 may be too small. Nothing in the arena reserves the areas, and an ordinary allocation that does not fit in the 5.9 GiB below them could land in one. The use of `0x3c00000000`, the end of the largest area, at `0x8b7e7b5` is not covered by the plan.
