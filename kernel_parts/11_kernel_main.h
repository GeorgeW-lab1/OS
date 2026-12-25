#pragma once
// 11_kernel_main.h
// Hardware bring-up, the framebuffer probe, and kernel_main() --
// the kernel's actual entry point.
// Extracted from kernel.cpp (original lines 9360-10540) as part of
// splitting the monolithic kernel into per-component files. Order matters:
// this file relies on declarations from the kernel_parts files included
// before it in kernel.cpp, and is itself included there in sequence --
// it is NOT a standalone/independently-compilable translation unit.


// =============================================================================
// KERNEL MAIN - ATOMIC FRAME RENDERING
// =============================================================================



#include "../services/fault_boundary.h"
#include "../services/fiber.h"

// Explicitly invoked maintenance diagnostic (only with no live guests).
struct BochsDiagnostic {const TestSink* sink;TestResult* result;const unsigned char* bytes;unsigned size;int ticks;};
static bool guarded_bochs_diagnostic(const TestSink* sink,TestResult* result,const unsigned char* data,unsigned size,int ticks){
    BochsDiagnostic d={sink,result,data,size,ticks};
    int status=guarded_service_call([](void* opaque)->int{
        auto& d=*(BochsDiagnostic*)opaque;
        if(d.bytes)test_module_run_elf(d.sink,d.result,d.bytes,d.size,d.ticks);
        else test_module_run(d.sink,d.result);
        bochs_reset_all_slots();return 0;
    },&d);
    if(status<0)g_bochs_quarantined=true;
    return status==0;
}
struct BochsCPURegs {
    uint32_t eax, ebx, ecx, edx, esi, edi, esp, ebp;
};

// Forward decls for I/O callback adapters defined just below.
static int  elf_io_read (int slot);
static void elf_io_write(int slot, char c);
static void elf_io_exit (int slot, int code);

// Replace init_elf_system() call in kernel_main with:
void init_elf_system() {
    for (auto& p : elf_processes) {
        p.active          = false;
        p.cpu_initialized = false;
        p.in_head  = p.in_tail  = 0;
        p.out_head = p.out_tail = 0;
    }
    // Register IO callbacks for every slot. These are what make
    // port-0xE9 writes from the guest reach the terminal: the chain is
    //   guest: out 0xE9, al
    //   -> bx_devices_c::outp (bochs_infra.cpp)
    //   -> bochs_guest_putc   (bochs_glue.cpp)
    //   -> write_cb = elf_io_write
    //   -> push_output(slot, c)
    //   -> tick_elf_processes drains it to terminal->console_print
    for (int s = 0; s < MAX_ELF_PROCESSES; ++s) {
        bochs_register_io_callbacks(s, elf_io_read, elf_io_write, elf_io_exit);
    }
    // NOTE: bochs_cpu_init() is NOT called here.
    //
    // We tried calling bochs_cpu_prewarm() (a guarded BX_CPU::initialize)
    // here to surface init-time bugs early, but it triggered the VMware
    // BAR1-unmap path documented at the top of vmware_svga_init(), causing
    // VMware to die with "execute an invalid part of memory". The early
    // call was unnecessary anyway: the host IDT installed in boot.S means
    // a host fault inside BX_CPU::initialize() during lazy init now
    // produces a visible "!XX" breadcrumb at VGA row 1 instead of a
    // silent triple fault.
    //
    // Init runs lazily on the first ELF launch via x86_tick. The
    // bochs_cpu_init() guard added in bochs_glue.cpp ensures
    // BX_CPU::initialize() runs at most once per boot regardless of how
    // many times the kernel calls bochs_cpu_init().
}
// I/O callback adapters
static int  elf_io_read (int slot) { return pop_input(slot); }
static void elf_io_write(int slot, char c) { push_output(slot, c); }
// Print everything a guest has written so far (its output ring) to its terminal.
// Remembers the last character so the exit banner can avoid a stray blank line.
static char g_slot_last_out[MAX_ELF_PROCESSES];
static void drain_slot_output(int i) {
    ElfProcess& proc = elf_processes[i];
    while (!out_empty(i)) {
        char tmp[256];
        int n = 0;
        while (!out_empty(i) && n < 255) tmp[n++] = pop_output(i);
        tmp[n] = 0;
        if (n) {g_slot_last_out[i] = tmp[n - 1];g_tasks.append(proc.pid,tmp,n);}
        if (proc.terminal && n) {
            proc.terminal->console_print(tmp);
            g_evt_dirty = true;   // guest produced output: repaint
        }
    }
}

static void elf_io_exit(int slot,int code) {
    if(slot<0||slot>=MAX_ELF_PROCESSES)return;
    ElfProcess& p=elf_processes[slot];
    p.exit_code=code;
    p.end_state=code==-254?TASK_HALTED:(code<0?TASK_FAILED:TASK_EXITED);
    p.completed=true; // cleanup only after the emulator has returned.
}
static void dbg(const char* s) { /* write to VGA or terminal */ }
// Minimal ELF execution path for Bochs-backed processes.
// Assumes your existing kernel includes/types/helpers are already present.


static inline unsigned int align_down(unsigned int v, unsigned int a) {
    return v & ~(a - 1);
}

static inline unsigned int align_up(unsigned int v, unsigned int a) {
    return (v + a - 1) & ~(a - 1);
}

extern "C" volatile unsigned char bx_panic_breadcrumbs[64];
// ── Diagnostic breadcrumb at VGA row 2 ────────────────────────────────────
// Each x86_tick lazy-init step writes a tag char to row 2 columns 0..N.
// Tags are:
//   col 0: 'L'  — entered lazy init
//   col 1: 'M'  — set_process_memory returned
//   col 2: 'I'  — bochs_cpu_init returned
//   col 3: 'S'  — set_esp returned
//   col 4: 'E'  — set_eip returned
//   col 5: 'B'  — set_brk returned
//   col 6: 'T'  — about to call bochs_cpu_tick
//   col 7: 't'  — bochs_cpu_tick returned
// If lazy init wedges, the last tag visible tells you which call did it.
//
// We write to BOTH the VGA text-mode plane (forensic for pmemsave) AND
// directly to the live framebuffer (visible to the user even if the
// kernel never reaches swap_buffers again). Direct framebuffer writes
// bypass the back buffer and use fb_info.ptr; that means they survive
// a hang inside x86_tick that prevents the next paint cycle.
static inline void x86_breadcrumb(int col, char c) {
    if (col < 0 || col >= 80) return;

    // 1. VGA text-mode plane (forensic).
    {
        volatile unsigned short* p =
            (volatile unsigned short*)(0xB8000 + 2 * 80 + 2 * col);
        *p = (unsigned short)(0x0E00u | (unsigned char)c);
    }

    // 2. Live framebuffer (visible). 8x8 yellow glyph at row 2 of overlay.
    // PERF: cols 6/7 ('T'/'t') fire around EVERY guest tick; two 64-pixel
    // writes to a (possibly uncached) framebuffer per tick add up. They still
    // go to the VGA plane above, and draw_vga_overlay() paints that onto the
    // screen each frame, so a hang inside bochs_cpu_tick is still visible.
    if (col >= 6) return;
    if (!fb_info.ptr) return;
    if ((unsigned char)c > 127) return;
    const uint8_t* glyph = font + (int)c * 8;
    int x0 = col * 8;
    int y0 = 16;          // row 2 of overlay (rows 0,1,2 each 8px tall)
    if (x0 + 8 > (int)fb_info.width)  return;
    if (y0 + 8 > (int)fb_info.height) return;

    uint32_t color = 0xFFFF55u;   // bright yellow
    uint32_t bg    = 0x000000u;
    for (int yy = 0; yy < 8; ++yy) {
        uint32_t* row = &fb_info.ptr[(y0 + yy) * (fb_info.pitch / 4) + x0];
        uint8_t bits = glyph[yy];
        for (int xx = 0; xx < 8; ++xx) {
            row[xx] = (bits & (0x80 >> xx)) ? color : bg;
        }
    }
}

