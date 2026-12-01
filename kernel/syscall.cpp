/*
 * MIT License
 *
 * Copyright (c) 2026 Rio okta kusuma
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files, to deal in the Software
 * without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the
 * Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "syscall.h"
#ifdef HOST_TEST
#include <stdlib.h>
#endif
#include "uart.h"
#include "keyboard.h"
#include "timer.h"
#include "interrupt.h"
#include "memory.h"
#include "scheduler.h"
#include "user.h"
#include "mmu.h"
#include "version.h"
#include "fs.h"
#include "vfs.h"
#include "fd.h"
#include "tty.h"
#include "smp.h"
#include "page_alloc.h"
#include "tls.h"
#include "security.h"
#include "netstack.h"
#include "process.h"
#include "thread.h"
#include "task.h"
#include "futex.h"
#include "elf.h"
#include "rtc.h"
#include "sha256.h"
#include "crypto.h"
#include "random.h"
#ifndef HOST_TEST
#include "mapping.h"
#endif

extern "C" void user_exit_return();

void syscall_init()
{
    fd_init();
    uart_puts("Syscall interface initialized (EL1 + EL0, file descriptors ready).\r\n");
}

#ifndef HOST_TEST /* needs AArch64 register variables */
uint64_t syscall_invoke(uint64_t number,uint64_t a0,uint64_t a1,uint64_t a2,uint64_t a3,uint64_t a4,uint64_t a5)
{
    register uint64_t x0 asm("x0") = a0;
    register uint64_t x1 asm("x1") = a1;
    register uint64_t x2 asm("x2") = a2;
    register uint64_t x3 asm("x3") = a3;
    register uint64_t x4 asm("x4") = a4;
    register uint64_t x5 asm("x5") = a5;
    register uint64_t x8 asm("x8") = number;
    asm volatile("svc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x8) :: "memory");
    return x0;
}
#endif

int syscall_user_pointer_ok(const void* pointer, uint64_t length)
{
    return mmu_user_pointer_ok((uint64_t)pointer, length, 0);
}

int syscall_user_pointer_ok_write(const void* pointer, uint64_t length)
{
    return mmu_user_pointer_ok((uint64_t)pointer, length, 1);
}


/* Copy a NUL-terminated path out of user memory, byte by byte, so every
   byte is validated against the EL0 page permissions. */
static int select_fd_owner(int from_user)
{
    int pid = from_user ? user_current_pid() : scheduler_current_pid();
    if (pid < 0) return -24;
    return fd_set_process(pid);
}

static int copy_path(const char* src, char* dst, int from_user)
{
    if (src == 0 || dst == 0)
        return -1;

    const uint64_t base = (uint64_t)src;
    for (uint64_t i = 0; i < SYSCALL_PATH_MAX; ++i)
    {
        if (base > 0xFFFFFFFFFFFFFFFFULL - i)
            return -1;
        const char* current = (const char*)(base + i);
        if (from_user && !syscall_user_pointer_ok(current, 1))
            return -1;
        char c = *current;
        dst[i] = c;
        if (c == '\0')
            return 0;
    }
    dst[SYSCALL_PATH_MAX - 1] = '\0';
    return -1; /* no terminator within SYSCALL_PATH_MAX */
}

static int copy_dns_name(const char* src, char* dst, int from_user)
{
    if (!src || !dst) return -1;
    uint64_t base = (uint64_t)src;
    for (uint64_t i = 0; i < 254U; ++i)
    {
        if (base > 0xFFFFFFFFFFFFFFFFULL - i) return -1;
        const char* current = (const char*)(base + i);
        if (from_user && !syscall_user_pointer_ok(current, 1)) return -1;
        char c = *current;
        dst[i] = c;
        if (c == '\0') return i == 0 ? -1 : 0;
    }
    dst[253] = '\0';
    return -1;
}

/* One step of a blocking wait for a user process: handles alarms and signals (-EINTR), then yields for 1 ms. */
#ifndef HOST_TEST
static int block_step(int from_user)
{
    int me = user_current_pid();
    if (me >= 0) process_alarm_check(me, timer_millis());
    if (me >= 0 && task_sig_interrupts(me)) return -4;
    thread_event_wait(thread_event_gen(), 1);
    (void)select_fd_owner(from_user);
    return 0;
}
#endif

#ifndef HOST_TEST
/* A program that polls the console with empty reads over and over (nano, calc: `read; yield; read; ...`) keeps the CPU at 100 % in user
   space even though nothing is happening. After 16 empty reads in a row (each less than 50 ms after the previous one, same process)
   every further empty read sleeps 4 ms (250 polls a second), which lets the kernel idle (wfi) between polls at the cost of at most 4 ms of
   key latency (a 1 ms sleep still cost ~20 % of a host core: every poll is a system call, an input poll and a reschedule). A read
   that returns data, a pause longer than 50 ms or another process starts the count again, so a program that reads a key now and then
   between real work is never slowed. */
static void console_poll_throttle(int pid, int got_data)
{
    static int last_pid = -2;
    static uint32_t streak = 0;
    static uint64_t last_ms = 0;
    uint64_t now = timer_millis();
    if (got_data || pid != last_pid || now - last_ms > 50ULL) streak = 0;
    last_pid = pid;
    last_ms = now;
    if (got_data) return;
    if (++streak > 16U && !interrupt_idle_held())
    {
        thread_wait_ms(4);
        last_ms = timer_millis();
    }
}
#endif

/* working directory of the calling user process (falls back to the shell's directory) */
static int ucwd(int from_user)
{
    if (from_user)
    {
        int c = process_cwd(user_current_pid());
        if (c >= 0) return c;
    }
    return vfs_cwd();
}

/* exec/spawn paths: a relative path that exists below the caller's directory becomes absolute */
#ifndef HOST_TEST
static void exec_path_fix(int from_user, char* path)
{
    if (!from_user || path[0] == '/' || path[0] == 0) return;
    int cwd = ucwd(from_user);
    if (fs_resolve(path, cwd) < 0) return;
    char base[SYSCALL_PATH_MAX]; vfs_path_of(cwd, base, (int)sizeof(base));
    char out[SYSCALL_PATH_MAX]; int n = 0;
    for (int i = 0; base[i] && n < (int)sizeof(out) - 2; ++i) out[n++] = base[i];
    if (n == 0 || out[n - 1] != '/') out[n++] = '/';
    const char* r = path; if (r[0] == '.' && r[1] == '/') r += 2;
    for (int i = 0; r[i] && n < (int)sizeof(out) - 1; ++i) out[n++] = r[i];
    out[n] = 0;
    for (int i = 0; i <= n; ++i) path[i] = out[i];
}
#endif


/* Anonymous mappings are demand-paged, so only the address space and RLIMIT_AS bound them; file-backed mappings are filled
   eagerly and so are bounded by what RAM can hold. */
#define MMAP_MAX_BYTES (64ULL << 30)
#define MMAP_FILE_MAX_BYTES (32ULL << 20)
struct PollFdK { int32_t fd; short events; short revents; };
#define SYS_POLL_STACK 64            /* poll sets up to this size use the kernel stack, larger ones a heap copy */
#define SYS_POLL_MAX FD_MAX_DESCRIPTORS

static void syscall_dispatch_inner(ExceptionFrame* frame, int from_user);
/* RLIMIT_AS / RLIMIT_DATA: the dynamic part of the address space (heap + mmap area) may not grow past the limit */
__attribute__((unused)) static int as_limit_ok(int me, uint64_t extra)
{
    uint64_t lim = process_rlimit_cur(me, PROC_RLIMIT_AS), ld = process_rlimit_cur(me, PROC_RLIMIT_DATA);
    if (ld < lim) lim = ld;
    if (lim == PROC_RLIM_INF) return 1;
    return mmu_user_vsize(me) + ((extra + 4095ULL) & ~4095ULL) <= lim;
}
void syscall_dispatch(ExceptionFrame* frame, int from_user)
{
    /* system time accounting: timer ticks that land while the process is inside a system call are charged as "sys" */
    int me = from_user ? user_current_pid() : -1;
    if (me >= 0) process_set_in_syscall(me, 1);
    syscall_dispatch_inner(frame, from_user);
    if (me >= 0) process_set_in_syscall(me, 0);
}

static void syscall_dispatch_inner(ExceptionFrame* frame, int from_user)
{
    if (frame == 0) return;

    if ((frame->esr & 0xFFFFULL) != 0)
    {
        /* ELR_EL1 already holds the address of the instruction after the
           SVC on entry to a synchronous SVC exception (SVC always
           completes and is not re-executed), so it must not be advanced
           here. */
        frame->x[0] = (uint64_t)-22;
        return;
    }

    /* EL0 programs (nano, calc, ...) act with the credentials of the shell
       that launched them: UID 1000 after 'user', UID 0 after 'su root'.
       Forcing UID 1000 here made root's nano fail with "permission denied". */

    uint64_t number = frame->x[8];
    uint64_t result = (uint64_t)-38;

    switch (number)
    {
        case SYS_PING:
            result = 0x4D594B56ULL;
            break;

        case SYS_WRITE:
        {
            const uint64_t text_address = frame->x[0];
            if (text_address == 0 || (from_user && !syscall_user_pointer_ok((const void*)text_address, 1)))
            {
                result = (uint64_t)-14;
                break;
            }
            int written = 0;
            while (written < 512)
            {
                if (text_address > 0xFFFFFFFFFFFFFFFFULL - (uint64_t)written)
                {
                    result = (uint64_t)-14;
                    break;
                }
                const char* current = (const char*)(text_address + (uint64_t)written);
                if (from_user && !syscall_user_pointer_ok(current, 1))
                {
                    result = (uint64_t)-14;
                    break;
                }
                char c = *current;
                if (c == '\0')
                {
                    result = (uint64_t)written;
                    break;
                }
                uart_putc(c);
                ++written;
            }
            if (written == 512) result = (uint64_t)-7;
            break;
        }

        case SYS_UPTIME:
            result = timer_seconds();
            break;

        case SYS_GETPID:
        {
            int pid = from_user ? user_current_pid() : scheduler_current_pid();
            result = pid < 0 ? (uint64_t)-3 : (uint64_t)pid;
            break;
        }

        case SYS_SCHED_TICK:
            result = scheduler_ticks();
            break;

        case SYS_MEM_FREE:
            result = heap_free();
            break;

        case SYS_EXIT:
            if (!from_user)
            {
                result = (uint64_t)-1;
                break;
            }
            user_set_exit_code((int)frame->x[0]);
#ifndef HOST_TEST
            task_exit_current((int)frame->x[0], 0);   /* never returns */
#endif
            frame->x[0] = 0;
            frame->spsr = 0x3C5ULL;
            frame->elr = (uint64_t)user_exit_return;
            return;

        case SYS_UNAME:
        {
            const char* out = "MyKernel " MYKERNEL_VERSION_STRING " ARM64";
            char* dst = (char*)frame->x[0];
            if (dst == 0 || (from_user && !syscall_user_pointer_ok_write(dst, 32)))
            {
                result = (uint64_t)-14;
                break;
            }
            int i = 0;
            while (out[i] && i < 31) { dst[i] = out[i]; ++i; }
            dst[i] = '\0';
            result = (uint64_t)i;
            break;
        }

        case SYS_WRITE_BUF:
        {
            const char* buf = (const char*)frame->x[0];
            uint64_t len = frame->x[1];

            if (len == 0)
            {
                result = 0;
                break;
            }
            if (len > SYSCALL_IO_MAX)
            {
                result = (uint64_t)-22;
                break;
            }
            if (buf == 0 || (from_user && !syscall_user_pointer_ok(buf, len)))
            {
                result = (uint64_t)-14;
                break;
            }
            for (uint64_t i = 0; i < len; ++i)
                uart_putc(buf[i]);
#ifndef HOST_TEST
            uart_flush_output(); /* show the program's output right away */
#endif
            result = len;
            break;
        }

        case SYS_SLEEP_MS:
            if (frame->x[0] > SYSCALL_SLEEP_MAX_MS)
            {
                result = (uint64_t)-22;
                break;
            }
#ifndef HOST_TEST
            if (from_user)
            {
                /* other tasks run meanwhile; a deliverable signal ends the sleep early (result = ms left). The thread blocks once until
                   the end of the sleep or the process's next alarm: waking in small slices would round every slice up to a timer tick. */
                int me = user_current_pid();
                uint64_t end = timer_millis() + frame->x[0];
                for (;;)
                {
                    uint64_t now = timer_millis();
                    if (now >= end) break;
                    uint64_t slice = end - now;
                    if (me >= 0)
                    {
                        uint64_t at = process_alarm_deadline(me);
                        if (at) slice = at <= now ? 1 : (at - now < slice ? at - now : slice);
                    }
                    thread_wait_ms(slice);
                    if (me >= 0)
                    {
                        process_alarm_check(me, timer_millis());
                        if (task_sig_interrupts(me)) break;
                    }
                }
                uint64_t after = timer_millis();
                result = after >= end ? 0 : end - after;
                break;
            }
            else
#endif
            timer_delay_ms(frame->x[0]);
            result = 0;
            break;

        case SYS_READ:
        {
#ifndef HOST_TEST
            /* Flush captured TUI output before an EL0 program polls for input. */
            uart_flush_output();
#endif
            char* buf = (char*)frame->x[0];
            uint64_t len = frame->x[1];

            if (len == 0)
            {
                result = 0;
                break;
            }
            if (len > SYSCALL_IO_MAX)
            {
                result = (uint64_t)-22;
                break;
            }
            if (buf == 0 || (from_user && !syscall_user_pointer_ok_write(buf, len)))
            {
                result = (uint64_t)-14;
                break;
            }
            uint64_t got = 0;
            while (got < len)
            {
                char input_char = 0;
#ifdef HOST_TEST
                int serial_char = uart_try_getc();
                if (serial_char < 0) break;
                input_char = (char)serial_char;
#else
                if (from_user && user_current_pid() >= 0 && process_is_background(user_current_pid())) break;
                if (!keyboard_try_getc(&input_char)) break;
                if (from_user && task_console_key(user_current_pid(), input_char)) continue;
#endif
                buf[got++] = input_char;
            }
#ifndef HOST_TEST
            if (from_user && user_current_pid() >= 0) console_poll_throttle(user_current_pid(), got != 0);
#endif
            result = got;
            break;
        }

        case SYS_TIME_MS:
            result = timer_millis();
            break;

        case SYS_GETARG:
        {
            char* dst = (char*)frame->x[0];
            uint64_t cap = frame->x[1];
            if (cap == 0 || cap > SYSCALL_FILE_MAX)
            {
                result = (uint64_t)-22;
                break;
            }
            if (dst == 0 || (from_user && !syscall_user_pointer_ok_write(dst, cap)))
            {
                result = (uint64_t)-14;
                break;
            }
            const char* args = user_get_args();
            uint64_t n = 0;
            while (args[n] && n + 1 < cap) { dst[n] = args[n]; ++n; }
            dst[n] = '\0';
            result = n;
            break;
        }

        case SYS_FILE_READ:
        {
            char path[SYSCALL_PATH_MAX];
            uint8_t* buf = (uint8_t*)frame->x[1];
            uint64_t cap = frame->x[2];

            if (copy_path((const char*)frame->x[0], path, from_user) != 0)
            {
                result = (uint64_t)-14;
                break;
            }
            if (cap == 0 || cap > SYSCALL_FILE_MAX)
            {
                result = (uint64_t)-22;
                break;
            }
            if (buf == 0 || (from_user && !syscall_user_pointer_ok_write(buf, cap)))
            {
                result = (uint64_t)-14;
                break;
            }
            uint64_t size = 0;
            int rc = fs_read_file(path, ucwd(from_user), buf, cap, &size);
            if (rc != 0)
            {
                /* Preserve actionable filesystem errors for userspace. */
                result = rc == -3 ? (uint64_t)-27 : (uint64_t)(int64_t)rc;
                break;
            }
            result = size;
            break;
        }

        case SYS_FILE_WRITE:
        {
            char path[SYSCALL_PATH_MAX];
            const uint8_t* buf = (const uint8_t*)frame->x[1];
            uint64_t len = frame->x[2];
            static const uint8_t empty = 0;

            if (copy_path((const char*)frame->x[0], path, from_user) != 0)
            {
                result = (uint64_t)-14;
                break;
            }
            if (len > SYSCALL_FILE_MAX)
            {
                result = (uint64_t)-22;
                break;
            }
            if (len == 0)
                buf = &empty;
            else if (buf == 0 || (from_user && !syscall_user_pointer_ok(buf, len)))
            {
                result = (uint64_t)-14;
                break;
            }
            int write_rc = fs_write_data(path, ucwd(from_user), buf, len);
            if (write_rc != 0)
            {
                result = (uint64_t)(int64_t)write_rc;
                break;
            }
            result = len;
            break;
        }

        case SYS_FD_OPEN:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            char path[SYSCALL_PATH_MAX];
            uint64_t raw_flags = frame->x[1];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0)
            {
                result = (uint64_t)-14;
                break;
            }
            if (raw_flags > 0x37FFULL)
            {
                result = (uint64_t)-22;
                break;
            }
            result = (uint64_t)(int64_t)fd_open(path, (uint32_t)raw_flags, ucwd(from_user));
            break;
        }

        case SYS_FD_CLOSE:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            if (frame->x[0] >= FD_MAX_DESCRIPTORS)
                result = (uint64_t)-9;
            else
            {
                result = (uint64_t)(int64_t)fd_close((int)frame->x[0]);
#ifndef HOST_TEST
                thread_event_notify();               /* EOF / EPIPE for the other end of a pipe */
#endif
            }
            break;
        }

        case SYS_FD_READ:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int descriptor = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            void* buffer = (void*)frame->x[1];
            uint64_t length = frame->x[2];
            if (length > FD_IO_MAX)
            {
                result = (uint64_t)-22;
                break;
            }
            if (length && (buffer == 0 || (from_user && !syscall_user_pointer_ok_write(buffer, length))))
            {
                result = (uint64_t)-14;
                break;
            }
