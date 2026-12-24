#define FUNCTION(name, body) \
    ".p2align 4\n" \
    ".globl " name "\n" \
    ".type " name ", @function\n" \
    name ":\n" \
    body \
    "ret\n" \
    ".size " name ", . - " name "\n"

#define PLACE(name) ".globl " name "\n" name ":\n"

__asm__(
    ".text\n"
    FUNCTION("rx_plan_area",
        PLACE("rx_plan_base")
        "movabsq $0x2000000000, %rdx\n"
        PLACE("rx_plan_size")
        "movabsq $0x1c00000000, %r9\n"
        "movabsq $0x2000000000, %rcx\n"
        "leaq (%rdx,%r9), %rax\n"
        "subq %rcx, %rax\n")
    FUNCTION("rx_plan_flags",
        PLACE("rx_plan_flag")
        "movabsq $0x2000000000, %rax\n"
        "andq %rdi, %rax\n"
        PLACE("rx_plan_short")
        "movl $0x20000000, %ecx\n")
    FUNCTION("rx_plan_overlap",
        "movabsq $0xb848000000000000, %rax\n"
        "movabsq $0, %rcx\n")
    ".section .note.GNU-stack,\"\",@progbits\n"
    ".text\n"
);
