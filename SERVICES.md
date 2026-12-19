# RTOS++ background service architecture

This revision centralizes live task ownership, scheduling and termination. It
preserves the i386 ELF / Bochs guest port ABI, kernel TCC output, web HTTP/TLS
1.2 ABI, 500 KiB text editor, and the previous RTL8821CE development driver.

## Runtime architecture

- **Task table:** 32 total records (including retained terminal-state history);
  monotonic nonzero PIDs, oldest retired history recycled under pressure, bounded
  1,536-byte circular log per task, real dispatch counts, state and exit code.
  Protected network heartbeat and round-robin runnable-service dispatch. No
  recursive scheduler entry. The desktop polls input between quanta.
- **Bochs:** up to four ELF slots, each with its own existing CPU snapshot and
  mapped slab. The scheduler uses 40,000 guest-instruction quanta; the patched
  Bochs 2.0 CPU loop also enforces its count in single-CPU mode and budgets REP
  iterations. Guest I/O and graphics presentation can return sooner.
- **Compiler:** up to four queued compiler jobs; independent private 192 KiB
  stack and x87 context, cooperative safe checkpoints at the TCC allocator,
  logging and TinyVM token boundaries. TCC uses the same ELF ABI; `ccrun` creates
  a separate background ELF PID after successful compilation. The TinyVM
  compiler produces relocatable TVM4 objects and RUN/EXEC jobs are scheduled.
- **Network:** queue up to four guest HTTP/HTTPS requests using private response
  buffers (max 1 MiB each). A guest's OUT instruction yields; the guest is
  parked until its response is posted. One 192 KiB worker stack owns TCP/TLS at
  a time; cooperative checkpoints at network polling and waits. Socket/mailbox
  semantics for the guest stay synchronous. Every result is checked against
  the originating PID and guest range; killed/reused slots cannot receive a
  stale response. Network configuration commands report busy while the worker
  owns the stack.
- **Subordinate termination:** a normal guest port 0xE8 exit releases its mapping
  before freeing the slab. Direct guest HLT becomes **Halted** (code -254)
  rather than entering the emulator's original single-CPU wait. Explicit Bochs
  or TCC fatal/abort calls inside a guarded service unwind to the owning call.
  Shared backend corruption is handled by quarantining the backend until
  reboot; potentially mapped slabs are retained instead of freeing live memory.
  Ordinary guest faults are handled through the pre-existing guest exit ABI.
- **Window independence:** closing an ELF console detaches it rather than killing
  it. The task retains its PID, log and guest memory. Explicit End task / kill
  terminates it. An available terminal can attach to a detached guest.

## Terminal commands

| Command | Action |
| --- | --- |
| `taskmgr`, `top`, `launch taskmgr` | Real graphical task manager |
| `tasks`, `ps` | List PIDs, backend, state and name |
| `tasklog PID` | Recent output and status |
| `bg ELF [args]`, `service ELF [args]` | Start detached ELF |
| `attach PID` | Connect an available terminal to a detached Bochs ELF |
| `pause PID`, `resume PID`, `kill PID` | Manage tasks |
| `cc source.c [output]`, `ccbg source.c [output]`, `tcc ...` | Queue in-kernel C compile |
| `ccrun source.c [output]` | Queue and launch resulting ELF |
| `compile source.cpp` | Queue TinyVM compiler (produces basename.obj) |
| `run filename.obj` | Start a TVM4 bytecode task |
| `exec int main(){ return 0; }` | Start an inline TinyVM job |
| `taskinput PID text` | Submit a line to a waiting TinyVM job |

Old TVM1–3 objects must be recompiled because old string literals contained
unusable absolute compiler-buffer addresses. TVM4 uses bounded offsets.
Unimplemented TinyVM built-ins fail rather than silently using arbitrary
host memory; this is not a complete C++ runtime.

## Build and smoke test

Use the original README prerequisites on a Linux x86 build host. Start from a
clean build so the bundled Bochs source is patched by the Makefile:
`make clean && make -j4`. Run the existing QEMU command in README. An outer
Bochs VM can also boot the resulting i386 image if it supports the project's
hardware requirements (framebuffer and AHCI); the embedded Bochs CPU emulator
is separate from outer-machine virtualization. For HTTPS use a supported NIC,
working entropy source, clock, and CA verification. The previous RTL8821CE
radio board initialization is still incomplete.