#ifndef HOST_TEST
            uint32_t evg = thread_event_gen();
#endif
            result = (uint64_t)fd_read(descriptor, buffer, length);
#ifndef HOST_TEST
            while (from_user && (int64_t)result == -11 && fd_is_blocking(descriptor))
            {
                int me = user_current_pid();
                if (me >= 0) process_alarm_check(me, timer_millis());
                if (me >= 0 && task_sig_interrupts(me)) { result = (uint64_t)-4; break; }
                thread_event_wait(evg, 1);
                (void)select_fd_owner(from_user);
                evg = thread_event_gen();
                result = (uint64_t)fd_read(descriptor, buffer, length);
            }
            if ((int64_t)result > 0) thread_event_notify();      /* a blocked writer may continue */
#endif
            break;
        }

        case SYS_FD_WRITE:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int descriptor = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            const void* buffer = (const void*)frame->x[1];
            uint64_t length = frame->x[2];
            if (length > FD_IO_MAX)
            {
                result = (uint64_t)-22;
                break;
            }
            if (length && (buffer == 0 || (from_user && !syscall_user_pointer_ok(buffer, length))))
            {
                result = (uint64_t)-14;
                break;
            }
#ifndef HOST_TEST
            uint32_t wg = thread_event_gen();
#endif
            result = (uint64_t)fd_write(descriptor, buffer, length);
#ifndef HOST_TEST
            if ((int64_t)result > 0) thread_event_notify();      /* a blocked reader may continue */
            if (from_user && (int64_t)result == -32)
            {
                int me = user_current_pid();
                if (me >= 0) (void)process_sig_raise(me, SIG_PIPE);
            }
            if (from_user && fd_is_blocking(descriptor) && ((int64_t)result == -11 ||
                ((int64_t)result > 0 && (uint64_t)result < length)))
            {
                /* Blocking pipe write: keep going until everything is queued. */
                uint64_t done = (int64_t)result > 0 ? result : 0;
                while (done < length)
                {
                    int me = user_current_pid();
                    if (me >= 0) process_alarm_check(me, timer_millis());
                    if (me >= 0 && task_sig_interrupts(me)) break;
                    thread_event_wait(wg, 1);
                    (void)select_fd_owner(from_user);
                    wg = thread_event_gen();
                    int64_t w = fd_write(descriptor, (const char*)buffer + done, length - done);
                    if (w == -11) continue;
                    if (w < 0) { if (done == 0) done = (uint64_t)w; break; }
                    done += (uint64_t)w;
                    thread_event_notify();
                }
                result = done;
            }
