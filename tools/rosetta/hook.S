// The start of the hook. emit_word jumps here and then only appends an instruction, see hook.c.
    b       hook
append:
    .globl  append
    stp     x20, x19, [sp, #-32]!                   // the instruction that the jump replaced
    b       emit_word + 4
