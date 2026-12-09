/* dl_iterate_phdr, the registers in ucontext_t. */
#define _GNU_SOURCE

#include "platform/common/crash_posix.h"

#include <execinfo.h>
#include <link.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

#include "core/crash.h"
#include "core/version.h"

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LW_ASAN 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define LW_ASAN 1
#endif

#ifdef LW_ASAN
static const int asan = 1;
#else
static const int asan = 0;
#endif

#define ALT_STACK_BYTES 65536

static const int fatal[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT };

static const char *volatile crash_core = "";
static char build_id[41];  /* the GNU build id, in hex */
static uintptr_t base;     /* where the program was loaded */
static volatile int crashing;
static volatile pid_t crash_tid; /* the thread writing the report */
static char report[LW_CRASH_REPORT_MAX];
static struct lw_crash crash;

static const char *what_of(int sig, int code)
{
	switch (sig) {
	case SIGSEGV:
		return code == SEGV_ACCERR ? "SIGSEGV (a memory access not allowed)"
		                           : "SIGSEGV (a bad memory access)";
	case SIGBUS:
		return "SIGBUS (a bad memory access)";
	case SIGFPE:
		return "SIGFPE (an arithmetic error)";
	case SIGILL:
		return "SIGILL (an invalid instruction)";
	case SIGABRT:
		return "SIGABRT (the program aborted)";
	default:
		return "a fatal signal";
	}
}

static void write_all(const char *s, size_t len)
{
	while (len) {
		ssize_t n = write(STDERR_FILENO, s, len);

		if (n <= 0)
			return;
		s += n;
		len -= (size_t)n;
	}
}

static void registers(struct lw_crash *c, const ucontext_t *uc)
{
#if defined(__x86_64__)
	static const struct {
		const char *name;
		int reg;
	} regs[] = { { "rip", REG_RIP }, { "rsp", REG_RSP }, { "rbp", REG_RBP }, { "rax", REG_RAX },
		     { "rbx", REG_RBX }, { "rcx", REG_RCX }, { "rdx", REG_RDX }, { "rsi", REG_RSI },
		     { "rdi", REG_RDI }, { "r8", REG_R8 },   { "r9", REG_R9 },   { "r10", REG_R10 },
		     { "r11", REG_R11 }, { "r12", REG_R12 }, { "r13", REG_R13 }, { "r14", REG_R14 },
		     { "r15", REG_R15 }, { "eflags", REG_EFL } };
	size_t i;

	c->pc = (uint64_t)uc->uc_mcontext.gregs[REG_RIP];
	for (i = 0; i < sizeof regs / sizeof regs[0]; i++)
		lw_crash_add_reg(c, regs[i].name, (uint64_t)uc->uc_mcontext.gregs[regs[i].reg]);
#elif defined(__aarch64__)
	static const char *const names[] = { "x0",  "x1",  "x2",  "x3",  "x4",  "x5",  "x6",
		                             "x7",  "x8",  "x9",  "x10", "x11", "x12", "x13",
		                             "x14", "x15", "x16", "x17", "x18", "x19", "x20",
		                             "x21", "x22", "x23", "x24", "x25", "x26", "x27",
		                             "x28", "fp",  "lr" };
	size_t i;

	c->pc = (uint64_t)uc->uc_mcontext.pc;
	lw_crash_add_reg(c, "sp", (uint64_t)uc->uc_mcontext.sp);
	for (i = 0; i < sizeof names / sizeof names[0]; i++)
		lw_crash_add_reg(c, names[i], (uint64_t)uc->uc_mcontext.regs[i]);
#else
	(void)c, (void)uc; /* the pc comes from the stack below */
#endif
}

