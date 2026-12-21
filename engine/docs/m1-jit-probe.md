# M1 evidence: executable mappings and Thumb2 on the Classic

The first JIT assumption is not a guess any more. On the user's Classic
(`QNX BLACKBERRY-C1A2 8.0.0 ... armle`, MSM8960, CPU flags include `thumb`, `neon`,
`vfpv3`), a cross-compiled test did the following:

1. `mmap(NULL, page, PROT_READ|PROT_WRITE|PROT_EXEC, MAP_PRIVATE|MAP_ANON, -1, 0)` succeeded.
2. Wrote ARM instructions (`mov r0,#42; bx lr`), called `msync(MS_INVALIDATE_ICACHE)`,
   and called the code: result **42**.
3. `mprotect(PROT_READ|PROT_EXEC)` and called it again: result **42**.
4. Wrote Thumb instructions (`movs r0,#42; bx lr`), called through a pointer with bit 0 set:
   result **42**.

Output on the phone:

```
rwx=29e000 result=42
rx=29e000 result=42
thumb=206000 result=42
exit=0
```

A normal C++20 binary using `std::thread`, `std::string` and static libc++ also runs from
`/root/bb10-test` after `pathtrust`:

```
bb10-hello-thread pid=68255859 ptr=4
```

What this proves:

- anonymous W+X mappings are allowed; `pathtrust` does not block JIT memory;
- `msync(MS_INVALIDATE_ICACHE)` is the right QNX cache flush for generated code, which is
  exactly the path added by `patches/0002-qnx-arm-cacheflush.patch`;
- Thumb2 generated code executes, so the modern `ARMv7Assembler` path is usable;
- the cross toolchain, phone push and `pathtrust` route work end to end.

Remaining M1 question: does JavaScriptCore itself build and run with JIT/DFG enabled.
The ICU + JSC build is the next step.
