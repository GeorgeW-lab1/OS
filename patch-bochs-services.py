#!/usr/bin/env python3
"""Make subordinate HLT return to the kernel instead of spinning inside Bochs."""
import pathlib,sys
p=pathlib.Path(sys.argv[1])/"cpu"/"proc_ctrl.cc"
s=p.read_text()
mark="RTOS_SUBORDINATE_HLT"
if mark not in s:
    needle="  // artificial trap bit, why use another variable."
    if needle not in s: raise SystemExit("Bochs HLT source has changed")
    # The RTOS ELF environment has no emulated interrupt controller. HLT is
    # a terminal task status, not a promise of a later hardware interrupt.
    s=s.replace(needle,'''  // RTOS_SUBORDINATE_HLT: guest HLT parks the task, never the host.
  extern void rtos_bochs_subordinate_halt();
  rtos_bochs_subordinate_halt();
  BX_CPU_THIS_PTR kill_bochs_request = 1;
  BX_CPU_THIS_PTR async_event = 1;
  return;

'''+needle,1)
    p.write_text(s)
# Also defensively escape the original HALT wait if an artificial halt
# flag originated in exception/reset code instead of HLT directly.
p=pathlib.Path(sys.argv[1])/"cpu"/"cpu.cc"
s=p.read_text()
if mark not in s:
    needle="  if (BX_CPU_THIS_PTR debug_trap & 0x80000000) {"
    if needle not in s: raise SystemExit("Bochs async event source has changed")
    s=s.replace(needle,needle+'''
    // RTOS_SUBORDINATE_HLT: no host spin waiting for an absent virtual PIC.
    extern void rtos_bochs_subordinate_halt();
    rtos_bochs_subordinate_halt();
    BX_CPU_THIS_PTR debug_trap &= ~0x80000000;
    return 1;
''',1)
    p.write_text(s)

# The original Bochs 2.0 max-instruction check is gated on SMP. This kernel
# deliberately runs one emulated CPU, so enforce it there too, independent
# of the timer transport. REP instructions also consume one unit per iteration.
s=p.read_text()
if "RTOS_SUBORDINATE_BUDGET" not in s:
    needle="#if (BX_SMP_PROCESSORS>1 && BX_DEBUGGER==0)"
    if s.count(needle)!=1: raise SystemExit("Bochs instruction budget source has changed")
    s=s.replace(needle,"#if BX_DEBUGGER==0 // RTOS_SUBORDINATE_BUDGET",1)
    needle="      BX_INSTR_REPEAT_ITERATION(CPU_ID);\n      BX_TICK1_IF_SINGLE_PROCESSOR();\n\n#if BX_DEBUGGER == 0"
    if needle not in s: raise SystemExit("Bochs REP path has changed")
    s=s.replace(needle,needle+"""
      // RTOS_SUBORDINATE_BUDGET: restart the partially completed REP at
      // the unchanged EIP; ECX/ESI/EDI already describe remaining work.
      if (max_instr_count > 0 && --max_instr_count == 0) {
        invalidate_prefetch_q();
        return;
      }
""",1)
    p.write_text(s)
