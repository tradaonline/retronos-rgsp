@ The GBA program of tools/gpsp-check.c, at 0x080000C0 after the header (the
@ cartridge's first word branches here). The words in that file are this,
@ assembled: llvm-mc --triple=armv4t -filetype=obj, then the .text.
.syntax unified
.arm
.text
start:
    mov   r0, #0x03000000       @ IWRAM's first word: the VBlank count
    mov   r1, #0
    str   r1, [r0]
    mov   r4, #0x02000000       @ EWRAM
    mov   r5, #0x0E000000       @ the cartridge's SRAM
    ldrb  r6, [r5]              @ its first byte, as the frontend loaded it,
    strb  r6, [r4]              @ to EWRAM's first
    mov   r6, #0x5A
    strb  r6, [r5, #1]          @ a save: 0x5A in SRAM's second byte
    ldr   r2, =0x04000004       @ DISPSTAT
loop:
1:  ldrh  r3, [r2]              @ out of VBlank
    tst   r3, #1
    bne   1b
2:  ldrh  r3, [r2]              @ into VBlank
    tst   r3, #1
    beq   2b
    ldr   r1, [r0]
    add   r1, r1, #1
    str   r1, [r0]
    b     loop
    .ltorg