static bool x86_tick(int slot, int steps) {
    ElfProcess& proc = elf_processes[slot];
    // Tick a process that is alive: active and NOT yet completed.
    // The previous form (`!proc.active || !proc.completed`) was inverted —
    // it returned for every live process, so the guest never advanced and
    // its port-0xE9 output never reached the terminal display.
    if (!proc.active || proc.completed) return false;

    if (!proc.cpu_initialized) {
        if (!proc.memory_base || proc.memory_size == 0) {
            proc.completed = true;proc.end_state=TASK_FAILED;proc.exit_code=-10;
            return false;
        }
        // Correct init order:
        //   1. bochs_cpu_init()          -- global Bochs one-time init (idempotent)
        //   2. bochs_activate_slot()     -- select which slot g_active_slot points at
        //   3. bochs_set_process_memory  -- resets CPU to clean state, injects GDT/IDT/
        //                                   stub tables, then restores to protected mode
        //   4. set_esp / set_eip         -- point the protected-mode CPU at guest entry
        //
        // The previous order was: activate → set_memory → cpu_init.
        // bochs_set_process_memory does BX_CPU::reset() + slot_restore_cpu() to
        // arrive at protected mode. bochs_cpu_init() called *after* does another
        // BX_CPU::reset() — wiping that protected mode state back to real mode.
        // The guest then runs (or tries to) in real mode at a 32-bit EIP, which
        // either executes garbage or hangs inside cpu_loop with no visible output.
        x86_breadcrumb(0, 'L');
        bochs_cpu_init();
        x86_breadcrumb(1, 'I');
        bochs_activate_slot(slot);
        bochs_set_process_memory(proc.memory_base, proc.memory_size,
                                 proc.vaddr_base);
        x86_breadcrumb(2, 'M');
        bochs_cpu_set_esp(proc.esp);
        x86_breadcrumb(3, 'S');
        bochs_cpu_set_eip(proc.entry_point);
        x86_breadcrumb(4, 'E');
        bochs_set_brk(slot, proc.vaddr_base + proc.memory_size - ELFHEAPSIZE);
        x86_breadcrumb(5, 'B');
        proc.cpu_initialized = true;
    } else {
        bochs_activate_slot(slot);
    }

    x86_breadcrumb(6, 'T');

    // Diagnostic: snapshot EIP BEFORE tick so we can detect an unexpected
    // jump back to entry after the tick. (Don't enable unconditionally —
    // gated on the very-recent-restart condition below so normal output
    // isn't polluted.)
    // EIP after each quantum is validated below.

if(bochs_cpu_tick(steps)<0){proc.completed=true;proc.end_state=TASK_FAILED;proc.exit_code=-11;return false;}
x86_breadcrumb(7, 't');

bool just_started_waiting =
    bochs_process_wants_input(slot) && in_empty(slot);

if (proc.completed) return false;
if (just_started_waiting) {
    proc.waiting_for_input = true;
    // The guest yielded mid-`IN` on port 0xE7. EIP isn't reliably
    // retired across that abort, so don't trust it this tick —
    // skip the exit/EIP-range checks below entirely and pick back
    // up cleanly next tick once real input has been pushed.
    return true;
}

// ─── FIX: detect clean guest-exit signal ──────────────────────────────
if (!proc.active || proc.completed) return false;

unsigned int eip = bochs_cpu_get_eip();
if (eip == 0 || eip < proc.vaddr_base || eip >= proc.vaddr_base + proc.memory_size) {
    proc.completed = true;proc.end_state=TASK_FAILED;proc.exit_code=-12;
    return false;
}

return true;
}
// Each dispatch owns exactly one Bochs slot. The central task table is
// responsible for selecting and reaping it, even if no window exists.
static bool elf_task_ready(void* ctx) {
    int slot=(int)(uintptr_t)ctx;ElfProcess& p=elf_processes[slot];
    return g_bochs_quarantined||p.completed||(!p.io_pending&&(!p.waiting_for_input||!in_empty(slot)));
}
struct ElfQuantum {int slot,steps;};
static int run_elf_quantum(void* opaque) {
    ElfQuantum* q=(ElfQuantum*)opaque;
    return x86_tick(q->slot,q->steps)?1:0;
}
static TaskResult elf_task_step(void* ctx,unsigned budget) {
    int slot=(int)(uintptr_t)ctx;ElfProcess& p=elf_processes[slot];
    if(g_bochs_quarantined)return {TASK_FAILED,-210};
    drain_slot_output(slot);
    if(p.completed)return {p.end_state,p.exit_code};
    if(p.io_pending||(p.waiting_for_input&&in_empty(slot)))return {TASK_WAITING,0};
    p.waiting_for_input=false;
    ElfQuantum q={slot,(int)(budget?budget:1)};
    int r=guarded_service_call(run_elf_quantum,&q);
    if(r<0) {
        g_bochs_quarantined=true;
        const char* msg="[Bochs fatal: backend quarantined until reboot]\n";
        g_tasks.append(p.pid,msg,strlen(msg));
        if(p.terminal)p.terminal->console_print(msg);
        return {TASK_FAILED,r};
    }
    drain_slot_output(slot);
    if(!r||p.completed)return {p.end_state,p.exit_code};
    return {(p.io_pending||p.waiting_for_input)?TASK_WAITING:TASK_READY,0};
}
static void elf_task_cleanup(void* ctx,TaskState state,int code) {
    int slot=(int)(uintptr_t)ctx;ElfProcess& p=elf_processes[slot];
    drain_slot_output(slot);
    char text[96];snprintf(text,sizeof text,"\n[PID %u %s, code=%d]\n",p.pid,task_state_name(state),code);
    g_tasks.append(p.pid,text,strlen(text));
    if(p.terminal) {
        p.terminal->console_print(text);
        if(p.terminal->get_elf_slot()==slot)p.terminal->capture_elf(-1);
    }
    // A fatal internal emulator error may leave DMA/memory handler state
    // inconsistent. Quarantine, retain bounded existing slabs, and never
    // touch the failed backend again rather than free a live mapping.
    if(!g_bochs_quarantined) {
        int release_result=guarded_service_call([](void* p)->int{bochs_release_slot((int)(uintptr_t)p);return 0;},(void*)(uintptr_t)slot);
        if(release_result<0)g_bochs_quarantined=true;
        if(!g_bochs_quarantined){
        if(p.memory_base)elf_free_bytes(p.memory_base);
        if(p.stack)elf_free_bytes(p.stack);
        p.memory_base=nullptr;p.stack=nullptr;p.memory_size=0;
        }
    }
    p.active=false;p.completed=true;p.cpu_initialized=false;p.waiting_for_input=false;p.io_pending=false;
    p.terminal=nullptr;p.pid=0;p.exit_code=code;p.end_state=state;
    p.in_head=p.in_tail=p.out_head=p.out_tail=0;
    memset(p.inbuf,0,sizeof p.inbuf);memset(p.outbuf,0,sizeof p.outbuf);
    g_slot_last_out[slot]=0;++g_task_ui_serial;g_evt_dirty=true;
}
static uint32_t register_elf_task(int slot,const char* name,bool bg) {
    if(g_bochs_quarantined)return 0;
    ElfProcess& p=elf_processes[slot];p.detached=bg;
    p.pid=g_tasks.create(TASK_BOCHS,slot,name,bg,false,(void*)(uintptr_t)slot,
                         elf_task_step,elf_task_ready,elf_task_cleanup);
    if(p.pid)++g_task_ui_serial;
    return p.pid;
}
static void task_detach_terminal(TerminalWindow* t) {
    for(int i=0;i<MAX_ELF_PROCESSES;i++){
        ElfProcess& p=elf_processes[i];
        if(p.active&&p.terminal==t){
            p.terminal=nullptr;p.detached=true;
            if(TaskRecord* r=g_tasks.find(p.pid))r->background=true;
        }
    }
    t->capture_elf(-1);++g_task_ui_serial;
}
static bool task_attach(TerminalWindow* t,uint32_t pid) {
    TaskRecord* r=g_tasks.find(pid);
    if(!r||r->kind!=TASK_BOCHS||task_terminal(r->state)||r->slot<0||r->slot>=MAX_ELF_PROCESSES||t->get_elf_slot()>=0)return false;
    ElfProcess& p=elf_processes[r->slot];
    if(!p.active||p.pid!=pid||p.terminal)return false;
    p.terminal=t;t->capture_elf(r->slot);p.detached=false;r->background=false;
    ++g_task_ui_serial;return true;
}
extern "C" unsigned rtos_current_guest_pid() {
    TaskRecord* r=g_tasks.find(g_tasks.current_pid);
    if(!r||r->kind!=TASK_BOCHS||r->state!=TASK_RUNNING||r->slot<0||r->slot>=MAX_ELF_PROCESSES)return 0;
    const auto& p=elf_processes[r->slot];
    return p.active&&p.pid==r->pid?r->pid:0;
}
void tick_elf_processes(int steps) {g_tasks.run_one((unsigned)steps);}
// Network requests own their input and response independently of the guest slab.
// The kernel TCP/TLS stack is single-owner; no simultaneous shell TCP calls.
struct ServiceNetMailbox {char host[64],path[192];uint32_t port,buf_addr,buf_len;int status;uint32_t flags;};
static_assert(sizeof(ServiceNetMailbox)==276,"guest network ABI");
struct NetJob {
    bool used=false,started=false;int slot=-1,cmd=0;uint32_t pid=0,guest=0,mbox=0,addr=0,cap=0,port=0,got=0,flags=0;
    char host[64],path[192];uint8_t* response=nullptr;
};
static NetJob g_net_jobs[MAX_ELF_PROCESSES];
static NetJob* g_net_active=nullptr;
static ServiceFiber g_net_fiber;
static void* guest_range(ElfProcess& p,uint32_t addr,uint32_t len) {
    if(!p.memory_base||addr<p.vaddr_base)return nullptr;
    uint32_t off=addr-p.vaddr_base;
    return off<=p.memory_size&&len<=p.memory_size-off?p.memory_base+off:nullptr;
}
static void net_job_deliver(NetJob& j,int result) {
    ElfProcess& p=elf_processes[j.slot];
    if(!p.active||p.pid!=j.guest||!p.io_pending)return;
    if(!g_bochs_quarantined){
        auto* m=(ServiceNetMailbox*)guest_range(p,j.mbox,sizeof(ServiceNetMailbox));
        void* dst=guest_range(p,j.addr,j.cap);
        if(m&&dst){
            uint32_t got=(j.got<=j.cap&&result>-200)?j.got:0;
            if(got)memcpy(dst,j.response,got);
            m->status=result<=-200?-4:result;m->buf_len=got;m->flags=j.flags;
        }
    }
    p.io_pending=false;
}
static int net_job_entry(void* ctx){
    auto& j=*(NetJob*)ctx;
    return j.cmd==2?net_guest_https_get(j.host,j.port,j.path,j.response,j.cap,&j.got,&j.flags):
                    net_guest_http_get(j.host,j.port,j.path,j.response,j.cap,&j.got,&j.flags);
}
static bool net_job_ready(void* ctx){return g_net_quarantined||!g_net_worker_active||g_net_active==ctx;}
static void net_job_cleanup(void* ctx,TaskState state,int code){
    auto& j=*(NetJob*)ctx;
    net_job_deliver(j,state==TASK_KILLED?-4:code);
    if(j.response)kernel_free(j.response);
    j.response=nullptr;j.used=false;
    if(g_net_active==&j){g_net_active=nullptr;g_net_worker_active=false;}
    ++g_task_ui_serial;g_evt_dirty=true;
}
static TaskResult net_job_step(void* ctx,unsigned){
    auto& j=*(NetJob*)ctx;ElfProcess& p=elf_processes[j.slot];
    if(g_net_quarantined)return {TASK_FAILED,-223};
    if(!j.started){
        if(!p.active||p.pid!=j.guest||g_bochs_quarantined)return {TASK_KILLED,-4};
        g_net_active=&j;g_net_worker_active=true;j.started=true;
        if(auto* r=g_tasks.find(j.pid))r->locked=true;
        service_fiber_init(g_net_fiber,net_job_entry,&j);
    }
    service_fiber_resume(g_net_fiber,net_deadline(2));
    if(!g_net_fiber.done)return {TASK_READY,0};
    int rc=g_net_fiber.result;
    if(rc<=-200)g_net_quarantined=true;
    return {rc?TASK_FAILED:TASK_EXITED,rc};
}
extern "C" int rtos_queue_guest_net(int slot,unsigned mbox,unsigned addr,unsigned cap,const char* host,const char* path,unsigned port,int cmd){
    if(slot<0||slot>=MAX_ELF_PROCESSES||cap<64||cap>1024*1024||g_net_quarantined||g_bochs_quarantined)return 0;
    ElfProcess& p=elf_processes[slot];if(!p.active||!p.pid||p.io_pending||!g_tasks.find(p.pid))return 0;
    if(!guest_range(p,mbox,sizeof(ServiceNetMailbox))||!guest_range(p,addr,cap))return 0;
    for(unsigned i=0;i<MAX_ELF_PROCESSES;i++)if(!g_net_jobs[i].used){
        auto& j=g_net_jobs[i];j={};j.response=(uint8_t*)kernel_alloc_nofail(cap);
        if(!j.response)return 0;
        j.used=true;j.slot=slot;j.guest=p.pid;j.mbox=mbox;j.addr=addr;j.cap=cap;j.port=port;j.cmd=cmd;
        strncpy(j.host,host,sizeof j.host-1);strncpy(j.path,path,sizeof j.path-1);
        j.pid=g_tasks.create(TASK_IO,i,cmd==2?"HTTPS request":"HTTP request",true,false,&j,net_job_step,net_job_ready,net_job_cleanup);
        if(!j.pid){kernel_free(j.response);j.response=nullptr;j.used=false;return 0;}
        p.io_pending=true;++g_task_ui_serial;return 1;
    }
    return 0;
}
// Settings checks and browser fetches share a single service fiber and own
// the NIC/TCP stack exclusively. No blocking network calls in GUI callbacks.
struct NetworkSettingsJob {bool started=false;int op=0;uint32_t pid=0;};
static NetworkSettingsJob g_settings_job;
static int settings_job_entry(void* ctx){
    return net_settings_execute(((NetworkSettingsJob*)ctx)->op);
}
static bool settings_job_ready(void* ctx){
    return g_net_quarantined||!g_net_worker_active||((NetworkSettingsJob*)ctx)->started;
}
static void settings_job_cleanup(void* ctx,TaskState state,int rc){
    auto& j=*(NetworkSettingsJob*)ctx;
    g_net_settings_rc=state==TASK_KILLED?KNET_ERR_NODATA:rc;
    g_net_settings_pending=false;
    g_net_settings_generation=g_net_config_generation;
    if(j.started)g_net_worker_active=false;
    j={};
    ++g_task_ui_serial;g_evt_dirty=true;
}
static TaskResult settings_job_step(void* ctx,unsigned){
    auto& j=*(NetworkSettingsJob*)ctx;
    if(g_net_quarantined)return {TASK_FAILED,-223};
    if(!j.started){
        j.started=true;g_net_worker_active=true;
        if(auto* r=g_tasks.find(j.pid))r->locked=true;
        service_fiber_init(g_net_fiber,settings_job_entry,&j);
    }
    service_fiber_resume(g_net_fiber,net_deadline(2));
    if(!g_net_fiber.done)return {TASK_READY,0};
    int rc=g_net_fiber.result;if(rc<=-200)g_net_quarantined=true;
    return {rc?TASK_FAILED:TASK_EXITED,rc};
}
bool rtos_queue_network_settings(int op){
    if((op!=NET_SETTINGS_RENEW&&op!=NET_SETTINGS_TEST)||g_net_quarantined||
       g_net_settings_pending||g_settings_job.pid)return false;
    g_settings_job={};g_settings_job.op=op;
    g_settings_job.pid=g_tasks.create(TASK_IO,MAX_ELF_PROCESSES,op==NET_SETTINGS_RENEW?"Network DHCP":"Google HTTPS check",
        true,false,&g_settings_job,settings_job_step,settings_job_ready,settings_job_cleanup);
    if(!g_settings_job.pid)return false;
    g_net_settings_op=op;g_net_settings_pending=true;g_net_settings_http_code=0;
    ++g_task_ui_serial;g_evt_dirty=true;return true;
}
struct CompileJob {bool used=false,started=false,run_after=false,tiny=false;uint32_t pid=0;char src[256],out[256],cwd[256];};
static CompileJob g_compile_jobs[4];
static CompileJob* g_compile_active=nullptr;
static bool compiler_jobs_pending(){for(auto& j:g_compile_jobs)if(j.used)return true;return false;}
static ServiceFiber g_compile_fiber;
static bool abs_path(char* out,const char* cwd,const char* name) {
    if(!name||!*name)return false;
    unsigned n=0;
    if(name[0]!='/'){for(const char* p=cwd;*p;p++){if(n>=254)return false;out[n++]=*p;}if(n&&out[n-1]!='/')out[n++]='/';}
    for(const char* p=name;*p;p++){if(n>=255)return false;out[n++]=*p;}
    out[n]=0;return true;
}
static int compile_entry(void* ptr) {
    CompileJob* j=(CompileJob*)ptr;
    return j->tiny?tinyvm_compile_to_obj(ahci_base,0,j->src,j->out):tcc_kernel_compile(j->src,j->out);
}
static bool compile_ready(void* ptr){return g_compiler_quarantined||!g_compile_active||g_compile_active==ptr;}
static void compile_cleanup(void* ptr,TaskState,int) {
    CompileJob* j=(CompileJob*)ptr;
    if(g_compile_active==j)g_compile_active=nullptr;
    j->used=false;++g_task_ui_serial;g_evt_dirty=true;
}
static TaskResult compile_step(void* ptr,unsigned) {
    CompileJob* j=(CompileJob*)ptr;
    if(g_compiler_quarantined)return {TASK_FAILED,-222};
    if(!j->started){
        g_compile_active=j;j->started=true;
        // A live call chain owns compiler global state. Finish naturally at
        // safe checkpoints; only queued (not started) jobs can be cancelled.
        if(TaskRecord* r=g_tasks.find(j->pid))r->locked=true;
        service_fiber_init(g_compile_fiber,compile_entry,j);
    }
    service_fiber_resume(g_compile_fiber,net_deadline(2));
    if(!g_compile_fiber.done)return {TASK_READY,0};
    int rc=g_compile_fiber.result;
    if(rc<=-200){g_compiler_quarantined=true;const char* msg="[compiler fatal; quarantined until reboot]\n";g_tasks.append(j->pid,msg,strlen(msg));}
    if(rc==0&&j->run_after){
        // Parent job owns copied absolute paths, not a window/terminal.
        int slot=TerminalWindow::exec_background_elf(j->out,nullptr);
        char msg[100];
        if(slot>=0)snprintf(msg,sizeof msg,"Launched compiled ELF as PID %u\n",elf_processes[slot].pid);
        else {snprintf(msg,sizeof msg,"ELF produced but launch failed\n");rc=-2;}
        g_tasks.append(j->pid,msg,strlen(msg));
    }
    if(j->tiny){const char* msg=rc?"TinyVM compile failed\n":"TVM4 object written\n";g_tasks.append(j->pid,msg,strlen(msg));}
    return {rc?TASK_FAILED:TASK_EXITED,rc};
}
static uint32_t queue_compile(const char* src,const char* out,bool run_after,bool tiny){
    if(g_compiler_quarantined||!src||!*src)return 0;
    for(unsigned i=0;i<4;i++)if(!g_compile_jobs[i].used){
        CompileJob& j=g_compile_jobs[i];j={};
        strncpy(j.cwd,current_directory_path,sizeof j.cwd-1);
        if(!abs_path(j.src,j.cwd,src))return 0;
        char name[256];if(!out||!*out){
            const char* base=strrchr(src,'/');base=base?base+1:src;
            strncpy(name,base,sizeof name-1);name[sizeof name-1]=0;
            char* dot=strrchr(name,'.');if(dot&&dot!=name)*dot=0;
            if(tiny){unsigned n=strlen(name);if(n+4>=sizeof name)return 0;memcpy(name+n,".obj",5);}
            out=name;
        }
        if(!abs_path(j.out,j.cwd,out)||strcmp(j.src,j.out)==0)return 0;
        j.run_after=run_after;j.tiny=tiny;j.used=true;
        j.pid=g_tasks.create(TASK_COMPILER,i,src,true,false,&j,compile_step,compile_ready,compile_cleanup);
        if(!j.pid)j.used=false;else ++g_task_ui_serial;
        return j.pid;
    }
    return 0;
}
extern "C" void cmd_exec(const char* code_text) {
    if (!code_text) return;
    TCompiler C;
    int ok = C.compile(code_text);
    if (ok < 0) return;
    for (int i = 0; i < MAX_EXEC_PROCESSES; i++) {
        if (!exec_contexts[i].active) {
            exec_contexts[i].active = true;
            exec_contexts[i].prog = C.pr;
            auto& ctx=exec_contexts[i];ctx.av[0]="exec";ctx.av[1]=nullptr;
            ctx.vm.start_execution(ctx.prog,1,ctx.av,0,0,nullptr);
            uint32_t pid=register_vm_task(TASK_TVM_EXEC,i,"TinyVM exec",ctx.vm,ctx.active);if(pid)printf("TinyVM PID %u queued.\n",pid);
            return;
        }
    }
}
// =============================================================================
// Helper: write a short status string to VGA text mode row 1 (safe at any
// point in kernel_main, before framebuffer is initialised).
// =============================================================================
// Write msg to VGA text row (0-based)
static void vga_dbg_row(int row, const char* msg, uint8_t attr = 0x0F) {
    volatile uint16_t* vga = (volatile uint16_t*)0xB8000 + row * 80;
    int i = 0;
    for (; i < 79 && msg[i]; i++)
        vga[i] = (uint16_t)((uint16_t)(attr << 8) | (uint8_t)msg[i]);
    for (; i < 79; i++)
        vga[i] = (uint16_t)((uint16_t)(attr << 8) | ' ');
}