#endif
            break;
        }

        case SYS_FD_SEEK:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int descriptor = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            if (frame->x[2] > 2ULL)
                result = (uint64_t)-22;
            else
                result = (uint64_t)fd_seek(descriptor, (int64_t)frame->x[1], (int)frame->x[2]);
            break;
        }

        case SYS_FCNTL:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            if (frame->x[0] >= FD_MAX_DESCRIPTORS) { result = (uint64_t)-9; break; }
            int fdn = (int)frame->x[0];
            switch (frame->x[1])
            {
                case 0:   /* F_DUPFD: lowest free descriptor >= arg */
                {
                    int minfd = (int)frame->x[2];
                    if (minfd < 0 || minfd >= FD_MAX_DESCRIPTORS) { result = (uint64_t)-22; break; }
                    int nd = fd_dup(fdn);
                    if (nd >= 0 && nd < minfd)
                    {
                        int d2 = fd_dup2(nd, minfd); (void)fd_close(nd); nd = d2;
                    }
                    result = (uint64_t)(int64_t)nd;
                    break;
                }
                case 1: result = (uint64_t)(int64_t)fd_get_cloexec(fdn); break;                    /* F_GETFD */
                case 2: result = (uint64_t)(int64_t)fd_set_cloexec(fdn, (int)(frame->x[2] & 1)); break;   /* F_SETFD */
                case 3: result = (uint64_t)(int64_t)fd_get_flags(fdn); break;                                  /* F_GETFL */
                case 4: result = (uint64_t)(int64_t)fd_set_nonblock(fdn, (frame->x[2] & FD_O_NONBLOCK) ? 1 : 0); break;   /* F_SETFL */
                default: result = (uint64_t)-22; break;
            }
            break;
        }

        case SYS_FD_DUP:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            if (frame->x[0] >= FD_MAX_DESCRIPTORS)
                result = (uint64_t)-9;
            else
                result = (uint64_t)(int64_t)fd_dup((int)frame->x[0]);
            break;
        }

        case SYS_FD_DUP2:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            if (frame->x[0] >= FD_MAX_DESCRIPTORS || frame->x[1] >= FD_MAX_DESCRIPTORS)
                result = (uint64_t)-9;
            else
                result = (uint64_t)(int64_t)fd_dup2((int)frame->x[0], (int)frame->x[1]);
            break;
        }

        case SYS_FD_PIPE:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int* out = (int*)frame->x[0];
            if (out == 0 || (from_user && !syscall_user_pointer_ok_write(out, 2U * sizeof(int))))
            {
                result = (uint64_t)-14;
                break;
            }
            int descriptors[2] = {-1, -1};
            int rc = fd_pipe(descriptors);
            if (rc != 0)
            {
                result = (uint64_t)(int64_t)rc;
                break;
            }
            out[0] = descriptors[0];
            out[1] = descriptors[1];
            result = 0;
            break;
        }

        case SYS_FS_STAT:
        {
            char path[SYSCALL_PATH_MAX];
            FsStat* out = (FsStat*)frame->x[1];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0 || out == 0 ||
                (from_user && !syscall_user_pointer_ok_write(out, sizeof(FsStat))))
            {
                result = (uint64_t)-14;
                break;
            }
            FsStat st;
            int rc = fs_stat_path(path, ucwd(from_user), &st);
            if (rc != 0) { result = (uint64_t)(int64_t)(rc == -1 ? -2 : rc); break; }
            *out = st;
            result = 0;
            break;
        }

        case SYS_FS_TRUNCATE:
        {
            char path[SYSCALL_PATH_MAX];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0)
            {
                result = (uint64_t)-14;
                break;
            }
            if (frame->x[1] > 4194304ULL)
            {
                result = (uint64_t)-27;
                break;
            }
            result = (uint64_t)(int64_t)fs_truncate(path, ucwd(from_user), frame->x[1]);
            break;
        }

        case SYS_FS_MKDIR:
        case SYS_FS_UNLINK:
        {
            char path[SYSCALL_PATH_MAX];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0) { result = (uint64_t)-14; break; }
            int rc;
            if (number == SYS_FS_MKDIR) { rc = fs_resolve(path, ucwd(from_user)) >= 0 ? -17 : fs_mkdir(path, ucwd(from_user)); if (rc == -1) rc = -2; }
            else { rc = fs_rm(path, ucwd(from_user)); if (rc == -1) rc = -2; else if (rc == -2) rc = -39; else if (rc == -3) rc = -1; else if (rc == -4 || rc == -5) rc = -5; }
            result = (uint64_t)(int64_t)(rc >= 0 ? 0 : rc);
            break;
        }

        case SYS_FS_RENAME:
        {
            char from[SYSCALL_PATH_MAX]; char to[SYSCALL_PATH_MAX];
            if (copy_path((const char*)frame->x[0], from, from_user) != 0 || copy_path((const char*)frame->x[1], to, from_user) != 0) { result = (uint64_t)-14; break; }
            int rc = fs_rename_replace(from, to, ucwd(from_user));
            result = (uint64_t)(int64_t)(rc == 0 ? 0 : rc == -1 ? -2 : rc == -2 ? -17 : rc == -6 ? -5 : -22);
            break;
        }

        case SYS_FS_READDIR:
        {
            char path[SYSCALL_PATH_MAX];
            char* out = (char*)frame->x[1]; uint64_t cap = frame->x[2];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0 || out == 0 || cap == 0 ||
                (from_user && !syscall_user_pointer_ok_write(out, cap))) { result = (uint64_t)-14; break; }
            int id = fs_resolve(path, ucwd(from_user));
            if (id < 0) { result = (uint64_t)-2; break; }
            if (fs_get_type(id) != FS_DIR) { result = (uint64_t)-20; break; }
            uint64_t used = 0; int n = fs_get_child_count(id);
            for (int i = 0; i < n; ++i)
            {
                int c = fs_get_child(id, i); if (c < 0) continue;
                const char* nm = fs_get_name(c); if (!nm) continue;
                int t = fs_get_type(c);
                char line[96]; int l = 0;
                line[l++] = t == FS_DIR ? 'd' : (t == FS_SYMLINK ? 'l' : 'f'); line[l++] = ' ';
                char dg[24]; int dn = 0; uint64_t sz = t == FS_FILE ? fs_file_size(c) : 0;
                do { dg[dn++] = (char)('0' + sz % 10); sz /= 10; } while (sz);
                while (dn) line[l++] = dg[--dn];
                line[l++] = ' ';
                for (int k = 0; nm[k] && l < 94; ++k) line[l++] = nm[k];
                line[l++] = '\n';
                if (used + (uint64_t)l > cap) break;
                for (int k = 0; k < l; ++k) out[used + (uint64_t)k] = line[k];
                used += (uint64_t)l;
            }
            result = used;
            break;
        }

        case SYS_FS_SYMLINK:
        case SYS_FS_LINK:
        {
            char a[SYSCALL_PATH_MAX]; char b[SYSCALL_PATH_MAX];
            if (copy_path((const char*)frame->x[0], a, from_user) != 0 || copy_path((const char*)frame->x[1], b, from_user) != 0) { result = (uint64_t)-14; break; }
            int rc = number == SYS_FS_SYMLINK ? fs_symlink(a, b, ucwd(from_user)) : fs_link_hard(a, b, ucwd(from_user));
            if (rc >= 0) rc = 0; else if (rc == -1) rc = -2;
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_FS_READLINK:
        {
            char path[SYSCALL_PATH_MAX]; char tmp[300];
            char* out = (char*)frame->x[1]; uint64_t cap = frame->x[2];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0 || out == 0 || cap == 0 ||
                (from_user && !syscall_user_pointer_ok_write(out, cap))) { result = (uint64_t)-14; break; }
            int rc = fs_readlink(path, ucwd(from_user), tmp, (int)sizeof(tmp));
            if (rc < 0) { result = (uint64_t)(int64_t)(rc == -1 ? -2 : rc); break; }
            uint64_t n = (uint64_t)rc < cap ? (uint64_t)rc : cap;      /* POSIX: truncates silently, no terminator */
            for (uint64_t i = 0; i < n; ++i) out[i] = tmp[i];
            result = n;
            break;
        }

        case SYS_FS_LSTAT:
        {
            char path[SYSCALL_PATH_MAX];
            FsStat* out = (FsStat*)frame->x[1];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0 || out == 0 ||
                (from_user && !syscall_user_pointer_ok_write(out, sizeof(FsStat)))) { result = (uint64_t)-14; break; }
            FsStat st;
            int rc = fs_lstat_path(path, ucwd(from_user), &st);
            if (rc != 0) { result = (uint64_t)(int64_t)(rc == -1 ? -2 : rc); break; }
            *out = st;
            result = 0;
            break;
        }

        case SYS_FS_REALPATH:
        {
            char path[SYSCALL_PATH_MAX]; char tmp[256];
            char* out = (char*)frame->x[1]; uint64_t cap = frame->x[2];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0 || out == 0 || cap < 2 ||
                (from_user && !syscall_user_pointer_ok_write(out, cap))) { result = (uint64_t)-14; break; }
            int id = fs_resolve(path, ucwd(from_user));
            if (id < 0) { result = (uint64_t)(int64_t)(id == -40 ? -40 : -2); break; }
            vfs_path_of(id, tmp, (int)sizeof(tmp));
            int l = 0; while (tmp[l]) ++l;
            if ((uint64_t)l + 1 > cap) { result = (uint64_t)-34; break; }   /* ERANGE */
            for (int i = 0; i <= l; ++i) out[i] = tmp[i];
            result = (uint64_t)l;
            break;
        }

        case SYS_TIME_EPOCH:
            result = rtc_get_epoch();
            break;

        case SYS_FS_CHMOD:
        {
            char path[SYSCALL_PATH_MAX];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0)
            {
                result = (uint64_t)-14;
                break;
            }
            if (frame->x[1] > 0777ULL)
            {
                result = (uint64_t)-22;
                break;
            }
            result = (uint64_t)(int64_t)fs_set_mode_path(path, ucwd(from_user), (uint32_t)frame->x[1]);
            break;
        }

        case SYS_NET_UDP_SOCKET:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            result = (uint64_t)(int64_t)net_udp_socket(owner_pid);
            break;
        }

        case SYS_NET_UDP_BIND:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            if (frame->x[0] > 0x7FFFFFFFULL || frame->x[1] > 65535ULL)
                result = (uint64_t)-22;
            else
                result = (uint64_t)(int64_t)net_udp_bind(owner_pid, (int)frame->x[0], (uint16_t)frame->x[1]);
            break;
        }

        case SYS_NET_UDP_SENDTO:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            uint64_t length = frame->x[4];
            const void* buffer = (const void*)frame->x[3];
            if (frame->x[1] > 0xFFFFFFFFULL || frame->x[2] > 65535ULL ||
                length > NET_UDP_MAX_PAYLOAD)
                result = (uint64_t)-22;
            else if (length && (!buffer || (from_user && !syscall_user_pointer_ok(buffer, length))))
                result = (uint64_t)-14;
            else
                result = (uint64_t)(int64_t)net_udp_sendto(owner_pid,
                    frame->x[0] <= 0x7FFFFFFFULL ? (int)frame->x[0] : -1,
                    (uint32_t)frame->x[1], (uint16_t)frame->x[2], buffer, (uint32_t)length);
            break;
        }

        case SYS_NET_UDP_RECVFROM:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            uint32_t* source_ip = (uint32_t*)frame->x[1];
            uint16_t* source_port = (uint16_t*)frame->x[2];
            void* buffer = (void*)frame->x[3];
            uint64_t capacity = frame->x[4];
            uint64_t timeout_ms = frame->x[5];
            if (capacity == 0 || capacity > NET_UDP_MAX_PAYLOAD || timeout_ms > NET_UDP_MAX_TIMEOUT_MS)
                result = (uint64_t)-22;
            else if (!source_ip || !source_port || !buffer ||
                     (from_user && (!syscall_user_pointer_ok_write(source_ip, sizeof(*source_ip)) ||
                                    !syscall_user_pointer_ok_write(source_port, sizeof(*source_port)) ||
                                    !syscall_user_pointer_ok_write(buffer, capacity))))
                result = (uint64_t)-14;
            else
                result = (uint64_t)(int64_t)net_udp_recvfrom(owner_pid,
                    frame->x[0] <= 0x7FFFFFFFULL ? (int)frame->x[0] : -1,
                    source_ip, source_port, buffer, (uint32_t)capacity, (uint32_t)timeout_ms);
            break;
        }

        case SYS_NET_UDP_CLOSE:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            if (frame->x[0] > 0x7FFFFFFFULL) result = (uint64_t)-9;
            else result = (uint64_t)(int64_t)net_udp_close(owner_pid, (int)frame->x[0]);
            break;
        }

        case SYS_NET_DNS_LOOKUP:
        {
            char hostname[254];
            uint32_t* out_ip = (uint32_t*)frame->x[1];
            uint64_t timeout_ms = frame->x[2];
            if (timeout_ms == 0 || timeout_ms > NET_UDP_MAX_TIMEOUT_MS)
            {
                result = (uint64_t)-22;
                break;
            }
            if (copy_dns_name((const char*)frame->x[0], hostname, from_user) != 0 ||
                !out_ip || (from_user && !syscall_user_pointer_ok_write(out_ip, sizeof(*out_ip))))
            {
                result = (uint64_t)-14;
                break;
            }
            uint32_t resolved_ip = 0;
            int rc = net_dns_resolve(hostname, &resolved_ip, (uint32_t)timeout_ms);
            if (rc == 0)
            {
                *out_ip = resolved_ip;
                result = 0;
            }
            else result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_NET_TCP_SOCKET:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            result = (uint64_t)(int64_t)net_tcp_socket(owner_pid);
            break;
        }

        case SYS_NET_TCP_CONNECT:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            if (frame->x[0] > 0x7FFFFFFFULL || frame->x[1] > 0xFFFFFFFFULL ||
                frame->x[2] > 65535ULL || frame->x[3] == 0 ||
                frame->x[3] > NET_TCP_MAX_TIMEOUT_MS)
                result = (uint64_t)-22;
            else
                result = (uint64_t)(int64_t)net_tcp_connect(owner_pid, (int)frame->x[0],
                    (uint32_t)frame->x[1], (uint16_t)frame->x[2], (uint32_t)frame->x[3]);
            break;
        }

        case SYS_NET_TCP_SEND:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            const void* buffer = (const void*)frame->x[1];
            uint64_t length = frame->x[2];
            uint64_t timeout_ms = frame->x[3];
            if (frame->x[0] > 0x7FFFFFFFULL || length > NET_TCP_MAX_IO ||
                timeout_ms == 0 || timeout_ms > NET_TCP_MAX_TIMEOUT_MS)
                result = (uint64_t)-22;
            else if (length && (!buffer || (from_user && !syscall_user_pointer_ok(buffer, length))))
                result = (uint64_t)-14;
            else
                result = (uint64_t)(int64_t)net_tcp_send(owner_pid, (int)frame->x[0],
                    buffer, (uint32_t)length, (uint32_t)timeout_ms);
            break;
        }

        case SYS_NET_TCP_RECV:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            void* buffer = (void*)frame->x[1];
            uint64_t capacity = frame->x[2];
            uint64_t timeout_ms = frame->x[3];
            if (frame->x[0] > 0x7FFFFFFFULL || capacity == 0 ||
                capacity > NET_TCP_MAX_IO || timeout_ms > NET_TCP_MAX_TIMEOUT_MS)
                result = (uint64_t)-22;
            else if (!buffer || (from_user && !syscall_user_pointer_ok_write(buffer, capacity)))
                result = (uint64_t)-14;
            else
                result = (uint64_t)(int64_t)net_tcp_recv(owner_pid, (int)frame->x[0],
                    buffer, (uint32_t)capacity, (uint32_t)timeout_ms);
            break;
        }

        case SYS_NET_TCP_LISTEN:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            if (frame->x[0] > 0x7FFFFFFFULL || frame->x[1] == 0 || frame->x[1] > 65535ULL) result = (uint64_t)-22;
            else result = (uint64_t)(int64_t)net_tcp_listen(owner_pid, (int)frame->x[0], (uint16_t)frame->x[1]);
            break;
        }

        case SYS_NET_TCP_ACCEPT:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            uint64_t* out = (uint64_t*)frame->x[1];
            if (frame->x[0] > 0x7FFFFFFFULL || frame->x[2] > NET_TCP_MAX_TIMEOUT_MS) { result = (uint64_t)-22; break; }
            if (out && from_user && !syscall_user_pointer_ok_write(out, sizeof(uint64_t))) { result = (uint64_t)-14; break; }
            uint32_t ip = 0; uint16_t port = 0;
            int rc = net_tcp_accept(owner_pid, (int)frame->x[0], &ip, &port, (uint32_t)frame->x[2]);
            if (rc > 0 && out) *out = (uint64_t)ip | ((uint64_t)port << 32);
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_NET_TCP_CLOSE:
        {
            int owner_pid = from_user ? user_current_pid() : scheduler_current_pid();
            if (owner_pid < 0) owner_pid = 0;
            if (frame->x[0] > 0x7FFFFFFFULL) result = (uint64_t)-9;
            else result = (uint64_t)(int64_t)net_tcp_close(owner_pid, (int)frame->x[0]);
            break;
        }

        case SYS_SOCKET:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int tf = (int)frame->x[1];
            if (frame->x[0] == 1) result = (uint64_t)(int64_t)fd_unix_socket(tf);
            else if (frame->x[0] == 2) result = (uint64_t)(int64_t)fd_socket(tf);
            else result = (uint64_t)-97;                  /* EAFNOSUPPORT */
            break;
        }

        case SYS_BIND:
        case SYS_CONNECT:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            if (fd_sock_is_unix(fdn))
            {
                char path[SYSCALL_PATH_MAX];
                if (copy_path((const char*)frame->x[1], path, from_user) != 0) { result = (uint64_t)-14; break; }
                result = (uint64_t)(int64_t)(number == SYS_BIND ? fd_unix_bind(fdn, path) : fd_unix_connect(fdn, path));
                break;
            }
            if (frame->x[1] > 0xFFFFFFFFULL || frame->x[2] > 65535ULL) { result = (uint64_t)-22; break; }
            if (number == SYS_BIND) result = (uint64_t)(int64_t)fd_sock_bind(fdn, (uint32_t)frame->x[1], (uint16_t)frame->x[2]);
            else result = (uint64_t)(int64_t)fd_sock_connect(fdn, (uint32_t)frame->x[1], (uint16_t)frame->x[2]);
            break;
        }

        case SYS_LISTEN:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            result = (uint64_t)(int64_t)fd_listen_any(fdn, (int)frame->x[1]);
            break;
        }

        case SYS_ACCEPT:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            uint64_t* out = (uint64_t*)frame->x[1];
            if (out && from_user && !syscall_user_pointer_ok_write(out, sizeof(uint64_t))) { result = (uint64_t)-14; break; }
            uint32_t ip = 0; uint16_t port = 0;
            int rc = fd_accept_any(fdn, &ip, &port, (int)frame->x[2]);
