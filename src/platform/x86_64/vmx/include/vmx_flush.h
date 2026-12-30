#pragma once
/*
 * Microarchitectural flushing on the errand (VM <-> component) crossing. MEASUREMENT FORM (w13):
 * one global mode, chosen at run time by the guest through a control call, so that every arm of
 * the benchmark runs in one boot of one image. The design (Worklog 2026-10-07) is a flag per
 * component in comp_info; it would be read at the same two places.
 *
 *   on entry, guest -> component: IBPB + a 32-entry return-stack fill. The guest cannot steer the
 *     component's indirect branches or returns.
 *   on return, component -> guest: an L1D flush (this CPU has L1TF; the MSR write also clears the
 *     buffers VERW clears), or VERW alone (what a CPU with MDS and without L1TF would need).
 *
 * Not covered: the thread-switch path out of a component, and slow exits to the VMM.
 */
#include <vmx_utils.h>
#include <chal_asm_inc.h>

#define FLUSH_IBPB 1UL
#define FLUSH_L1D  2UL
#define FLUSH_VERW 4UL

#define MSR_PRED_CMD  0x49
#define MSR_FLUSH_CMD 0x10B

/* An errand slot that is never installed: the lookup fails, and only then is it compared. */
#define FLUSH_CTL_SLOT 15
#define FLUSH_CTL_SET     1 /* (mode) -> the mode now in force (unsupported bits dropped) */
#define FLUSH_CTL_SUPPORT 2 /* -> the bits this CPU supports */
#define FLUSH_CTL_COUNT   3 /* (bit) -> how many times that flush has run on the errand path */
#define FLUSH_CTL_COST    4 /* (bit) -> mean cycles of the bare operation, 1,000 in a row */

extern unsigned long vmx_flush_mode, vmx_flush_nibpb, vmx_flush_nl1d, vmx_flush_nverw;
long vmx_flush_ctl(unsigned long cmd, unsigned long arg);

static inline void
vmx_flush_verw(void)
{
	static const unsigned short sel = SEL_KDSEG;

	__asm__ __volatile__("verw %0" : : "m"(sel) : "cc");
}

static inline void
vmx_flush_l1d(void)
{
	msr_set(MSR_FLUSH_CMD, 1);
}

static inline void
vmx_flush_predictors(void)
{
	unsigned long n = 16;

	msr_set(MSR_PRED_CMD, 1);
	/* An IBPB is not documented to clear the return stack on this part: fill all 32 entries. */
	__asm__ __volatile__("leaq -128(%%rsp), %%rsp\n\t"
	                     "1:\n\t"
	                     "call 2f\n\t"
	                     "3: pause\n\tlfence\n\tjmp 3b\n\t"
	                     "2: call 4f\n\t"
	                     "5: pause\n\tlfence\n\tjmp 5b\n\t"
	                     "4: decq %0\n\t"
	                     "jnz 1b\n\t"
	                     "addq $(32 * 8 + 128), %%rsp\n\t"
	                     : "+r"(n) : : "memory", "cc");
}

/* The last thing before the component is entered. */
static inline void
vmx_flush_on_entry(void)
{
	if (unlikely(vmx_flush_mode & FLUSH_IBPB)) {
		vmx_flush_nibpb++;
		vmx_flush_predictors();
	}
}

/* The last thing before the guest's registers are popped and the VM resumed. */
static inline void
vmx_flush_on_return(void)
{
	unsigned long m = vmx_flush_mode;

	if (unlikely(m & (FLUSH_L1D | FLUSH_VERW))) {
		if (m & FLUSH_L1D) {
			vmx_flush_nl1d++;
			vmx_flush_l1d();
		} else {
			vmx_flush_nverw++;
			vmx_flush_verw();
		}
	}
}