static void vga_status(const char* msg, uint8_t attr = 0x0F) {
    vga_dbg_row(1, msg, attr);
}

// Write a 32-bit hex value into buf[11] and return it
static char* hex32(uint32_t v, char* buf) {
    const char* h = "0123456789ABCDEF";
    buf[0]='0'; buf[1]='x';
    for (int i = 7; i >= 0; i--) { buf[2+i] = h[v & 0xF]; v >>= 4; }
    buf[10] = 0;
    return buf;
}

// Concatenate up to 6 strings into dst[128]
static char* vga_cat(char* dst, const char* a, const char* b="",
                      const char* c="", const char* d="") {
    char* p = dst;
    auto app = [&](const char* s){ while(*s && p < dst+127) *p++=*s++; };
    app(a); app(b); app(c); app(d);
    *p = 0; return dst;
}

// =============================================================================
// Framebuffer probe — four strategies, always returns something safe.
// =============================================================================
static void probe_framebuffer(multiboot_info* mbi,
                              uint32_t& fb_phys,
                              uint32_t& fb_w,
                              uint32_t& fb_h,
                              uint32_t& fb_pitch)
{
    fb_phys  = 0;
    fb_w     = 1024;
    fb_h     = 768;
    fb_pitch = 1024 * 4;

    // Diagnostic: show multiboot flags and framebuffer fields on VGA rows 2-4
    {
        char dbuf[128]; char hb[11];
        vga_dbg_row(2, vga_cat(dbuf, "MB flags=", hex32(mbi->flags, hb)), 0x0E);
        uint32_t raw_fb = (uint32_t)(uintptr_t)mbi->framebuffer_addr;
        char hb2[11];
        vga_dbg_row(3, vga_cat(dbuf, "FB addr=", hex32(raw_fb, hb),
                           " type=", hex32(mbi->framebuffer_type, hb2)), 0x0E);
        vga_dbg_row(4, vga_cat(dbuf, "FB w=", hex32(mbi->framebuffer_width, hb),
                           " h=", hex32(mbi->framebuffer_height, hb2)), 0x0E);
    }

    // Strategy 1: GRUB filled framebuffer fields (our boot.S requests this
    // via MB_FLAGS bit 2).  This is the normal path on QEMU + GRUB 2.
    // framebuffer_type: 0=indexed, 1=RGB/direct, 2=EGA text — only accept 1.
    if (mbi->flags & (1u << 12)) {
        uint32_t addr = (uint32_t)(uintptr_t)mbi->framebuffer_addr;
        char dbuf[128]; char hb[11];
        vga_dbg_row(5, vga_cat(dbuf, "S1: addr=", hex32(addr, hb),
                           " type=", hex32(mbi->framebuffer_type, hb)), 0x0A);
        // Accept type 1 (RGB direct) or type 0 (indexed/paletted reported by
        // some VMware GRUB configs). Reject type 2 (EGA text mode).
        if (addr >= 0x1000000u && mbi->framebuffer_type != 2) {
            fb_phys  = addr;
            fb_w     = mbi->framebuffer_width;
            fb_h     = mbi->framebuffer_height;
            fb_pitch = mbi->framebuffer_pitch;
            if (fb_w  > 1024) { fb_w  = 1024; fb_pitch = 1024*4; }
            if (fb_h  > 768)  { fb_h  = 768; }
            vga_dbg_row(5, "S1: SUCCESS - using GRUB framebuffer", 0x0A);
            return;
        }
        vga_dbg_row(5, "S1: SKIPPED (bad addr or type!=1)", 0x0E);
    } else {
        vga_dbg_row(5, "S1: SKIPPED (bit12 not set in flags)", 0x0E);
    }

    // Strategy 2: Bochs VBE ports (QEMU -vga std).
    {
        auto vbe_out = [](uint16_t idx, uint16_t val) {
            asm volatile("outw %0,%1" :: "a"(idx), "d"((uint16_t)0x01CE));
            asm volatile("outw %0,%1" :: "a"(val), "d"((uint16_t)0x01CF));
        };
        auto vbe_in = [](uint16_t idx) -> uint16_t {
            uint16_t v;
            asm volatile("outw %0,%1" :: "a"(idx), "d"((uint16_t)0x01CE));
            asm volatile("inw %1,%0"  : "=a"(v)   : "d"((uint16_t)0x01CF));
            return v;
        };
        vbe_out(0x04, 0x00);
        uint16_t id = vbe_in(0x00);
        if (id >= 0xB0C0) {
            vbe_out(0x01, 1024);
            vbe_out(0x02, 768);
            vbe_out(0x03, 32);
            vbe_out(0x05, 1024);
            vbe_out(0x06, 768);
            vbe_out(0x07, 0);
            vbe_out(0x08, 0);
            vbe_out(0x04, 0x41); // ENABLE | LFB_ENABLED
            for (uint16_t bus = 0; bus < 8 && !fb_phys; bus++) {
                for (uint8_t dev = 0; dev < 32 && !fb_phys; dev++) {
                    uint32_t vd = pci_read_config_dword(bus, dev, 0, 0x00);
                    if ((vd & 0xFFFF) == 0xFFFF) continue;
                    bool is_bochs   = (vd == 0x11111234u);
                    uint32_t cc     = pci_read_config_dword(bus, dev, 0, 0x08) >> 16;
                    bool is_display = (cc == 0x0300 || cc == 0x0380);
                    if (!is_bochs && !is_display) continue;
                    for (int b = 0; b < 3 && !fb_phys; b++) {
                        uint32_t bar = pci_read_config_dword(bus, dev, 0, 0x10 + b*4);
                        if (bar & 1) continue;
                        uint32_t addr = bar & 0xFFFFFFF0u;
                        if (addr >= 0x1000000u) fb_phys = addr;
                    }
                }
            }
            if (fb_phys) return;
        }
    }

    // Strategy 3: VMware SVGA II (vendor 0x15AD, device 0x0405).
    // The SVGA II adapter uses an I/O BAR (BAR0) for its index/value register
    // pair and a memory BAR (BAR1) for the linear framebuffer.  It must be
    // programmed via I/O ports to set the resolution and enable the FB;
    // simply reading BAR1 is not enough — the FB is not live until ENABLE=1.
    //
    // SVGA II register map (index written to io_base+0, value at io_base+1):
    //   SVGA_REG_ID       = 0   write SVGA_MAGIC|2 to negotiate version
    //   SVGA_REG_ENABLE   = 1   write 1 to enable SVGA mode
    //   SVGA_REG_WIDTH    = 2
    //   SVGA_REG_HEIGHT   = 3
    //   SVGA_REG_BPP      = 7   (bits per pixel)
    //   SVGA_REG_FB_START = 13  returns the physical FB base address
    //   SVGA_REG_PITCH    = 24  returns bytes per scan line
    {
        // Locate the SVGA II PCI device
        uint16_t svga_io = 0;
        uint32_t svga_fb_bar = 0;
        for (uint16_t bus = 0; bus < 8 && !svga_io; bus++) {
            for (uint8_t dev = 0; dev < 32 && !svga_io; dev++) {
                uint32_t vd = pci_read_config_dword(bus, dev, 0, 0x00);
                // VMware vendor 0x15AD, SVGA II device 0x0405
                if (vd != 0x040515ADu) continue;
                // BAR0 = I/O port base (bit 0 set = I/O space)
                uint32_t bar0 = pci_read_config_dword(bus, dev, 0, 0x10);
                if (bar0 & 1) svga_io = (uint16_t)(bar0 & 0xFFFE);
                // BAR1 = framebuffer memory base
                svga_fb_bar = pci_read_config_dword(bus, dev, 0, 0x14) & 0xFFFFFFF0u;

                // Enable PCI memory + I/O decode (command register, offset 4)
                uint32_t cmd = pci_read_config_dword(bus, dev, 0, 0x04);
                cmd |= 0x03; // I/O + Memory enable
                // pci_write_config_dword not available, use outl directly
                uint32_t addr_reg = 0x80000000u | ((uint32_t)bus << 16) |
                                    ((uint32_t)dev << 11) | 0x04u;
                outl(0xCF8, addr_reg);
                outl(0xCFC, cmd);
            }
        }

        {
            char dbuf[128]; char hb[11]; char hb2[11];
            vga_dbg_row(6, vga_cat(dbuf, "S3: io=", hex32(svga_io, hb),
                               " bar1=", hex32(svga_fb_bar, hb2)), 0x0A);
        }

        if (svga_io) {
            // Helper lambdas for SVGA II register access
            auto svga_write = [&](uint32_t reg, uint32_t val) {
                outl((uint16_t)(svga_io + 0), reg); // index port
                outl((uint16_t)(svga_io + 4), val); // value port
            };
            auto svga_read = [&](uint32_t reg) -> uint32_t {
                outl((uint16_t)(svga_io + 0), reg);
                return inl((uint16_t)(svga_io + 4));
            };

            // Negotiate SVGA II version (SVGA_ID_2 = 0x90000002)
            svga_write(0 /*SVGA_REG_ID*/, 0x90000002u);
            uint32_t id = svga_read(0);
            { char dbuf[128]; char hb[11];
              vga_dbg_row(7, vga_cat(dbuf, "S3: SVGA_ID=", hex32(id, hb)), 0x0A); }

            if (id == 0x90000002u) {
                // Set 1024x768x32
                svga_write(2 /*SVGA_REG_WIDTH*/,  1024);
                svga_write(3 /*SVGA_REG_HEIGHT*/,  768);
                svga_write(7 /*SVGA_REG_BITS_PER_PIXEL*/, 32);
                svga_write(1 /*SVGA_REG_ENABLE*/,  1);

                // Read back actual FB address and pitch
                uint32_t reported_fb = svga_read(13 /*SVGA_REG_FB_START*/);
                uint32_t pitch       = svga_read(24 /*SVGA_REG_BYTES_PER_LINE*/);

                { char dbuf[128]; char hb[11]; char hb2[11];
                  vga_dbg_row(8, vga_cat(dbuf, "S3: fb=", hex32(reported_fb, hb),
                                     " pitch=", hex32(pitch, hb2)), 0x0A); }

                // Use the reported address if valid, fall back to BAR1
                fb_phys  = (reported_fb >= 0x1000000u) ? reported_fb : svga_fb_bar;
                fb_w     = 1024;
                fb_h     = 768;
                fb_pitch = (pitch >= 1024*4) ? pitch : 1024*4;
                if (fb_phys >= 0x1000000u) {
                    vga_dbg_row(9, "S3: SUCCESS - VMware SVGA II programmed", 0x0A);
                    return;
                }
                vga_dbg_row(9, "S3: FAILED - fb addr still bad", 0x4F);
            } else {
                vga_dbg_row(7, "S3: FAILED - wrong SVGA_ID (not VMware?)", 0x4F);
            }
        } else {
            vga_dbg_row(6, "S3: SKIPPED - no SVGA II device found on PCI", 0x0E);
        }
    }

    // Strategy 4: hardcoded fallback.
    // 0xFD000000 = Bochs/QEMU default.
    // 0xE8000000 = VMware Workstation SVGA II BAR1 (confirmed from vmware.log).
    // vmware_svga_init() runs before probe_framebuffer and will override this
    // with the correct BAR1 address, so this fallback is only for QEMU/Bochs.
    fb_phys = 0xFD000000u;
}

