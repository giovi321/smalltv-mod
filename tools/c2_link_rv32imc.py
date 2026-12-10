# tools/c2_link_rv32imc.py
# pre: script of [env:smalltv_c2]. -m flags in build_flags reach the C and C++
# compiler only. Two other steps need them too:
#  - the link: without them libstdc++, libc and libgcc come from the default
#    (RV32GC) multilib and bring atomic instructions into the image.
#  - the assembler (ASFLAGS; SCons starts ASPPFLAGS, the command for .S files,
#    with "$ASFLAGS"): an assembler object without them says "A extension" in
#    its Tag_RISCV_arch, and the linker merges that into the ELF. Even an empty
#    one does it (libsodium's x86 salsa20_xmm6-asm.S).
# It is a pre: script because PlatformIO copies the environment for every
# library while the platform script runs, before any post: script, so a flag
# added later would reach the link but not the library's assembler step.
Import("env")  # noqa: F821

C2_ISA_FLAGS = ["-march=rv32imc_zicsr_zifencei", "-mabi=ilp32"]
env.Append(LINKFLAGS=C2_ISA_FLAGS, ASFLAGS=C2_ISA_FLAGS)  # noqa: F821