#ifndef HOST_TEST
            while (from_user && rc == -11 && fd_is_blocking(fdn))
            {
                int b = block_step(from_user);
                if (b < 0) { rc = b; break; }
                rc = fd_accept_any(fdn, &ip, &port, (int)frame->x[2]);
            }
#endif
            if (rc >= 0 && out) *out = (uint64_t)ip | ((uint64_t)port << 32);
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_SENDTO:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            const void* buffer = (const void*)frame->x[1];
            uint64_t length = frame->x[2];
            if (length > FD_IO_MAX) { result = (uint64_t)-22; break; }
            if (length && (!buffer || (from_user && !syscall_user_pointer_ok(buffer, length)))) { result = (uint64_t)-14; break; }
            if (fd_sock_is_unix(fdn) || !fd_is_socket(fdn))
            {
                result = (uint64_t)fd_write(fdn, buffer, length);
            }
            else
                result = (uint64_t)fd_sock_sendto(fdn, buffer, length, (uint32_t)frame->x[3], (uint16_t)(frame->x[3] >> 32), (int)frame->x[4]);
#ifndef HOST_TEST
            if (from_user && (int64_t)result == -32) { int me = user_current_pid(); if (me >= 0) (void)process_sig_raise(me, SIG_PIPE); }
            if (from_user && (int64_t)result == -11 && fd_is_blocking(fdn))
            {
                for (;;)
                {
                    int b = block_step(from_user);
                    if (b < 0) { result = (uint64_t)(int64_t)b; break; }
                    result = fd_sock_is_unix(fdn) ? (uint64_t)fd_write(fdn, buffer, length)
                        : (uint64_t)fd_sock_sendto(fdn, buffer, length, (uint32_t)frame->x[3], (uint16_t)(frame->x[3] >> 32), (int)frame->x[4]);
                    if ((int64_t)result != -11) break;
                }
            }
#endif
            break;
        }

        case SYS_RECVFROM:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            void* buffer = (void*)frame->x[1];
            uint64_t length = frame->x[2];
            uint64_t* out = (uint64_t*)frame->x[3];
            if (length > FD_IO_MAX) length = FD_IO_MAX;
            if (length == 0) { result = 0; break; }
            if (!buffer || (from_user && !syscall_user_pointer_ok_write(buffer, length))) { result = (uint64_t)-14; break; }
            if (out && from_user && !syscall_user_pointer_ok_write(out, sizeof(uint64_t))) { result = (uint64_t)-14; break; }
            uint32_t ip = 0; uint16_t port = 0;
            int64_t rc = fd_sock_recvfrom(fdn, buffer, length, &ip, &port);
#ifndef HOST_TEST
            while (from_user && rc == -11 && fd_is_blocking(fdn))
            {
                int b = block_step(from_user);
                if (b < 0) { rc = b; break; }
                rc = fd_sock_recvfrom(fdn, buffer, length, &ip, &port);
            }
#endif
            if (rc >= 0 && out) *out = (uint64_t)ip | ((uint64_t)port << 32);
            result = (uint64_t)rc;
            break;
        }

        case SYS_SHUTDOWN:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            result = (uint64_t)(int64_t)fd_sock_shutdown(fdn, (int)frame->x[1]);
            break;
        }

        case SYS_SOCKNAME:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            uint64_t* out = (uint64_t*)frame->x[2];
            if (!out || (from_user && !syscall_user_pointer_ok_write(out, sizeof(uint64_t)))) { result = (uint64_t)-14; break; }
            uint32_t ip = 0; uint16_t port = 0;
            int rc = fd_sock_name(fdn, frame->x[1] ? 1 : 0, &ip, &port);
            if (rc == 0) *out = (uint64_t)ip | ((uint64_t)port << 32);
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_SOCKETPAIR:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int* out = (int*)frame->x[1];
            if (!out || (from_user && !syscall_user_pointer_ok_write(out, 2U * sizeof(int)))) { result = (uint64_t)-14; break; }
            int pair[2] = {-1, -1};
            int rc = fd_socketpair((int)frame->x[0], pair);
            if (rc == 0) { out[0] = pair[0]; out[1] = pair[1]; }
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_FDGEN:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            result = (uint64_t)fd_poll_gen(fdn);
            break;
        }

        case SYS_SIGNALFD:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int64_t fdn = (int64_t)frame->x[0];
            if (fdn >= (int64_t)FD_MAX_DESCRIPTORS || fdn < -1) { result = (uint64_t)-9; break; }
            result = (uint64_t)(int64_t)fd_signalfd((int)fdn, (uint32_t)frame->x[1], (int)frame->x[2]);
            break;
        }

        case SYS_INOTIFY:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            if (frame->x[0] == 0) { result = (uint64_t)(int64_t)fd_inotify_init((int)frame->x[1]); break; }
            int fdn = frame->x[1] < FD_MAX_DESCRIPTORS ? (int)frame->x[1] : -1;
            if (frame->x[0] == 1)
            {
                char path[SYSCALL_PATH_MAX];
                if (copy_path((const char*)frame->x[2], path, from_user) != 0) { result = (uint64_t)-14; break; }
                result = (uint64_t)(int64_t)fd_inotify_add_watch(fdn, path, (uint32_t)frame->x[3], ucwd(from_user));
            }
            else if (frame->x[0] == 2) result = (uint64_t)(int64_t)fd_inotify_rm_watch(fdn, (int)frame->x[2]);
            else result = (uint64_t)-22;
            break;
        }

        case SYS_EVENTFD:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            result = (uint64_t)(int64_t)fd_eventfd(frame->x[0], (int)frame->x[1]);
            break;
        }

        case SYS_SOCKINFO:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            result = (uint64_t)(int64_t)(frame->x[1] == 0 ? fd_sock_error(fdn) : fd_sock_type(fdn));
            break;
        }

        case SYS_PIPE2:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int* out = (int*)frame->x[0];
            if (!out || (from_user && !syscall_user_pointer_ok_write(out, 2U * sizeof(int)))) { result = (uint64_t)-14; break; }
            int pr[2] = {-1, -1};
            int rc = fd_pipe(pr);
            if (rc == 0)
            {
                if (frame->x[1] & 0x800ULL) { (void)fd_set_nonblock(pr[0], 1); (void)fd_set_nonblock(pr[1], 1); }
                if (frame->x[1] & 0x1000ULL) { (void)fd_set_cloexec(pr[0], 1); (void)fd_set_cloexec(pr[1], 1); }
                out[0] = pr[0]; out[1] = pr[1];
            }
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_SENDMSG:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            const void* buffer = (const void*)frame->x[1];
            uint64_t length = frame->x[2];
            const int* fds = (const int*)frame->x[3];
            uint64_t nfds = frame->x[4];
            if (length > FD_IO_MAX || nfds > 8) { result = (uint64_t)-22; break; }
            if (length && (!buffer || (from_user && !syscall_user_pointer_ok(buffer, length)))) { result = (uint64_t)-14; break; }
            int local[8];
            if (nfds)
            {
                if (!fds || (from_user && !syscall_user_pointer_ok(fds, nfds * sizeof(int)))) { result = (uint64_t)-14; break; }
                for (uint64_t i = 0; i < nfds; ++i) local[i] = fds[i];
            }
            result = (uint64_t)fd_sendmsg(fdn, buffer, length, local, (int)nfds);