// =============================================================================
// kernel_main
// =============================================================================
// ─────────────────────────────────────────────────────────────────────────────
// VMware SVGA II initialisation.
// Must run BEFORE any framebuffer access.  Returns the live FB base address,
// or 0 if no SVGA II device is found.
//
// The SVGA II I/O port pair lives at BAR0 (an I/O BAR):
//   index port = BAR0 + 0
//   value port = BAR0 + 4        (NOT +1 — the value port is 32-bit wide)
// Register indices used here:
//   0  SVGA_REG_ID              write 0x90000002 to negotiate SVGA2
//   1  SVGA_REG_ENABLE          write 1 to enable linear framebuffer
//   2  SVGA_REG_WIDTH
//   3  SVGA_REG_HEIGHT
//   7  SVGA_REG_BITS_PER_PIXEL
//  13  SVGA_REG_FB_START        read to get physical FB address
//  24  SVGA_REG_BYTES_PER_LINE  read to get pitch in bytes
// ─────────────────────────────────────────────────────────────────────────────
struct SVGAResult { uint32_t fb; uint32_t pitch; bool ok; };

// ── VMware SVGA II: full PCI scan + I/O programming ──────────────────────────
// Scans ALL 256 PCI buses (some VMware configs place SVGA on bus > 7),
// all 32 devices, all 8 functions.  Tries both device IDs 0x0405 and 0x0710.
// The I/O BAR may be at BAR0 or BAR2 depending on SVGA revision.
static SVGAResult vmware_svga_init(uint32_t w, uint32_t h) {
    SVGAResult r = {0, w*4, false};

    uint16_t io   = 0;
    uint32_t bar1 = 0;

    // Full PCI scan — VMware may put the SVGA on any bus
    for (uint32_t bus = 0; bus < 256 && !io; bus++) {
        for (uint32_t dev = 0; dev < 32 && !io; dev++) {
            for (uint32_t fn = 0; fn < 8 && !io; fn++) {
                uint32_t id = pci_read_config_dword(
                    (uint16_t)bus, (uint8_t)dev, (uint8_t)fn, 0x00);
                if ((id & 0xFFFFu) != 0x15ADu) continue; // not VMware vendor
                uint32_t did = (id >> 16) & 0xFFFFu;
                if (did != 0x0405u && did != 0x0710u) continue; // not SVGA

                // DO NOT touch the PCI command register.
                // The BIOS has already enabled I/O + Memory decode for SVGA.
                // Re-writing the command register causes VMware to briefly
                // unmap BAR1 (0xe8000000), creating a window where pixel
                // writes crash with "execute an invalid part of memory".

                // Read all 6 BARs — find the I/O BAR and the memory BAR
                for (int b = 0; b < 6; b++) {
                    uint32_t bar = pci_read_config_dword(
                        (uint16_t)bus, (uint8_t)dev, (uint8_t)fn,
                        (uint8_t)(0x10 + b*4));
                    if ((bar & 1u) && !io) {
                        io = (uint16_t)(bar & 0xFFFCu); // I/O BAR
                    } else if (!(bar & 1u) && !bar1) {
                        uint32_t addr = bar & 0xFFFFFFF0u;
                        if (addr >= 0x1000000u) bar1 = addr; // memory BAR
                    }
                }
            }
        }
    }

    // Also try the fixed legacy SVGA I/O port (0x4560) used by very old VMware
    if (!io) io = 0x4560u;

    // I/O helpers
    auto wr = [&](uint32_t reg, uint32_t val) {
        outl(io,     reg);
        outl(io + 4, val);
    };
    auto rd = [&](uint32_t reg) -> uint32_t {
        outl(io, reg);
        return inl(io + 4);
    };

    // Negotiate SVGA2 — try SVGA_ID_2, fall back to SVGA_ID_1
    wr(0, 0x90000002u);
    uint32_t svga_id = rd(0);
    if (svga_id != 0x90000002u) {
        wr(0, 0x90000001u);
        svga_id = rd(0);
        if (svga_id != 0x90000001u) return r; // not responding
    }

    // Program resolution
    wr(2, w);
    wr(3, h);
    wr(7, 32);

    // Enable
    wr(1, 1);

    // Read FB address and pitch.
    // VMware Workstation 14+ returns 0 from SVGA_REG_FB_START (reg 13) —
    // the physical framebuffer is always at BAR1. Prefer BAR1 when valid.
    uint32_t fb    = rd(13);
    uint32_t pitch = rd(24);

    if (bar1 >= 0x1000000u) fb = bar1;  // BAR1 is authoritative on VMware
    else if (fb < 0x1000000u) fb = bar1;
    if (pitch < w * 4) pitch = w * 4;

    r.fb    = fb;
    r.pitch = pitch;
    r.ok    = (fb >= 0x1000000u);
    return r;
}


