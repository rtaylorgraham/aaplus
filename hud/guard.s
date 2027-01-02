@ guard.s - the DLL's entry stub, the way into a guarded call, and the way back from a fault (see helper.c).
    .syntax unified
    .text

@ The DLL's entry point. We are never loaded the ordinary way - the loader manually maps us and the
@ vtable-redirect trampoline calls kick() - so this never actually runs. It exists for two reasons: the
@ unit's loader and the SDK checks want an ARM entry (this is ARM, so its address is even), and the loader
@ finds kick() through it - its literal word at hud_arm_entry+0x14 is kick's address (with the Thumb bit),
@ which the manual mapper reads out of our image after it has applied base relocations. Were it ever called,
@ it would simply start the worker through kick and return.
    .globl hud_arm_entry
    .p2align 2
hud_arm_entry:
    .word 0xE92D4010        @ +0x00  push {r4, lr}
    .word 0xE59FC008        @ +0x04  ldr  r12, [pc, #8]   -> the literal at +0x14
    .word 0xE38CC001        @ +0x08  orr  r12, r12, #1    (Thumb)
    .word 0xE12FFF3C        @ +0x0c  blx  r12
    .word 0xE8BD8010        @ +0x10  pop  {r4, pc}
    .word kick              @ +0x14  kick's address (Thumb); the manual mapper reads this word to find kick

@ int guarded(u32 *slot, void (*fn)(void *), void *arg): 0, or 1 if there was a fault in it. on_fault goes on at guarded_back, with
@ sp = *slot, r4 = slot and r0 = 1
    .thumb
    .globl guarded
    .p2align 2
    .thumb_func
guarded:
    push  {r4-r11, lr}
    sub   sp, sp, #4
    vpush {d8-d15}
    mov   r4, r0
    mov   r3, sp
    str   r3, [r4]
    mov   r0, r2
    blx   r1
    movs  r0, #0
    .globl guarded_back
    .thumb_func
guarded_back:
    movs  r1, #0
    str   r1, [r4]
    vpop  {d8-d15}
    add   sp, sp, #4
    pop   {r4-r11, pc}