#ifndef HOST_TEST
            if (from_user && (int64_t)result == -32) { int me = user_current_pid(); if (me >= 0) (void)process_sig_raise(me, SIG_PIPE); }
            while (from_user && (int64_t)result == -11 && fd_is_blocking(fdn))
            {
                int b = block_step(from_user);
                if (b < 0) { result = (uint64_t)(int64_t)b; break; }
                result = (uint64_t)fd_sendmsg(fdn, buffer, length, local, (int)nfds);
            }
#endif
            break;
        }

        case SYS_RECVMSG:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            void* buffer = (void*)frame->x[1];
            uint64_t length = frame->x[2];
            int* fds = (int*)frame->x[3];
            uint64_t maxfds = frame->x[4] & 0xFFULL;
            int* nout = (int*)frame->x[5];
            if (length > FD_IO_MAX) length = FD_IO_MAX;
            if (length == 0 || !buffer || (from_user && !syscall_user_pointer_ok_write(buffer, length))) { result = (uint64_t)-14; break; }
            if (maxfds > 8) maxfds = 8;
            if (maxfds && (!fds || !nout || (from_user && (!syscall_user_pointer_ok_write(fds, maxfds * sizeof(int)) ||
                                                           !syscall_user_pointer_ok_write(nout, sizeof(int)))))) { result = (uint64_t)-14; break; }
            int local[8]; int got = 0;
            int64_t rc = fd_recvmsg(fdn, buffer, length, local, &got, (int)maxfds);
#ifndef HOST_TEST
            while (from_user && rc == -11 && fd_is_blocking(fdn))
            {
                int b = block_step(from_user);
                if (b < 0) { rc = b; break; }
                rc = fd_recvmsg(fdn, buffer, length, local, &got, (int)maxfds);
            }
#endif
            if (rc >= 0 && maxfds)
            {
                for (int i = 0; i < got; ++i) fds[i] = local[i];
                *nout = got;
            }
            else if (rc >= 0 && got > 0) { for (int i = 0; i < got; ++i) (void)fd_close(local[i]); }
            result = (uint64_t)rc;
            break;
        }

        case SYS_FUTEX:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
#ifdef HOST_TEST
            result = (uint64_t)-38;
#else
            /* futex(addr, op, val, timeout_ms | ~0, addr2, val3): Linux operation numbers, see futex.h */
            result = (uint64_t)futex_op(user_current_pid(), frame->x[0], (int)frame->x[1], frame->x[2], frame->x[3], frame->x[4], frame->x[5]);
#endif
            break;
        }

#ifndef HOST_TEST
        case SYS_THREAD_CREATE:
        {
            /* thread_create(stack_top, tls, clear_child_tid): 1:1 kernel thread in the caller's address space. The new thread
               resumes after this svc with x0 = 0 on the new stack; the caller gets the new thread id. */
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            uint64_t lim = process_rlimit_cur(me, PROC_RLIMIT_NPROC);
            if (lim != PROC_RLIM_INF && process_uid(me) != 0 && (uint64_t)process_thread_count(me) >= lim) { result = (uint64_t)-11; break; }
            int64_t tid = task_thread_create(frame, frame->x[0], frame->x[1], frame->x[2]);
            /* the id is stored in the thread's clear_child_tid word before the thread can run (the kernel lock is still held) */
            if (tid > 0 && frame->x[2] != 0) *(volatile uint32_t*)frame->x[2] = (uint32_t)tid;
            result = (uint64_t)tid;
            break;
        }

        case SYS_THREAD_EXIT:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            task_thread_die_code((int)frame->x[0]);          /* never returns */
            result = 0;
            break;
        }

        case SYS_GETTID:
            result = from_user ? thread_current_tid() : 0;
            break;

        case SYS_TGKILL:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            int tgid = (int)(int64_t)frame->x[0];
            if (tgid != me && process_uid(me) != 0 && process_uid(tgid) != process_uid(me)) { result = (uint64_t)-1; break; }
            result = (uint64_t)(int64_t)task_tgkill(tgid, (uint32_t)frame->x[1], (int)(int64_t)frame->x[2], me);
            break;
        }

        case SYS_ROBUST_LIST:
        {
            /* robust_list(head): the list a thread's exit walks to mark robust mutexes OWNER_DIED; 0 clears. */
            if (!from_user) { result = (uint64_t)-38; break; }
            if (frame->x[0] != 0 && ((frame->x[0] & 7ULL) != 0 || frame->x[0] < MMU_USER_BASE || frame->x[0] >= MMU_USER_LIMIT)) { result = (uint64_t)-14; break; }
            thread_set_robust(thread_current(), frame->x[0]);
            result = 0;
            break;
        }

        case SYS_SET_TID_ADDRESS:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            if (frame->x[0] != 0 && ((frame->x[0] & 3ULL) != 0 || !syscall_user_pointer_ok_write((void*)frame->x[0], 4))) { result = (uint64_t)-14; break; }
            thread_set_clear_tid(thread_current(), frame->x[0]);
            result = thread_current_tid();
            break;
        }
#endif

        case SYS_FSTAT:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            FsStat* out = (FsStat*)frame->x[1];
            if (!out || (from_user && !syscall_user_pointer_ok_write(out, sizeof(FsStat)))) { result = (uint64_t)-14; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            FsStat tmp;
            int rc = fd_fstat(fdn, &tmp);
            if (rc == 0) *out = tmp;
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_FS_CHOWN:
        {
            char path[SYSCALL_PATH_MAX];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0) { result = (uint64_t)-14; break; }
            if (from_user && process_uid(user_current_pid()) != 0) { result = (uint64_t)-1; break; }
            result = (uint64_t)(int64_t)fs_set_owner_path(path, ucwd(from_user), (uint32_t)frame->x[1], (uint32_t)frame->x[2]);
            break;
        }

        case SYS_FS_UTIME:
        {
            char path[SYSCALL_PATH_MAX];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0) { result = (uint64_t)-14; break; }
            result = (uint64_t)(int64_t)fs_set_mtime_path(path, ucwd(from_user), frame->x[1]);
            break;
        }

        case SYS_FTRUNCATE:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            result = (uint64_t)(int64_t)fd_ftruncate(fdn, frame->x[1]);
            break;
        }

        case SYS_FDATTR:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            char fpath[SYSCALL_PATH_MAX]; int fcwd = 0;
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            int rc = fd_file_path(fdn, fpath, (int)sizeof(fpath), &fcwd);
            if (rc != 0) { result = (uint64_t)(int64_t)rc; break; }
            if (frame->x[1] == 0)
            {
                if (frame->x[2] > 0777ULL) { result = (uint64_t)-22; break; }
                rc = fs_set_mode_path(fpath, fcwd, (uint32_t)frame->x[2]);
            }
            else if (frame->x[1] == 1)
            {
                if (from_user && process_uid(user_current_pid()) != 0) { result = (uint64_t)-1; break; }
                rc = fs_set_owner_path(fpath, fcwd, (uint32_t)frame->x[2], (uint32_t)frame->x[3]);
            }
            else if (frame->x[1] == 2) rc = fs_set_mtime_path(fpath, fcwd, frame->x[2]);
            else rc = -22;
            result = (uint64_t)(int64_t)(rc > 0 ? 0 : rc);
            break;
        }

        case SYS_FLOCK:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            int op = (int)frame->x[1];
            int rc = fd_flock(fdn, op & ~4);
#ifndef HOST_TEST
            while (from_user && rc == -11 && !(op & 4))
            {
                int b = block_step(from_user);
                if (b < 0) { rc = b; break; }
                rc = fd_flock(fdn, op & ~4);
            }