// Sticky click-edge latches for the guest mouse ABI (bochs_drivers.h's
// mouse_poll()). Set in the main loop below whenever mouse_left_down /
// mouse_right_down transitions from up to down; cleared only once
// kernel_gfx_mouse_poll() (defined further down, called from
// bochs_glue.cpp's bochs_guest_mouse_poll()) has actually reported the
// click to whichever guest program is the focused window's own ELF
// process. File scope (not a kernel_main local) because
// kernel_gfx_mouse_poll() needs to reach them from outside the loop.
static bool g_gfx_click_left_pending  = false;
static bool g_gfx_click_right_pending = false;
// A click is only meant for a guest that is polling RIGHT NOW. If nothing polled
// (e.g. the click landed in a plain terminal) the flag used to stay set forever
// and the next GUI program launched would see it on its first poll and "press"
// whatever widget was under the cursor. Stamp each click and expire it.
static uint32_t g_gfx_click_left_stamp  = 0;
static uint32_t g_gfx_click_right_stamp = 0;
#define GFX_CLICK_TTL_TICKS 45   /* ~0.75 s at 60 Hz: generous for slow interpreted guests */

// =============================================================================
// LAG FIX: pacing helpers -- TSC time base calibrated against PIT channel 2
// =============================================================================
// The old main loop derived its "timer" from a raw iteration counter
// (++poll_counter >= 500), so frame rate, repaint rate and guest CPU share
// all changed with host speed. There is no usable IRQ0 here, so we build a
// real-time base instead: calibrate the TSC once against PIT channel 2 (which
// is read by POLLING port 0x61, no interrupt needed) and pace everything off
// rdtsc afterwards.
//
// All 64-bit math below avoids division so a freestanding i386 build does not
// need __udivdi3 from libgcc.
static inline uint64_t ml_rdtsc() {
    uint32_t lo, hi;
    asm volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}
