// A static, non-privileged ARM64 ELF launched by upstream msh.
.global _start
_start:
    mov x0, #1
    adr x1, msg
    mov x2, #12
    mov x8, #64
    svc #0
    cmp x0, #12
    mov x0, #42
    csel x0, x0, xzr, eq
    mov x8, #93
    svc #0
msg:
    .ascii "msh: elf ok\n"
