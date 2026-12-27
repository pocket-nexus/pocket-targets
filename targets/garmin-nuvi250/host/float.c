/* SPDX-License-Identifier: MIT */
/* Floating point for processors without it. PocketJS spends most of its time here. The firmware's routines take about 26 instructions
   where Rust's take 45 to 75, and comparing needs no floating point at all. The linker takes these before Rust's.
   A float comes and goes as its bits. */
#define SAME_AS(name, address) __asm__(".text\n.arm\n.global " #name "\n.type " #name ", %function\n" #name ": ldr pc, [pc, #-4]\n .word " #address "\n")
SAME_AS(__aeabi_fadd, 0x10239174);
SAME_AS(__aeabi_fmul, 0x1023999c);
SAME_AS(__aeabi_i2f, 0x10239824);
__asm__(".global __aeabi_fsub\n.type __aeabi_fsub, %function\n__aeabi_fsub: eor r1, r1, #0x80000000\n ldr pc, [pc, #-4]\n .word 0x10239174\n");

#define NAN(a) ((unsigned)(a) << 1 > 0xff000000u)
#define ORDER(a) ((a) < 0 ? (int)(0x80000000u - (unsigned)(a)) : (a))   /* integers in the order of the floats, -0 = 0 */
#define COMPARE(name, op) int name(int a, int b) { return !NAN(a) && !NAN(b) && ORDER(a) op ORDER(b); }
COMPARE(__aeabi_fcmpeq, ==)
COMPARE(__aeabi_fcmplt, <)
COMPARE(__aeabi_fcmple, <=)
COMPARE(__aeabi_fcmpgt, >)
COMPARE(__aeabi_fcmpge, >=)
int __aeabi_fcmpun(int a, int b) { return NAN(a) || NAN(b); }

int __aeabi_f2iz(int a) {
    int power = (a >> 23 & 255) - 150, bits = (a & 0x7fffff) | 0x800000;
    if (NAN(a) || power < -23)
        return 0;
    if (power > 7)
        return a < 0 ? (int)0x80000000 : 0x7fffffff;
    bits = power < 0 ? bits >> -power : bits << power;
    return a < 0 ? -bits : bits;
}