static void on_signal(int sig, siginfo_t *si, void *ucv)
{
	struct lw_crash *c = &crash;
	void *frames[LW_CRASH_STACK_MAX + 8];
	int n, i, first;
	size_t len;

	/* The first thread to fault writes the report; another waits here
	 * for the end the first one brings. The same thread faulting again
	 * (another signal, in this handler) just ends. */
	if (__atomic_exchange_n(&crashing, 1, __ATOMIC_SEQ_CST)) {
		while (crash_tid != (pid_t)syscall(SYS_gettid))
			pause();
	} else {
		crash_tid = (pid_t)syscall(SYS_gettid);
		memset(c, 0, sizeof *c);
		c->platform = "linux";
		c->version = LW_VERSION;
		c->build = build_id;
		c->core = crash_core;
		c->what = what_of(sig, si ? si->si_code : 0);
		c->digits = (unsigned)sizeof(void *) * 2;
		c->has_base = true;
		c->base = base;
		/* A memory address only for a bad access the kernel saw (not
		 * kill(): si_code <= 0); SIGFPE's and SIGILL's is the pc. */
		if (si && (sig == SIGSEGV || sig == SIGBUS) && si->si_code > 0) {
			c->has_address = true;
			c->address = (uint64_t)(uintptr_t)si->si_addr;
		}
		if (ucv)
			registers(c, (const ucontext_t *)ucv);
		/* This handler, the kernel's return path, then the code that
		 * failed: the stack starts after the pc. */
		n = backtrace(frames, (int)(sizeof frames / sizeof frames[0]));
		for (first = 0; first < n && (uint64_t)(uintptr_t)frames[first] != c->pc; first++)
			;
		if (first == n)
			first = n > 2 ? 1 : 0; /* not found: all but this handler */
		else
			first++;
		if (!c->pc && first > 0 && first < n)
			c->pc = (uint64_t)(uintptr_t)frames[first++];
		for (i = first; i < n && c->n_stack < LW_CRASH_STACK_MAX; i++)
			c->stack[c->n_stack++] = (uint64_t)(uintptr_t)frames[i];
		len = lw_crash_report(report, sizeof report, c);
		write_all("\n", 1);
		write_all(report, len);
	}
	/* Ends as the signal would have: blocked until this handler returns. */
	signal(sig, SIG_DFL);
	raise(sig);
}

/* The main program's build id and load address: the first object. */
static int find_program(struct dl_phdr_info *info, size_t size, void *data)
{
	static const char hex[] = "0123456789abcdef";
	int i;

	(void)size, (void)data;
	base = (uintptr_t)info->dlpi_addr;
	for (i = 0; i < info->dlpi_phnum; i++) {
		const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
		const unsigned char *p, *end;

		if (ph->p_type != PT_NOTE)
			continue;
		p = (const unsigned char *)(info->dlpi_addr + ph->p_vaddr);
		end = p + ph->p_memsz;
		while (p + sizeof(ElfW(Nhdr)) <= end) {
			const ElfW(Nhdr) *nh = (const ElfW(Nhdr) *)(const void *)p;
			const unsigned char *name = p + sizeof *nh;
			const unsigned char *desc = name + ((nh->n_namesz + 3) & ~3u);
			size_t k;

			if (nh->n_type == NT_GNU_BUILD_ID && nh->n_namesz == 4 &&
			    memcmp(name, "GNU", 4) == 0) {
				for (k = 0; k < nh->n_descsz && 2 * k + 2 < sizeof build_id; k++) {
					build_id[2 * k] = hex[desc[k] >> 4];
					build_id[2 * k + 1] = hex[desc[k] & 0xF];
				}
				return 1;
			}
			p = desc + ((nh->n_descsz + 3) & ~3u);
		}
	}
	return 1; /* the first object only */
}

void lw_crash_posix_install(void)
{
	static char alt[ALT_STACK_BYTES];
	struct sigaction sa;
	stack_t ss;
	void *one[1];
	size_t i;

	if (asan)
		return;
	dl_iterate_phdr(find_program, NULL);
	(void)backtrace(one, 1); /* loads libgcc's unwinder now, not in the handler */
	ss.ss_sp = alt;
	ss.ss_size = sizeof alt;
	ss.ss_flags = 0;
	sigaltstack(&ss, NULL);
	memset(&sa, 0, sizeof sa);
	sa.sa_sigaction = on_signal;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&sa.sa_mask);
	for (i = 0; i < sizeof fatal / sizeof fatal[0]; i++)
		sigaction(fatal[i], &sa, NULL);
}

void lw_crash_posix_set_core(const char *name)
{
	crash_core = name ? name : "";
}

void lw_crash_posix_test(void)
{
	/* Through a volatile address: the compiler may not turn a literal
	 * null write into a trap of its own. */
	volatile uintptr_t zero = 0;

	*(volatile int *)zero = 39; /* the planted crash (tests/crash.py looks for this line) */
}