static inline void    ml_outb(uint16_t p, uint8_t v) { asm volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint8_t ml_inb (uint16_t p) { uint8_t v; asm volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }

static uint32_t ml_tsc_per_ms = 2000000;   // fallback ~2 GHz if calibration fails

static void ml_calibrate_tsc() {
    uint8_t g = ml_inb(0x61);
    ml_outb(0x61, g & 0xFC);                  // gate off, speaker off
    ml_outb(0x43, 0xB0);                      // ch2, lo/hi byte access, mode 0
    ml_outb(0x42, 0x9C); ml_outb(0x42, 0x2E); // 0x2E9C = 11932 ticks ~= 10 ms
    ml_outb(0x61, (g & 0xFC) | 0x01);         // gate on: start counting
    uint64_t t0 = ml_rdtsc();
    uint32_t guard = 0;
    bool ok = true;
    while (!(ml_inb(0x61) & 0x20)) {          // OUT2 goes high at terminal count
        if (++guard > 20000000u) { ok = false; break; }
    }
    uint64_t t1 = ml_rdtsc();
    ml_outb(0x61, g);                         // restore port 0x61
    uint64_t d = t1 - t0;
    if (ok && d > 100000ull && d < 0xFFFFFFFFull) ml_tsc_per_ms = (uint32_t)d / 10;
}

extern "C" uint8_t kernel_end[];
static bool ramdisk_attach_from_multiboot(const multiboot_info* mbi) {
    struct Module { uint32_t start, end, string, reserved; };
    if (!mbi || !(mbi->flags & (1u << 3)) || !mbi->mods_addr ||
        mbi->mods_count == 0 || mbi->mods_count > 32 ||
        mbi->mods_addr > 0xffffffffu - mbi->mods_count*sizeof(Module)) return false;
    const Module* modules = (const Module*)(uintptr_t)mbi->mods_addr;
    for (uint32_t i = 0; i < mbi->mods_count; ++i) {
        const Module& m = modules[i];
        if (m.start < (uintptr_t)kernel_end || m.end <= m.start ||
            !m.string || m.end-m.start > 256u*1024u*1024u || m.end-m.start < 512)
            continue;
        const char* tag = (const char*)(uintptr_t)m.string;
        // The Multiboot command line is NUL-terminated. Accept the tag
        // alone or as a separate token after the image pathname.
        bool tagged = false;
        for (unsigned j = 0; j < 240 && tag[j]; ++j) {
            if ((j==0 || tag[j-1]==' ') && !strncmp(tag+j, "rtos-ramdisk", 12)) {
                char end = tag[j+12];
                if (!end || end==' ') { tagged = true; break; }
            }
        }
        if (!tagged) continue;
        void* data = (void*)(uintptr_t)m.start;
        if (!memcmp((uint8_t*)data+71, "RTOS RAM   ", 11) &&
            g_ramdisk.attach(data, m.end-m.start)) return true;
    }
    return false;
}

extern "C" void kernel_main(uint32_t magic, uint32_t multiboot_addr) {

    // ── Verify Multiboot 1 magic FIRST, before any hardware probing ───────────
    // If GRUB (or whatever bootloader) didn't pass 0x2BADB002, we are running
    // under something that doesn't honour the contract — bail out cleanly
    // instead of poking PCI / FB hardware on bad assumptions.
    if (magic != 0x2BADB002) {
        volatile uint16_t* vga = (volatile uint16_t*)0xB8000;
        vga[0] = 0x4F45; // 'E' on red — "bad magic"
        for (;;)
            asm volatile("hlt");
    }

    // ── Initialise heap ───────────────────────────────────────────────────────
    g_allocator.init(kernel_heap, sizeof(kernel_heap));

    // ── Step 1: unconditionally try VMware SVGA II first. ─────────────────────
    // This MUST happen before reading any framebuffer address because the
    // linear FB is not live until ENABLE=1 is written.
    SVGAResult svga = vmware_svga_init(1024, 768);

    // ── Step 2: determine framebuffer address ────────────────────────────────
    multiboot_info* mbi = (multiboot_info*)multiboot_addr;

    if (svga.ok) {
        // VMware SVGA II programmed successfully — use its reported address.
        // Wait for VMware to complete the MemSpace re-registration after ENABLE=1.
        // The log shows VMware briefly unmaps/remaps 0xe8000000 during SVGA init;
        // a short spin ensures the mapping is live before we write pixels.
        for (volatile uint32_t i = 0; i < 5000000u; i++);
		
        fb_info = { (uint32_t*)svga.fb, 1024, 768, svga.pitch };
    } else {
        // Not VMware (or SVGA II failed) — use GRUB multiboot info directly.
        // Accept any type except 2 (EGA text). If bit 12 not set, fall back
        // to probing Bochs VBE ports, then hardcoded candidates.
        uint32_t fb_phys = 0, fb_w = 1024, fb_h = 768, fb_pitch = 1024*4;

        if ((mbi->flags & (1u << 12)) && mbi->framebuffer_type != 2) {
            // GRUB filled the framebuffer fields (because boot.S requested
            // video mode via Multiboot1 FLAGS bit 2). Take its values
            // verbatim; this is the normal path on real BIOS + VMware-BIOS
            // and on UEFI through GRUB-EFI (which sets it up via GOP).
            fb_phys  = (uint32_t)(uintptr_t)mbi->framebuffer_addr;
            fb_w     = mbi->framebuffer_width  ? mbi->framebuffer_width  : 1024;
            fb_h     = mbi->framebuffer_height ? mbi->framebuffer_height : 768;
            fb_pitch = mbi->framebuffer_pitch  ? mbi->framebuffer_pitch  : fb_w*4;
        }

        if (fb_phys < 0x1000000u) {
            // GRUB gave nothing useful — try Bochs VBE then hardcoded
            probe_framebuffer(mbi, fb_phys, fb_w, fb_h, fb_pitch);
        }

        fb_info = { (uint32_t*)(uintptr_t)fb_phys, fb_w, fb_h, fb_pitch };
    }

    if (fb_info.width  == 0 || fb_info.width  > 1920) fb_info.width  = 1024;
    if (fb_info.height == 0 || fb_info.height > 1200) fb_info.height = 768;
    if (fb_info.pitch  < fb_info.width * 4) fb_info.pitch = fb_info.width * 4;

    // Real-hardware-only perf fix: mark the linear framebuffer's physical
    // range Write-Combining via MTRR if at all possible (see the big
    // comment above setup_framebuffer_write_combining() in
    // 02_boot_info_and_graphics_driver.h for why this matters -- in short,
    // it's what makes every-frame swap_buffers() blits, and therefore
    // mouse tracking, not feel sluggish on real silicon). No-op under
    // VMware/emulation, where this was never the bottleneck.
    const char* g_fb_wc_status = setup_framebuffer_write_combining();

    // ── Step 3: commit and paint ──────────────────────────────────────────────
    backbuffer = backbuffer_storage;
    g_gfx.init(false);

    g_gfx.clear_screen(ColorPalette::DESKTOP_GRAY );
    swap_buffers();

    // ── Open first terminal window ────────────────────────────────────────────
    launch_new_terminal();

    // Report whether the WC fix above actually took effect. This used to
    // fail silently, so "everything on real hardware is slow -- typing,
    // opening windows, all of it" had no visible cause: every one of
    // those triggers a full swap_buffers() blit, and if the framebuffer
    // is still stuck Uncacheable (no free MTRR slot is the common real-
    // hardware case -- firmware often claims all of them), that blit
    // stays 20-100x slower no matter what else gets optimized.
    {
        char wcmsg[128];
        vga_cat(wcmsg, "Framebuffer write-combining: ", g_fb_wc_status, "\n");
        wm.print_to_focused(wcmsg);
    }

    // ── PS/2 mouse ────────────────────────────────────────────────────────────
    ps2_flush_output_buffer();
    if (initialize_universal_mouse()) {
        wm.print_to_focused("Mouse: initialised.\n");
    } else {
        wm.print_to_focused("Mouse: init failed (keyboard-only mode).\n");
    }

    // AHCI remains available, but a valid Multiboot module is the
    // default volume. No physical disk is required for the RAM disk.
    disk_init();
    int physical = g_ahci_port;
    if (ramdisk_attach_from_multiboot(mbi) && mount_disk_volume(RAMDISK_PORT)) {
        wm.print_to_focused("Disk: RAM disk mounted; source and programs ready.\n");
    } else if (ahci_base && physical >= 0) {
        mount_disk_volume(physical);
        wm.print_to_focused("Disk: AHCI fallback.\n");
    } else {
        wm.print_to_focused("Disk: no usable RAM disk or AHCI drive.\n");
    }
    cmd_list_and_select_disk("");
    if (current_directory_cluster) {
        wm.load_desktop_items();

        if (extract_hello_to_filesystem())
            wm.print_to_focused("hello: saved to FAT32.\n");

        // Write the TCC guest ABI header so user programs can #include "tcc.h"
        // to get outb / kprint / kexit without redefining them.
        {
            fat_dir_entry_t tcc_hdr_entry;
            uint32_t th_sec = 0, th_off = 0;
            if (fat32_find_entry("tcc.h", &tcc_hdr_entry, &th_sec, &th_off) != 0) {
                static const char tcc_h[] =
                    "/* tcc.h — guest ABI for in-kernel TCC programs */\n"
                    "#ifndef TCC_H\n#define TCC_H\n"
                    "static inline void outb(unsigned short p, unsigned char v) {\n"
                    "    __asm__ volatile(\"outb %0,%1\"::\"a\"(v),\"Nd\"(p)); }\n"
                    "static inline void kprint(const char* s) {\n"
                    "    while (*s) outb(0xE9, *s++); }\n"
                    "static inline void kexit(int c) {\n"
                    "    outb(0xE8, (unsigned char)c); }\n"
                    "#endif\n";
                fat32_write_file("tcc.h", tcc_h, (uint32_t)(sizeof(tcc_h) - 1));
            }
        }
    } else {
        wm.print_to_focused("FAT32: not initialised.\n");
    }

    // ── Bochs CPU / ELF subsystem ─────────────────────────────────────────────
    //
    // Run the file-scope C++ constructors NOW, before init_elf_system()
    // and before any code can reach a Bochs entry point. boot.S does not
    // walk __init_array, so without this the Bochs core objects (bx_cpu,
    // bx_mem, the CPUID param objects, icache's pageWriteStampTable, ...)
    // stay as zero-filled BSS with null vtables. The first ELF launched
    // in the Bochs emulator window would then call bochs_cpu_init() ->
    // BX_CPU(0)->initialize() against those null vtables and fault out on
    // its very first tick — the "first-time crash / autoclose" symptom.
    // Belt and braces: even with the allocator constant-initialised, preserve its
    // state across the constructor pass so it can never be reset again by a future
    // change (this exact bug leaked the whole heap into the never-freed bump pool).
    {
        FreeListAllocator saved_allocator = g_allocator;
        kernel_run_global_ctors_once();
        g_allocator = saved_allocator;
    }

    // The constructors have now run exactly once. Tell the test module so
    // its own run_init_array_once() inside test_module_run() becomes a
    // no-op — otherwise the first `test` command would re-run every ctor
    // a second time, re-constructing bx_cpu / bx_mem on top of live
    // (already-initialised) Bochs state.
    test_module_mark_ctors_done();

    init_elf_system();

    vga_status("Init complete - entering main loop", 0x0A);

    // ── Main loop ─────────────────────────────────────────────────────────────
    // LAG FIX: fully rewritten. See the notes at each numbered stage.
    //
    // Root causes fixed here:
    //  * Pacing came from a loop-iteration counter, not real time, so frame
    //    rate / repaint rate / guest CPU share all varied with host speed and
    //    the timer's g_evt_dirty forced full-desktop repaints far too often.
    //  * Click edges and mouse motion seen by poll_input_universal() INSIDE
    //    the guest sub-tick loop were never accumulated, so they were lost
    //    (and prev_mouse_x/y were overwritten there) -> handle_input() was
    //    skipped and drags / clicks stalled while a program ran.
    //  * The guest only got CPU on the slow software timer.
    //  * Nothing capped repaints (held buttons, chatty guest output).
    //  * cleanup_closed_windows() ran on every spin of the loop.
    ml_calibrate_tsc();

    // ── Ethernet (RTL8139 / e1000 / e1000e) ───────────────────────────────────
    // Needs the heap and a calibrated TSC (for timeouts), hence placed here.
    if (net_init(ml_tsc_per_ms)) {
        char nmsg[96]; char* o = nmsg;
        o = net_cat(o, "Net: "); o = net_cat(o, g_nic_name); o = net_cat(o, "  IP ");
        o = net_ipstr(o, g_ip); o = net_cat(o, g_net_configured ? " (DHCP)\n" : " (not configured)\n");
        wm.print_to_focused(nmsg);
    } else {
        wm.print_to_focused("Net: no supported Ethernet NIC (RTL8139/e1000/e1000e).\n");
    }

    if (g_wifi.present) wm.print_to_focused("Wi-Fi: RTL8821CE detected. Run wifi for native driver status.\n");

    const uint64_t FRAME_TSC = (uint64_t)ml_tsc_per_ms * 16;    // ~60 Hz paint / tick cap
    const uint64_t GUEST_TSC = (uint64_t)ml_tsc_per_ms * 6;     // max guest time per pass
    const uint64_t CLOCK_TSC = (uint64_t)ml_tsc_per_ms * 1000;  // idle refresh (taskbar clock)

    uint64_t last_paint = 0;
    uint64_t last_tick  = ml_rdtsc();
    uint64_t last_clock = last_tick;

    // Input state: edges/motion are accumulated by poll_and_latch() no matter
    // WHERE polling happens (main loop or inside the guest slice), then
    // consumed once per pass, so nothing is lost while a guest is running.
    bool prev_left = mouse_left_down, prev_right = mouse_right_down;
    int  seen_x = mouse_x, seen_y = mouse_y;
    bool acc_lclick = false, acc_rclick = false, acc_moved = false;

    // Last guest-canvas generation we repainted for (see g_bochs_gfx_serial).
    unsigned int gfx_serial_seen = g_bochs_gfx_serial;

    // Where the cursor glyph currently sits on the live framebuffer.
    int  drawn_x = -1, drawn_y = -1;

    auto poll_and_latch = [&]() {
        poll_input_universal();
        if ((mouse_left_down  && !prev_left)  || g_mouse_lpress_latch) { acc_lclick = true; g_gfx_click_left_pending  = true; g_gfx_click_left_stamp  = (uint32_t)g_timer_ticks; }
        if ((mouse_right_down && !prev_right) || g_mouse_rpress_latch) { acc_rclick = true; g_gfx_click_right_pending = true; g_gfx_click_right_stamp = (uint32_t)g_timer_ticks; }
        g_mouse_lpress_latch = g_mouse_rpress_latch = false;
        prev_left  = mouse_left_down;
        prev_right = mouse_right_down;
        if (mouse_x != seen_x || mouse_y != seen_y) {
            acc_moved = true; seen_x = mouse_x; seen_y = mouse_y;
        }
    };

    // Cheap cursor-only update straight on the framebuffer.
    auto fast_cursor = [&]() {
        if (g_backbuffer_is_clean_on_screen && !mouse_left_down && !mouse_right_down &&
            (mouse_x != drawn_x || mouse_y != drawn_y)) {
            erase_cursor_from_screen();
            draw_cursor_to_screen(mouse_x, mouse_y, ColorPalette::CURSOR_WHITE);
            drawn_x = mouse_x; drawn_y = mouse_y;
        }
    };

    // Force an immediate first render.
    g_evt_timer = true;
    g_evt_dirty = true;

    // Spinning heartbeat at VGA column 79, row 0 (green)
    volatile uint16_t* vga_hb = (volatile uint16_t*)(0xB8000 + 2*79);
    uint32_t hb_counter = 0;
    const char hb_chars[] = "|/-\\";

    g_tasks.clock=ml_rdtsc;
    g_net_service_pid=g_tasks.create(TASK_CORE,0,"Network poll",true,true,nullptr,
        [](void*,unsigned)->TaskResult {net_poll();return {TASK_READY,0};});
    for (;;) {
        if ((++hb_counter & 0x3FFF) == 0)
            *vga_hb = (uint16_t)(0x0A00u | (uint8_t)hb_chars[(hb_counter >> 14) & 3]);

        if(!g_net_worker_active&&!g_net_quarantined)g_tasks.heartbeat(g_net_service_pid,1);   // protected network polling service

        // ── 1. Input (edges + motion accumulated, then consumed) ─────────────
        poll_and_latch();
        bool leftClickedThisFrame  = acc_lclick;
        bool rightClickedThisFrame = acc_rclick;
        bool mouse_moved           = acc_moved;
        acc_lclick = acc_rclick = acc_moved = false;
        // Keys decoded by ANY poll since last pass (including the many polls inside
        // the guest slice) wait in the g_kbd_q ring -- take the oldest one now.
        last_key_press = kbd_dequeue();
        bool key_pressed = (last_key_press != 0);

        // Anything that can change what's on screen beyond the cursor's own
        // position: a key, a fresh click edge, or a button being held
        // (drag/resize/paint in progress). A plain hover-move is NOT included
        // -- it takes the cursor-only fast path instead of a full repaint.
        bool input_needs_full_repaint = key_pressed || leftClickedThisFrame ||
                                        rightClickedThisFrame || mouse_left_down ||
                                        mouse_right_down;

        if (key_pressed || mouse_moved || leftClickedThisFrame || rightClickedThisFrame) {
            g_evt_input = true;
            if (input_needs_full_repaint) g_input_state.hasNewInput = true;
        }

        // Route keypress to the FOCUSED window's ELF slot only. If that slot
        // isn't waiting for input, fall through to wm.handle_input, which
        // threads it to whichever terminal's captured_elf_slot was clicked.
        if (last_key_press != 0) {
            int fs = wm.get_focused_elf_slot();
            if (fs >= 0 && fs < MAX_ELF_PROCESSES &&
                elf_processes[fs].active && elf_processes[fs].waiting_for_input) {
                push_input(fs, last_key_press);
                elf_processes[fs].waiting_for_input = false;
                last_key_press = 0;
            }
        }

        bool handled_input = false;
        if (g_evt_input) {
            g_evt_input = false;
            handled_input = true;
            wm.handle_input(last_key_press, mouse_x, mouse_y,
                            mouse_left_down,
                            leftClickedThisFrame,
                            rightClickedThisFrame);
            if (last_key_press != 0) last_key_press = 0;
            if (input_needs_full_repaint) g_evt_dirty = true;
        }

        // Fast typing: more keys may be queued behind the one handled above. Deliver
        // them in this same pass (same routing rules) instead of one per loop trip --
        // a loop trip can include a whole guest slice plus a repaint. No click edges
        // are replayed for these; they are pure key events.
        for (int extra = 0; extra < 31 && kbd_pending(); ++extra) {
            char k2 = kbd_dequeue();
            if (!k2) break;
            int fs2 = wm.get_focused_elf_slot();
            if (fs2 >= 0 && fs2 < MAX_ELF_PROCESSES &&
                elf_processes[fs2].active && elf_processes[fs2].waiting_for_input) {
                push_input(fs2, k2);
                elf_processes[fs2].waiting_for_input = false;
            } else {
                wm.handle_input(k2, mouse_x, mouse_y, mouse_left_down, false, false);
            }
            g_evt_dirty = true;
            g_input_state.hasNewInput = true;
            handled_input = true;
        }

        // ── 2. Real-time timebase (replaces the 500-iteration software timer) ─
        uint64_t now = ml_rdtsc();
        bool frame_due = false;
        if (now - last_tick >= FRAME_TSC) {
            last_tick = now;                 // = now, not += : no catch-up bursts
            g_timer_ticks++;                 // now advances at ~60 Hz
            g_evt_timer = true;
            frame_due = true;
        }
        if (now - last_clock >= CLOCK_TSC) { // idle refresh: taskbar clock, ~1 Hz
            last_clock = now;
            g_evt_dirty = true;
        }

        if (handled_input || frame_due) wm.cleanup_closed_windows();

        // ── 3. Guest slice: time-boxed; polls input + moves cursor between ticks
        // Tick ELF processes BEFORE the paint so breadcrumbs they write are
        // reflected in the next swap_buffers.
        bool ran_guest=false;
        uint64_t slice_start=ml_rdtsc();
        do {
            g_bochs_gfx_yielded=0;
            if(!g_tasks.run_one(1))break;
            ran_guest=true;poll_and_latch();fast_cursor();
        } while(ml_rdtsc()-slice_start<GUEST_TSC);
        if(g_bochs_quarantined)for(auto& p:elf_processes)if(p.active&&p.pid)g_tasks.finish(p.pid,TASK_FAILED,-210,true);
        if(g_bochs_gfx_serial!=gfx_serial_seen){gfx_serial_seen=g_bochs_gfx_serial;g_evt_dirty=true;}
        if(frame_due&&g_task_window_open&&((g_timer_ticks%15)==0))g_evt_dirty=true;
        if (frame_due) g_evt_timer = false;

        // ── 4. Paint: only when dirty, at most once per FRAME_TSC ────────────
        // A deferred paint keeps its dirty flag and happens on a later pass.
        now = ml_rdtsc();
        bool want_paint = g_evt_dirty || g_input_state.hasNewInput;
        if (want_paint && (now - last_paint) >= FRAME_TSC) {
            g_evt_dirty               = false;
            g_input_state.hasNewInput = false;
            g_gfx.clear_screen(ColorPalette::DESKTOP_GRAY);
            wm.update_all();
            // Diagnostic overlay: paint VGA text-mode rows 0/1/2
            // (boot/panic/tick breadcrumbs, host-IDT fault tags,
            // x86_tick lazy-init progress) onto the framebuffer.
            draw_vga_overlay();
            swap_buffers();
            // The pushed backbuffer has no cursor in it; draw the glyph
            // straight onto the framebuffer so the next plain pointer move
            // can skip the full repaint.
            erase_cursor_from_screen(); // no-op the first time through
            draw_cursor_to_screen(mouse_x, mouse_y, ColorPalette::CURSOR_WHITE);
            drawn_x = mouse_x; drawn_y = mouse_y;
            g_backbuffer_is_clean_on_screen = true;
            last_paint = ml_rdtsc();
        } else {
            // Nothing to paint (or paint deferred to hold 60 Hz): keep the
            // pointer responsive with the cheap path.
            fast_cursor();
            if (!want_paint && !ran_guest && !handled_input)
                asm volatile("pause");   // idle: be kind to the (virtual) CPU
        }
    }
}
// =============================================================================
// extern "C" bridges for tcc_kernel.cpp
// =============================================================================
// tcc_kernel.cpp is compiled as freestanding C++ and cannot include the full
// kernel headers. These thin wrappers expose the symbols it needs with plain
// C linkage so the linker resolves them without name-mangling.

extern "C" {

// Bridge for bochs_glue.cpp's bochs_guest_mouse_poll() (guest port
// 0xEF, see bochs_drivers.h's mouse_poll()). Reports the compositor's
// cursor to ELF slot `slot` ONLY if that slot's window is BOTH the
// currently focused window AND showing a live gfx canvas the cursor
// happens to be over — everything else (titlebar drags, clicks on
// other windows, the desktop, the taskbar) is handled entirely by
// WindowManager::handle_input() above and never touches this path at
// all, which is what keeps those clicks going to the compositor only.
// On any "no" (wrong/no slot, not focused, no window, not in gfx
// mode, cursor outside the canvas) this leaves *out_x/*out_y/
// *out_buttons at their caller-supplied zero and returns false — a
// clean "cursor absent" snapshot rather than stale or foreign data.
bool kernel_gfx_mouse_poll(int slot, int* out_x, int* out_y,
                            unsigned char* out_buttons) {
    if (slot < 0 || wm.get_focused_elf_slot() != slot) return false;

    Window* win = wm.find_window_by_elf_slot(slot);
    if (!win) return false;

    int lx = 0, ly = 0;
    bool in_win = win->gfx_hit_test(mouse_x, mouse_y, &lx, &ly);
    if (in_win) {
        *out_x = lx;
        *out_y = ly;
        *out_buttons |= 0x10; // MOUSE_BIT_IN_WINDOW (bochs_drivers.h)
    }
    if (mouse_left_down)  *out_buttons |= 0x01; // MOUSE_BIT_LEFT_DOWN
    if (mouse_right_down) *out_buttons |= 0x02; // MOUSE_BIT_RIGHT_DOWN
    if (g_gfx_click_left_pending) {
        if ((uint32_t)((uint32_t)g_timer_ticks - g_gfx_click_left_stamp) <= GFX_CLICK_TTL_TICKS)
            *out_buttons |= 0x04; // MOUSE_BIT_LEFT_CLICKED
        g_gfx_click_left_pending = false;
    }
    if (g_gfx_click_right_pending) {
        if ((uint32_t)((uint32_t)g_timer_ticks - g_gfx_click_right_stamp) <= GFX_CLICK_TTL_TICKS)
            *out_buttons |= 0x08; // MOUSE_BIT_RIGHT_CLICKED
        g_gfx_click_right_pending = false;
    }
    return true;
}

void tcc_bridge_console_print(const char* s) {
    if(g_compile_active&&g_current_fiber==&g_compile_fiber){
        g_tasks.append(g_compile_active->pid,s,strlen(s));rtos_service_checkpoint();
    }else console_print(s);
}
static inline bool is_cc_safe_char(unsigned char c) {
    return c == '\n' || c == '\r' || c == '\t' || (c >= 32 && c != 127);
}

char* tcc_bridge_fat32_read(const char* filename) {
    // Path-aware: fat32_read_file_as_string() only ever looks in the
    // current directory and treats any '/' as part of a garbage flat
    // name. fat32_read_file_as_string_path() falls back to that exact
    // behavior when there's no '/' in filename, and otherwise resolves
    // the directory part first -- needed both for `cc sub/foo.c` and for
    // #include "sub/foo.h" (this same function is what TCC's open()
    // shim calls for every #include, via the fat32_read_file_as_string
    // macro alias in tcc_kernel.cpp).
    char path[256];
    if(!abs_path(path,g_compile_active?g_compile_active->cwd:current_directory_path,filename))return nullptr;
    if(TerminalWindow::disk_locked())return nullptr;
    fat_dir_entry_t ent;
    if(fat32_find_entry_path(path,&ent)!=0||(ent.attr&FAT_ATTR_DIRECTORY)||ent.file_size>512u*1024u)return nullptr;
    char* data=(char*)kernel_alloc_nofail(ent.file_size+1);
    if(!data)return nullptr;
    if(ent.file_size&&!read_data_from_clusters(((uint32_t)ent.fst_clus_hi<<16)|ent.fst_clus_lo,data,ent.file_size)){kernel_free(data);return nullptr;}
    data[ent.file_size]=0;
    for (char *p = data; *p; ++p) {
        if (!is_cc_safe_char((unsigned char)*p)) {
            // FIX: this used to return NULL here without freeing `data`,
            // leaking the whole file's buffer every time a source file
            // or header contained a byte outside the "safe" set.
            kernel_free(data);
            return NULL;
        }
    }

    return data;
}

int tcc_bridge_fat32_write(const char* filename, const void* data, unsigned int size) {
    if(TerminalWindow::disk_locked())return -1;
    return fat32_write_file_path(filename, data, (uint32_t)size);
}

int tcc_bridge_exec_elf(void* terminal, const char* filename, const char* args) {
    TerminalWindow* tw = (TerminalWindow*)terminal;
    return tw->exec_elf(filename, args);
}

} // extern "C"
