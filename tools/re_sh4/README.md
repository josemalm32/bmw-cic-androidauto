# SH4 RE helpers (capstone)

Small read-only helpers used for `docs/research/hud-nav-research.md`.
Require `pip install capstone` (5.x has `CS_ARCH_SH`). They only read the ELF; nothing is executed.

- `elfx.py` — minimal ELF32 program-header loader (VA <-> file offset, `u32`, `string`).
- `cs.py <elf> <start> <end>` — disassemble SH4A LE with PC-relative literal resolution;
  `cs.py <elf> refs <value>` — find 32-bit words equal to `value`.
- `fkt.py <elf> <start> <end>` — list `CHBLogFuncMethod` ctors (FktID stored at +24, OpType mask at +28).