Host tests: `sh tests/run_services.sh`.
For the boot integration smoke test, use the existing disk image and compile
the three fixtures with the host compiler:

```sh
make cc SRC=tests/service_spin.c OUT=svcspin
make cc SRC=tests/service_halt.c OUT=svchalt
make cc SRC=tests/service_exit.c OUT=svcexit
```

In the OS terminal:
1. `bg svcspin`, `bg svchalt`, `bg svcexit` and `taskmgr`. The spinning
   guest remains Ready and acquires slices; the second becomes Halted, the
   third Exited. Desktop input and peer jobs should stay responsive.
2. Pause and resume the spinning PID, then kill it; test reuse with another
   `bg svcexit`. Close an attached terminal and verify its guest remains live.
3. `ccrun hello.c hello_test` (source must exist on FAT32); inspect the compiler
   log and resulting ELF PID.
4. Open web, fetch a reachable HTTPS URL, and verify another guest continues
   while the request is Waiting. Kill the browser from another terminal
   while waiting; verify a replacement PID never receives its old response.

## Verification and limits

Host scheduler tests passed; the kernel, TCC bridge, Bochs glue,
infrastructure, patched Bochs CPU HLT and scheduler code compiled into
i386 objects using temporary header/configuration shims. The real i386 fiber
test linked but could not execute on the test host (Exec format error;
qemu-i386 absent). Applying the upstream patch twice passed. No freshly
booted ISO, physical RTL8821CE transfer, end-to-end TLS in the new worker, or
outer Bochs VM was verified in this environment.

This is **cooperative service scheduling** plus bounded emulated instruction
slices, not a preemptive SMP kernel. Running compiler/network stacks are
non-cancellable at arbitrary points; they are locked until completion. Queued
jobs, TinyVM jobs and Bochs guests can be cancelled. Synchronous kernel FAT32,
GUI and diagnostic operations may still take time, and a compiler computation
between safe checkpoints can exceed the intended slice. The network stack is
single-owner, not parallel sockets. Guest HLT deliberately means termination
because the guest ABI lacks an emulated interrupt wakeup path. An actual host
CPU exception, memory corruption, hardware failure or unguarded kernel halt
is not recoverable via this mechanism. No new security/privilege isolation
guarantee is made; only run trusted guests and sources.

## Canonical process-number correction

The kernel's shared formatter handles full unsigned 32-bit decimal values
(`%u`), signed values, strings, hexadecimal and basic width/zero padding.
Previously the unsupported `%u` printed a literal u and failed to consume
the argument, corrupting subsequent fields. Both console printf and bounded
snprintf now share the same implementation.

Every scheduled task uses the actual kernel-issued PID. Task Manager, terminal
titles, taskbar, tasks/ps/pself/psvm, compiler and I/O job notifications, and
exit logs display that ID. Internal Bochs and TinyVM array indexes are not
process IDs. `killelf PID`, `killrun PID` and `killexec PID` now accept PIDs
(not slots) and reject wrong task kinds or retired IDs. A terminal attachment
checks both its stored PID and slot before routing input or graphics. A
terminal without a guest is a window, not a separate scheduled process.
PID zero is reserved; 32-bit exhaustion fails closed until reboot.

The guest ABI also provides `kgetpid()` (32-bit read from port 0xD5);
`tests/service_pid.c` prints this value. Build it using
`make cc SRC=tests/service_pid.c OUT=svcpid` and run `bg svcpid`; the output,
exit banner and Task Manager must show the same PID. An unscheduled diagnostic
has no PID and returns zero. Old guests remain compatible.

The automated formatter tests cover literal-u regression, multiple variadic
arguments, maximum uint32 and minimum int values, width, truncation, slot
reuse, history and PID exhaustion. Run `sh tests/run_services.sh`.
The updated kernel was compiled as an i386 freestanding object; runtime GUI
and guest ABI behavior still requires a boot test.