#endif
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_FSYNC:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int fdn = frame->x[0] < FD_MAX_DESCRIPTORS ? (int)frame->x[0] : -1;
            FsStat tmp;
            if (frame->x[0] == ~0ULL) { int sr = fs_sync(); result = (uint64_t)(int64_t)(sr > 0 ? 0 : sr); break; }   /* sync(): whole filesystem */
            int rc = fd_fstat(fdn, &tmp);
            if (rc == 0) rc = (tmp.type == 0 || tmp.type == 1) ? fs_sync() : -22;
            result = (uint64_t)(int64_t)(rc > 0 ? 0 : rc);
            break;
        }

        case SYS_GETRANDOM:
        {
            uint8_t* buf = (uint8_t*)frame->x[0];
            uint64_t len = frame->x[1];
            if (len > SYSCALL_IO_MAX) len = SYSCALL_IO_MAX;
            if (len == 0) { result = 0; break; }
            if (!buf || (from_user && !syscall_user_pointer_ok_write(buf, len))) { result = (uint64_t)-14; break; }
            tls_random(buf, (uint32_t)len);
            result = len;
            break;
        }

        case SYS_TIMERFD:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            if (frame->x[0] == 0) { result = (uint64_t)(int64_t)fd_timerfd_create((int)frame->x[1]); break; }
            int fdn = frame->x[1] < FD_MAX_DESCRIPTORS ? (int)frame->x[1] : -1;
            if (frame->x[0] == 1)
            {
                uint64_t* old = (uint64_t*)frame->x[4];
                if (old && from_user && !syscall_user_pointer_ok_write(old, 16)) { result = (uint64_t)-14; break; }
                uint64_t o[2] = {0, 0};
                int rc = fd_timerfd_settime(fdn, frame->x[2], frame->x[3], &o[0]);
                if (rc == 0 && old) { old[0] = o[0]; old[1] = o[1]; }
                result = (uint64_t)(int64_t)rc;
            }
            else if (frame->x[0] == 2)
            {
                uint64_t* out = (uint64_t*)frame->x[2];
                if (!out || (from_user && !syscall_user_pointer_ok_write(out, 16))) { result = (uint64_t)-14; break; }
                uint64_t o[2];
                int rc = fd_timerfd_gettime(fdn, o);
                if (rc == 0) { out[0] = o[0]; out[1] = o[1]; }
                result = (uint64_t)(int64_t)rc;
            }
            else result = (uint64_t)-22;
            break;
        }

        case SYS_GETPW:
        {
            uint8_t* out = (uint8_t*)frame->x[1];
            if (!out || (from_user && !syscall_user_pointer_ok_write(out, 24))) { result = (uint64_t)-14; break; }
#ifdef HOST_TEST
            result = (uint64_t)-2;
#else
            char nm[16]; uint32_t u = 0, g = 0;
            if (security_account_at((int)frame->x[0], nm, &u, &g) != 0) { result = (uint64_t)-2; break; }
            for (int i = 0; i < 16; ++i) out[i] = (uint8_t)nm[i];
            *(uint32_t*)(out + 16) = u; *(uint32_t*)(out + 20) = g;
            result = 0;
#endif
            break;
        }

        case SYS_CHDIR:
        {
            char path[SYSCALL_PATH_MAX];
            if (!from_user) { result = (uint64_t)-38; break; }
            if (copy_path((const char*)frame->x[0], path, from_user) != 0) { result = (uint64_t)-14; break; }
            int id = fs_resolve(path, ucwd(from_user));
            if (id < 0) { result = (uint64_t)(int64_t)(id == -40 ? -40 : -2); break; }
            if (fs_get_type(id) != FS_DIR) { result = (uint64_t)-20; break; }
            if (fs_check_access(id, 1) != 0) { result = (uint64_t)-13; break; }
            result = (uint64_t)(int64_t)process_set_cwd(user_current_pid(), id);
            break;
        }

        case SYS_GETCWD:
        {
            char tmp[256];
            char* out = (char*)frame->x[0]; uint64_t cap = frame->x[1];
            if (out == 0 || cap < 2 || (from_user && !syscall_user_pointer_ok_write(out, cap))) { result = (uint64_t)-14; break; }
            vfs_path_of(ucwd(from_user), tmp, (int)sizeof(tmp));
            int l = 0; while (tmp[l]) ++l;
            if ((uint64_t)l + 1 > cap) { result = (uint64_t)-34; break; }
            for (int i = 0; i <= l; ++i) out[i] = tmp[i];
            result = (uint64_t)l;
            break;
        }

        case SYS_UMASK:
        {
            if (!from_user) { result = 022; break; }
            int me = user_current_pid();
            uint32_t old = process_umask(me);
            if (frame->x[0] != ~0ULL) (void)process_set_umask(me, (uint32_t)frame->x[0]);
            result = old;
            break;
        }

        case SYS_SYSINFO:
        {
            uint64_t* out = (uint64_t*)frame->x[0];
            if (!out || (from_user && !syscall_user_pointer_ok_write(out, 40))) { result = (uint64_t)-14; break; }
#ifdef HOST_TEST
            out[0] = 32768; out[1] = 16384; out[2] = 1; out[3] = timer_millis(); out[4] = 0;
#else
            PageStats ps; page_alloc_get_stats(&ps);
            out[0] = ps.total_pages; out[1] = ps.free_pages; out[2] = smp_sched_on ? smp_online_cpu_count() : 1U; out[3] = timer_millis(); out[4] = smp_cpu_id_fast();
#endif
            result = 0;
            break;
        }

        case SYS_RLIMIT:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            int res = (int)frame->x[1];
            if (frame->x[0] == 0)
            {
                uint64_t* out = (uint64_t*)frame->x[4];
                if (!out || !syscall_user_pointer_ok_write(out, 16)) { result = (uint64_t)-14; break; }
                uint64_t c = 0, m = 0;
                int rc = process_rlimit_get(me, res, &c, &m);
                if (rc == 0) { out[0] = c; out[1] = m; }
                result = (uint64_t)(int64_t)rc;
            }
            else
            {
                int rc = process_rlimit_set(me, res, frame->x[2], frame->x[3], process_uid(me) == 0);
                result = (uint64_t)(int64_t)(rc == -1 ? -1 : rc);          /* -1 = EPERM, -22 = EINVAL */
            }
            break;
        }

        case SYS_AFFINITY:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            int target = (int)frame->x[1] == 0 ? me : (int)frame->x[1];
            if (!process_is_user(target)) { result = (uint64_t)-3; break; }            /* ESRCH */
#ifdef HOST_TEST
            uint32_t all = 1U;
            if (frame->x[0] == 0) { result = all; break; }
            if (target != me && process_uid(me) != 0 && process_uid(me) != process_uid(target)) { result = (uint64_t)-1; break; }
            result = (frame->x[2] & all) ? 0 : (uint64_t)-22;
            break;
#else
            uint64_t all = thread_online_mask();
            if (frame->x[0] == 0)
            {
                int th = thread_group_next(target, -1);
                uint64_t m = th >= 0 ? thread_get_affinity(th) : 0;
                result = m ? (m & all) : all;
                break;
            }
            if (target != me && process_uid(me) != 0 && process_uid(me) != process_uid(target)) { result = (uint64_t)-1; break; }   /* EPERM */
            uint64_t want = frame->x[2] & all;
            if (want == 0) { result = (uint64_t)-22; break; }
            for (int th = thread_group_next(target, -1); th >= 0; th = thread_group_next(target, th))
                (void)thread_set_affinity(th, want == all ? all : want);
            result = 0;
            break;
#endif
        }

#ifndef HOST_TEST
        case SYS_SCHED:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            uint64_t op = frame->x[0];
            if (op == SCHED_OP_PRIO_MIN || op == SCHED_OP_PRIO_MAX)
            {
                int pol = (int)frame->x[2];
                if (sched_policy_is_rt(pol)) result = (uint64_t)(op == SCHED_OP_PRIO_MIN ? SCHED_RT_MIN : SCHED_RT_MAX);
                else if (pol == SCHED_OTHER || pol == SCHED_BATCH || pol == SCHED_IDLE) result = 0;
                else result = (uint64_t)-22;
                break;
            }
            if (op == SCHED_OP_RR_INTERVAL) { result = (uint64_t)SCHED_RR_QUANTUM_TICKS * (SCHED_TICK_NS / 1000000ULL); break; }
            int th = frame->x[1] == 0 ? thread_current() : thread_find_tid((uint32_t)frame->x[1]);
            int tp = th >= 0 ? thread_pid(th) : -1;
            if (tp < 0 || !process_is_user(tp)) { result = (uint64_t)-3; break; }     /* ESRCH */
            int is_root = process_uid(me) == 0;
            int may_change = tp == me || is_root || process_uid(me) == process_uid(tp);
            int pol = 0, prio = 0, nice = 0;
            (void)thread_get_sched(th, &pol, &prio, &nice);
            switch (op)
            {
                case SCHED_OP_GETSCHED: result = (uint64_t)pol | ((uint64_t)prio << 8) | ((uint64_t)(nice + 20) << 16); break;
                case SCHED_OP_GETNICE: result = (uint64_t)(nice + 20); break;
                case SCHED_OP_GETAFFINITY:
                {
                    uint64_t m = thread_get_affinity(th), all = thread_online_mask();
                    result = m ? (m & all) : all;
                    break;
                }
                case SCHED_OP_INFO:
                {
                    uint64_t* out = (uint64_t*)frame->x[2];
                    if (!out || !syscall_user_pointer_ok_write(out, 64)) { result = (uint64_t)-14; break; }
                    out[0] = (uint64_t)(int64_t)thread_cpu_of(th); out[1] = thread_run_ticks_of(th); out[2] = thread_run_count_of(th);
                    out[3] = (uint64_t)pol; out[4] = (uint64_t)prio; out[5] = (uint64_t)(int64_t)nice;
                    out[6] = thread_get_affinity(th); out[7] = (uint64_t)thread_effective_prio(th);
                    result = 0;
                    break;
                }
                case SCHED_OP_SETSCHED:
                {
                    if (!may_change) { result = (uint64_t)-1; break; }
                    int npol = (int)(int64_t)frame->x[2], nprio = (int)(int64_t)frame->x[3];
                    if (sched_policy_is_rt(npol) && !is_root) { result = (uint64_t)-1; break; }          /* EPERM */
                    if (pol != npol && sched_policy_is_rt(pol) && !is_root) { result = (uint64_t)-1; break; }   /* a user cannot undo root's real-time grant */
                    result = (uint64_t)(int64_t)thread_set_sched(th, npol, sched_policy_is_rt(npol) ? nprio : 0, nice);
                    break;
                }
                case SCHED_OP_SETNICE:
                {
                    if (!may_change) { result = (uint64_t)-1; break; }
                    int nn = (int)(int64_t)frame->x[2];
                    if (nn < SCHED_NICE_MIN) nn = SCHED_NICE_MIN;
                    if (nn > SCHED_NICE_MAX) nn = SCHED_NICE_MAX;
                    if (nn < nice && !is_root) { result = (uint64_t)-13; break; }                        /* EACCES: only root may raise priority */
                    if (sched_policy_is_rt(pol)) { result = 0; break; }                                    /* applies once the thread is time-shared again */
                    result = (uint64_t)(int64_t)thread_set_sched(th, pol, 0, nn);
                    break;
                }
                case SCHED_OP_SETAFFINITY:
                case SCHED_OP_SETAFFINITY_PROCESS:
                {
                    if (!may_change) { result = (uint64_t)-1; break; }
                    uint64_t all = thread_online_mask(), want = frame->x[2] & all;
                    if (want == 0) { result = (uint64_t)-22; break; }
                    if (op == SCHED_OP_SETAFFINITY) result = (uint64_t)(int64_t)thread_set_affinity(th, want);
                    else
                    {
                        for (int t2 = thread_group_next(tp, -1); t2 >= 0; t2 = thread_group_next(tp, t2)) (void)thread_set_affinity(t2, want);
                        result = 0;
                    }
                    break;
                }
                default: result = (uint64_t)-22; break;
            }
            break;
        }
#endif

        case SYS_RUSAGE:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            uint64_t* out = (uint64_t*)frame->x[1];
            if (!out || !syscall_user_pointer_ok_write(out, 32)) { result = (uint64_t)-14; break; }
            uint64_t v[4] = {0, 0, 0, 0};
            int rc = process_rusage(user_current_pid(), frame->x[0] != 0, v);
            if (rc == 0) { for (int i = 0; i < 4; ++i) out[i] = v[i]; }
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_TTY:
        {
            uint64_t op = frame->x[0];
            void* ptr = (void*)frame->x[1];
            if (op == 0 || op == 1)
            {
                if (!ptr || (from_user && !(op == 0 ? syscall_user_pointer_ok_write(ptr, sizeof(TtyTermios)) : syscall_user_pointer_ok(ptr, sizeof(TtyTermios))))) { result = (uint64_t)-14; break; }
                if (op == 0) { TtyTermios tmp; (void)tty_get(&tmp); *(TtyTermios*)ptr = tmp; result = 0; }
                else { TtyTermios tmp = *(const TtyTermios*)ptr; result = (uint64_t)(int64_t)tty_set(user_current_pid(), &tmp, (int)frame->x[2]); }
            }
            else if (op == 2)
            {
                if (!ptr || (from_user && !syscall_user_pointer_ok_write(ptr, 8))) { result = (uint64_t)-14; break; }
                uint16_t ws[4]; tty_winsize(ws); for (int i = 0; i < 4; ++i) ((uint16_t*)ptr)[i] = ws[i]; result = 0;
            }
            else result = (uint64_t)-22;
            break;
        }

        case SYS_POLL:
        {
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            uint64_t nfds = frame->x[1];
            int64_t timeout = (int64_t)frame->x[2];
            PollFdK* user = (PollFdK*)frame->x[0];
            if (nfds > SYS_POLL_MAX) { result = (uint64_t)-22; break; }
            if (nfds && (!user || (from_user && !syscall_user_pointer_ok_write(user, nfds * sizeof(PollFdK))))) { result = (uint64_t)-14; break; }
            PollFdK local_stack[SYS_POLL_STACK];
            PollFdK* local = local_stack;
            PollFdK* local_heap = 0;
            if (nfds > SYS_POLL_STACK)
            {
#ifdef HOST_TEST
                local_heap = (PollFdK*)malloc((size_t)(nfds * sizeof(PollFdK)));
#else
                local_heap = (PollFdK*)kmalloc(nfds * sizeof(PollFdK));
#endif
                if (!local_heap) { result = (uint64_t)-12; break; }
                local = local_heap;
            }
            for (uint64_t i = 0; i < nfds; ++i) local[i] = user[i];
            int count = 0;
#ifndef HOST_TEST
            uint64_t start = timer_millis();
#endif
            for (;;)
            {
                count = 0;
                for (uint64_t i = 0; i < nfds; ++i)
                {
                    local[i].revents = 0;
                    if (local[i].fd < 0) continue;
                    int ev = local[i].events;
                    if (ev & 0x40) ev |= 1;
                    if (ev & 0x100) ev |= 4;
                    int m = local[i].fd < FD_MAX_DESCRIPTORS ? fd_poll_mask(local[i].fd) : 32;
                    int r = m & (ev | 8 | 16 | 32);
                    local[i].revents = (short)r;
                    if (r) ++count;
                }
                if (count > 0 || timeout == 0) break;
#ifdef HOST_TEST
                break;
#else
                if (timeout > 0 && timer_millis() - start >= (uint64_t)timeout) break;
                int b = block_step(from_user);
                if (b < 0) { count = b; break; }
#endif
            }
            if (count >= 0) for (uint64_t i = 0; i < nfds; ++i) user[i].revents = local[i].revents;
            if (local_heap)
            {
#ifdef HOST_TEST
                free(local_heap);
#else
                kfree(local_heap);
#endif
            }
            result = (uint64_t)(int64_t)count;
            break;
        }

#ifndef HOST_TEST
        case SYS_SIGACTION:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            int sig = (int)(int64_t)frame->x[0];
            if (sig <= 0 || sig >= 32 || sig == 9 || sig == 19) { result = (uint64_t)-22; break; }
            if (frame->x[1] == ~0ULL) { result = process_sig_handler(me, sig, 0, 0); break; }   /* query */
            uint64_t h = frame->x[1];
            if (h > 1 && (h < MMU_USER_BASE || h >= MMU_USER_LIMIT)) { result = (uint64_t)-14; break; }
            uint64_t old = 0;
            int rc = process_sig_set_action(me, sig, h, (uint32_t)frame->x[3], (uint32_t)(frame->x[3] >> 32), frame->x[2], &old);
            result = rc == 0 ? old : (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_SIGPROCMASK:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            uint32_t cur = task_sig_mask(), set = (uint32_t)frame->x[1] & ~(1U << 16);   /* 16 is the kernel's thread-cancellation signal */
            switch (frame->x[0])
            {
                case 0: task_sig_set_mask(cur | set); break;
                case 1: task_sig_set_mask(cur & ~set); break;
                case 2: task_sig_set_mask(set); break;
                case 3: break;
                default: result = (uint64_t)-22; break;
            }
            if (frame->x[0] > 3) break;
            result = cur;
            break;
        }

        case SYS_SIGRETURN:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int rc = task_sigreturn(frame);
            if (rc == 0) return;               /* frame now holds the interrupted context */
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_ALARM_MS:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            result = process_alarm_set(user_current_pid(), frame->x[0], timer_millis());
#ifndef HOST_TEST
            task_alarm_poke(user_current_pid());
#endif
            break;
        }

        case SYS_PAUSE:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            for (;;)
            {
                process_alarm_check(me, timer_millis());
                if (task_sig_interrupts(me)) break;
                thread_wait_ms(2);
            }
            result = (uint64_t)-4;
            break;
        }

        case SYS_SIGPENDING:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            result = task_sig_pending_raw(me) & task_sig_mask();
            break;
        }

        case SYS_FORK:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            {
                int me = user_current_pid();
                uint64_t lim = process_rlimit_cur(me, PROC_RLIMIT_NPROC);
                if (lim != PROC_RLIM_INF && process_uid(me) != 0)
                {
                    uint64_t mine = 0;
                    for (int s = 0, sc = process_slot_count(); s < sc; ++s) { int q = process_pid_at(s); if (q >= 0 && process_is_user(q) && process_get_state(q) != PROCESS_ZOMBIE && process_uid(q) == process_uid(me)) ++mine; }
                    if (mine >= lim) { result = (uint64_t)-11; break; }       /* EAGAIN */
                }
            }
            result = (uint64_t)(int64_t)task_fork(frame);
            break;
        }

        case SYS_EXEC:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            char path[SYSCALL_PATH_MAX];
            char args[PROCESS_ARGS_SIZE];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0) { result = (uint64_t)-14; break; }
            exec_path_fix(from_user, path);
            args[0] = '\0';
            if (frame->x[1] != 0)
            {
                int ok = 0;
                for (int i = 0; i < PROCESS_ARGS_SIZE; ++i)
                {
                    if (!syscall_user_pointer_ok((const char*)frame->x[1] + i, 1)) break;
                    args[i] = ((const char*)frame->x[1])[i];
                    if (args[i] == '\0') { ok = 1; break; }
                }
                if (!ok) { result = (uint64_t)-14; break; }
            }
            int rc = task_exec(frame, path, args);
            if (rc == 0) return;               /* frame now describes the fresh image */
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_WAITPID:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int* status_ptr = (int*)frame->x[1];
            if (status_ptr && !syscall_user_pointer_ok_write(status_ptr, sizeof(int))) { result = (uint64_t)-14; break; }
            int st = 0;
            int rc = task_wait(user_current_pid(), (int)(int64_t)frame->x[0], &st, (int)frame->x[2]);
            if (rc > 0 && status_ptr) *status_ptr = st;
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_GETPPID:
        {
            int me = from_user ? user_current_pid() : scheduler_current_pid();
            result = (uint64_t)(int64_t)process_parent(me);
            break;
        }

        case SYS_KILL:
        {
            int me = from_user ? user_current_pid() : -1;
            int target = (int)(int64_t)frame->x[0];
            /* Privilege separation: an unprivileged process may only signal its own
               processes (same uid) — root may signal anyone. */
            if (from_user && me >= 0 && process_uid(me) != 0 &&
                process_uid(target) != process_uid(me))
            {
                result = (uint64_t)-1;
                break;
            }
            result = (uint64_t)(int64_t)task_kill_info(target, (int)(int64_t)frame->x[1], me >= 0 ? me : 0, 0, 0);
            break;
        }

        case SYS_SIGQUEUE:
        {
            int me = from_user ? user_current_pid() : -1;
            int target = (int)(int64_t)frame->x[0];
            if (from_user && me >= 0 && process_uid(me) != 0 && process_uid(target) != process_uid(me)) { result = (uint64_t)-1; break; }
            result = (uint64_t)(int64_t)task_kill_info(target, (int)(int64_t)frame->x[1], me >= 0 ? me : 0, -1 /* SI_QUEUE */, frame->x[2]);
            break;
        }

        case SYS_SIGALTSTACK:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            struct StackT { uint64_t sp; int32_t flags; int32_t pad; uint64_t size; };
            uint64_t osp = 0, osz = 0; thread_altstack_get(thread_current(), &osp, &osz);
            if (frame->x[1] != 0)
            {
                if (!syscall_user_pointer_ok_write((void*)frame->x[1], sizeof(StackT))) { result = (uint64_t)-14; break; }
                StackT* o = (StackT*)frame->x[1]; o->sp = osp; o->size = osz; o->flags = osp ? 0 : 2 /* SS_DISABLE */; o->pad = 0;
            }
            if (frame->x[0] != 0)
            {
                if (!syscall_user_pointer_ok((const void*)frame->x[0], sizeof(StackT))) { result = (uint64_t)-14; break; }
                const StackT* n = (const StackT*)frame->x[0];
                if (n->flags & 2) thread_altstack_set(thread_current(), 0, 0);
                else if (n->size < 2048 || n->sp < MMU_USER_BASE || n->sp + n->size > MMU_USER_LIMIT) { result = (uint64_t)-22; break; }
                else thread_altstack_set(thread_current(), n->sp, n->size);
            }
            result = 0;
            break;
        }

        case SYS_SIGWAIT:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            uint32_t set = (uint32_t)frame->x[0] & ~1U;
            uint64_t tmo = frame->x[1];
            uint64_t deadline = tmo == ~0ULL ? ~0ULL : timer_millis() + tmo;
            struct Info { int32_t signo, err, code, pid; uint64_t value; uint64_t addr; };
            int got = 0;
            for (;;)
            {
                process_alarm_check(me, timer_millis());
                got = task_sig_take_set(me, set);
                if (got) break;
                if (thread_is_dying(thread_current()) || (task_sig_pending(me) & ~set & ~((1U << SIG_CHLD) | (1U << SIG_CONT))) != 0) { result = (uint64_t)-4; break; }
                if (deadline != ~0ULL && timer_millis() >= deadline) { result = (uint64_t)-11; break; }
                thread_wait_ms(2);
            }
            if (!got) break;
            if (frame->x[2] != 0 && syscall_user_pointer_ok_write((void*)frame->x[2], sizeof(Info)))
            {
                Info* o = (Info*)frame->x[2]; int sender = 0, code = 0; uint64_t value = 0;
                (void)process_sig_info_get(me, got, &sender, &code, &value);
                o->signo = got; o->err = 0; o->code = code; o->pid = sender; o->value = value; o->addr = 0;
            }
            result = (uint64_t)got;
            break;
        }

        case SYS_HTTP_GET:
        {
            /* x0 url, x1 buf, x2 cap, x3 flags (bit0 insecure), x4 cacert path or 0 */
            if (!from_user) { result = (uint64_t)-38; break; }
            char url[256]; char ca[SYSCALL_PATH_MAX]; int ok = 1;
            for (uint64_t i = 0; ok; ++i)
            {
                if (i >= sizeof(url) || !frame->x[0] || !syscall_user_pointer_ok((const char*)(frame->x[0] + i), 1)) { ok = 0; break; }
                url[i] = ((const char*)frame->x[0])[i]; if (!url[i]) break;
            }
            if (ok && frame->x[4] && copy_path((const char*)frame->x[4], ca, from_user) != 0) ok = 0;
            if (!ok) { result = (uint64_t)-14; break; }
            if (!frame->x[1] || frame->x[2] == 0 || frame->x[2] > 1048576ULL || !syscall_user_pointer_ok_write((void*)frame->x[1], frame->x[2])) { result = (uint64_t)-14; break; }
            result = (uint64_t)(int64_t)net_http_get_url(url, (int)(frame->x[3] & 1U), frame->x[4] ? ca : 0, (uint8_t*)frame->x[1], (uint32_t)frame->x[2]);
            break;
        }

        case SYS_ED25519:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            uint64_t op = frame->x[0];
            if (op == 3) { result = (uint64_t)random_ready(); break; }
            uint64_t a[4];
            if (op > 2 || !syscall_user_pointer_ok((const void*)frame->x[1], sizeof(a))) { result = (uint64_t)-14; break; }
            for (int i = 0; i < 4; ++i) a[i] = ((const uint64_t*)frame->x[1])[i];
            if (!syscall_user_pointer_ok((const void*)a[0], 32) || a[2] > (16ULL << 20) ||
                (op != 0 && a[2] && !syscall_user_pointer_ok((const void*)a[1], a[2])) ||
                (op < 2 && !syscall_user_pointer_ok_write((void*)a[3], op == 0 ? 32 : 64)) ||
                (op == 2 && !syscall_user_pointer_ok((const void*)a[3], 64))) { result = (uint64_t)-14; break; }
            if (op == 0) { uint8_t pub[32]; int rc = ed25519_pubkey((const uint8_t*)a[0], pub); for (int i = 0; i < 32; ++i) ((uint8_t*)a[3])[i] = pub[i]; result = (uint64_t)(int64_t)rc; }
            else if (op == 1) { uint8_t sg[64]; int rc = ed25519_sign((const uint8_t*)a[0], (const uint8_t*)a[1], a[2], sg); for (int i = 0; i < 64; ++i) ((uint8_t*)a[3])[i] = sg[i]; result = (uint64_t)(int64_t)rc; }
            else result = (uint64_t)(int64_t)ed25519_verify((const uint8_t*)a[0], (const uint8_t*)a[1], a[2], (const uint8_t*)a[3]);
            break;
        }

        case SYS_SHA256:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            if (frame->x[1] > 0x40000000ULL || (frame->x[1] && !syscall_user_pointer_ok((const void*)frame->x[0], frame->x[1])) ||
                !frame->x[2] || !syscall_user_pointer_ok_write((void*)frame->x[2], 32)) { result = (uint64_t)-14; break; }
            uint8_t dg[32]; sha256((const void*)frame->x[0], frame->x[1], dg);
            for (int i = 0; i < 32; ++i) ((uint8_t*)frame->x[2])[i] = dg[i];
            result = 0;
            break;
        }

        case SYS_SETITIMER:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            if (frame->x[0] == ~0ULL)
            {   /* query: remaining ms in the result, interval ms stored at *x1 when given */
                uint64_t iv = 0;
                result = process_itimer_get(user_current_pid(), timer_millis(), &iv);
                if (frame->x[1] && syscall_user_pointer_ok_write((void*)frame->x[1], 8)) *(uint64_t*)frame->x[1] = iv;
                break;
            }
            result = process_itimer_set(user_current_pid(), frame->x[0], frame->x[1], timer_millis());
#ifndef HOST_TEST
            task_alarm_poke(user_current_pid());
#endif
            break;
        }

        case SYS_YIELD:
            thread_yield();
            result = 0;
            break;

        case SYS_BRK:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            uint64_t out = 0;
            {
                int me = user_current_pid();
                uint64_t lim = process_rlimit_cur(me, PROC_RLIMIT_AS), ld = process_rlimit_cur(me, PROC_RLIMIT_DATA);
                if (ld < lim) lim = ld;
                uint64_t curbrk = 0;
                if (lim != PROC_RLIM_INF && frame->x[0] != 0 && mmu_user_brk(me, 0, &curbrk) == 0 && frame->x[0] > curbrk &&
                    mmu_user_vsize(me) + (frame->x[0] - curbrk) > lim)
                { result = (uint64_t)(int64_t)-12; break; }
            }
            int rc = mmu_user_brk(user_current_pid(), frame->x[0], &out);
            result = rc == 0 ? out : (uint64_t)(int64_t)-12;
            break;
        }

        case SYS_MMAP:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            uint64_t length = frame->x[0];
            uint32_t prot = (uint32_t)frame->x[1];
            int64_t fdn = (int64_t)frame->x[2];
            uint64_t off = frame->x[3];
            if (length == 0 || length > MMAP_MAX_BYTES || (fdn >= 0 && length > MMAP_FILE_MAX_BYTES)) { result = (uint64_t)-22; break; }
            if (!as_limit_ok(me, length)) { result = (uint64_t)-12; break; }
            uint64_t base = 0;
            uint32_t map_prot = (fdn >= 0) ? (prot | MMU_USER_WRITE) & ~MMU_USER_EXEC : prot;
            int rc = mmu_user_mmap(me, length, map_prot, &base);
            if (rc != 0) { result = (uint64_t)-12; break; }
            if (fdn >= 0)
            {
                /* Private file mapping: copy the requested window into fresh pages. */
                if (select_fd_owner(from_user) != 0) { (void)mmu_user_munmap(me, base, length); result = (uint64_t)-24; break; }
                int64_t cur = fd_seek((int)fdn, 0, 1);
                if (cur < 0 || fd_seek((int)fdn, (int64_t)off, 0) < 0)
                { (void)mmu_user_munmap(me, base, length); result = (uint64_t)-9; break; }
                uint64_t done = 0;
                while (done < length)
                {
                    uint64_t chunk = length - done > 1024 ? 1024 : length - done;
                    if (!syscall_user_pointer_ok_write((void*)(base + done), chunk)) break;
                    int64_t n = fd_read((int)fdn, (void*)(base + done), chunk);
                    if (n <= 0) break;
                    done += (uint64_t)n;
                }
                (void)fd_seek((int)fdn, cur, 0);
                if ((prot & MMU_USER_WRITE) == 0) { /* read-only request: harmless, pages stay private */ }
            }
            result = base;
            break;
        }

        case SYS_MMAPX:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            int me = user_current_pid();
            uint64_t length = frame->x[0];
            uint32_t prot = (uint32_t)frame->x[1];
            int64_t fdn = (int64_t)frame->x[2];
            uint64_t off = frame->x[3] & 0xFFFFFFFFULL;
            uint32_t mflags = (uint32_t)(frame->x[3] >> 32);
            if (mflags & MAP_FIXED_FLAG) { result = (uint64_t)-22; break; }          /* MAP_FIXED is not supported */
            if (length == 0 || length > MMAP_MAX_BYTES || prot == 0 || (prot & ~7U) != 0) { result = (uint64_t)-22; break; }
            if (fdn >= 0 && !(mflags & MAP_ANON_FLAG) && length > MMAP_FILE_MAX_BYTES) { result = (uint64_t)-22; break; }
            if ((mflags & MAP_SHARED_FLAG) != 0 && (mflags & MAP_PRIVATE_FLAG) != 0) { result = (uint64_t)-22; break; }
            if (!as_limit_ok(me, length)) { result = (uint64_t)-12; break; }
            if ((mflags & MAP_SHARED_FLAG) == 0)
            {
                /* private: same as the legacy mapping call */
                uint32_t map_prot = (fdn >= 0 && !(mflags & MAP_ANON_FLAG)) ? (prot | MMU_USER_WRITE) & ~MMU_USER_EXEC : prot;
                uint64_t base = 0;
                if (mmu_user_mmap(me, length, map_prot, &base) != 0) { result = (uint64_t)-12; break; }
                if (fdn >= 0 && !(mflags & MAP_ANON_FLAG))
                {
                    if (select_fd_owner(from_user) != 0) { (void)mmu_user_munmap(me, base, length); result = (uint64_t)-24; break; }
                    int64_t cur = fd_seek((int)fdn, 0, 1);
                    if (cur < 0 || fd_seek((int)fdn, (int64_t)off, 0) < 0) { (void)mmu_user_munmap(me, base, length); result = (uint64_t)-9; break; }
                    uint64_t done = 0;
                    while (done < length)
                    {
                        uint64_t chunk = length - done > 1024 ? 1024 : length - done;
                        if (!syscall_user_pointer_ok_write((void*)(base + done), chunk)) break;
                        int64_t n = fd_read((int)fdn, (void*)(base + done), chunk);
                        if (n <= 0) break;
                        done += (uint64_t)n;
                    }
                    (void)fd_seek((int)fdn, cur, 0);
                }
                result = base;
                break;
            }
            if (!(mflags & MAP_ANON_FLAG) && fdn < 0) { result = (uint64_t)-9; break; }
            if (select_fd_owner(from_user) != 0) { result = (uint64_t)-24; break; }
            int64_t r = mapping_mmap_shared(me, length, prot, (mflags & MAP_ANON_FLAG) ? -1 : (int)fdn, off);
            result = (uint64_t)r;
            break;
        }

        case SYS_MSYNC:
            result = from_user ? (uint64_t)(int64_t)mapping_msync(user_current_pid(), frame->x[0], frame->x[1]) : (uint64_t)-38;
            break;

        case SYS_MUNMAP:
            if (!from_user) { result = (uint64_t)-38; break; }
            (void)mapping_munmap(user_current_pid(), frame->x[0], frame->x[1]);
            result = (uint64_t)(int64_t)mmu_user_munmap(user_current_pid(), frame->x[0], frame->x[1]);
            mapping_gc();
            break;

        case SYS_MPROTECT:
            result = from_user ? (uint64_t)(int64_t)mmu_user_mprotect(user_current_pid(), frame->x[0], frame->x[1], (uint32_t)frame->x[2]) : (uint64_t)-38;
            break;

        case SYS_GETUID:
        {
            int cp = user_current_pid();
            result = from_user ? ((uint64_t)process_uid(cp) | ((uint64_t)process_gid(cp) << 32)) : 0;
            break;
        }

        case SYS_SETUID:
        {
            int cp = user_current_pid();
            if (!from_user) { result = (uint64_t)-38; break; }
            if (process_uid(cp) != 0) { result = (uint64_t)-1; break; }   /* EPERM: only root */
            (void)process_set_creds(cp, (uint32_t)frame->x[0], (uint32_t)frame->x[1]);
            fs_set_credentials((uint32_t)frame->x[0], (uint32_t)frame->x[1]);
            result = 0;
            break;
        }

        case SYS_SPAWN:
        case SYS_SPAWN_FD:
        {
            if (!from_user) { result = (uint64_t)-38; break; }
            char path[SYSCALL_PATH_MAX];
            char args[PROCESS_ARGS_SIZE];
            if (copy_path((const char*)frame->x[0], path, from_user) != 0) { result = (uint64_t)-14; break; }
            exec_path_fix(from_user, path);
            args[0] = '\0';
            if (frame->x[1] != 0)
            {
                int ok = 0;
                for (int i = 0; i < PROCESS_ARGS_SIZE; ++i)
                {
                    if (!syscall_user_pointer_ok((const char*)frame->x[1] + i, 1)) break;
                    args[i] = ((const char*)frame->x[1])[i];
                    if (args[i] == '\0') { ok = 1; break; }
                }
                if (!ok) { result = (uint64_t)-14; break; }
            }
            int me = user_current_pid();
            int in_fd = -1, out_fd = -1, bg = 0;
            if (number == SYS_SPAWN_FD) { in_fd = (int)(int64_t)frame->x[2]; out_fd = (int)(int64_t)frame->x[3]; }
            else bg = (int)(frame->x[2] & 1);
            int rc = task_spawn(path, args, me, bg, in_fd, out_fd);
            (void)mmu_user_space_activate(me);
            (void)select_fd_owner(from_user);
            result = (uint64_t)(int64_t)rc;
            break;
        }

        case SYS_PROCINFO:
        {
            ProcInfo* out = (ProcInfo*)frame->x[1];
            int target = (int)(int64_t)frame->x[0];
            if (target < 0) target = user_current_pid();
            if (!out || (from_user && !syscall_user_pointer_ok_write(out, sizeof(ProcInfo)))) { result = (uint64_t)-14; break; }
            if (process_get_state(target) < 0) { result = (uint64_t)-3; break; }
            out->pid = target; out->ppid = process_parent(target); out->state = process_get_state(target);
            out->thread = process_thread(target); out->uid = process_uid(target); out->gid = process_gid(target);
            out->start_ms = process_start_ms(target);
            out->resident_pages = out->shared_pages = out->cow_faults = out->demand_faults = 0;
            (void)mmu_user_space_stats(target, &out->resident_pages, &out->shared_pages, &out->cow_faults, &out->demand_faults);
            const char* nm = process_name(target);
            int i = 0; while (nm[i] && i < 31) { out->name[i] = nm[i]; ++i; } out->name[i] = 0;
            result = 0;
            break;
        }
#endif

        default:
            result = (uint64_t)-38;
            break;
    }

    /* Do not advance ELR_EL1 here: for the SVC exception class it is
       already set to the instruction following the SVC, unlike a fault
       (data/instruction abort) where ELR points at the faulting
       instruction and must be skipped manually. Adding 4 here made the
       kernel eret one instruction past the caller's true return address,
       corrupting control flow on every syscall. */
    frame->x[0] = result;
}
