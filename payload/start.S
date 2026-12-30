/*
 * Copyright (c) 2018 naehrwert
 * Copyright (c) 2026 Nox Project
 *
 * GPLv2 - derived from CTCaer/hekate start.S
 */

.section .text._start
.arm

.extern _reloc_ipl
.type _reloc_ipl, %function

.extern memset
.type memset, %function

.extern _irq_setup
.type _irq_setup, %function

.globl _start
.type _start, %function
_start:
	ADR R0, _start
	LDR R1, =__ipl_start
	CMP R0, R1
	BEQ _real_start

	/* If we are not in the right location already, copy a relocator to upper IRAM. */
	ADR R2, _reloc_ipl
	LDR R3, =0x4003FF00
	MOV R4, #(_real_start - _reloc_ipl)
_copy_loop:
	LDMIA R2!, {R5}
	STMIA R3!, {R5}
	SUBS R4, #4
	BNE _copy_loop

	/* Use the relocator to copy ourselves into the right place. */
	LDR R2, =__ipl_end
	SUB R2, R2, R1
	LDR R3, =_real_start
	LDR R4, =0x4003FF00
	BX R4

_reloc_ipl:
	LDMIA R0!, {R4-R7}
	STMIA R1!, {R4-R7}
	SUBS R2, #0x10
	BNE _reloc_ipl
	/* Jump to the relocated entry. */
	BX R3

_real_start:
	LDR SP, =0x4003FF00
	LDR R0, =__bss_start
	EOR R1, R1, R1
	LDR R2, =__bss_end
	SUB R2, R2, R0
	BL memset
	BL _irq_setup
	B .

.globl pivot_stack
.type pivot_stack, %function
pivot_stack:
	MOV SP, R0
	BX LR

/*
 * Position-independent ARM trampoline copied to DRAM (0xC0000000) to chainload
 * another RCM payload on Erista without overlapping IRAM.
 *
 * Arguments when jumped to:
 *   R0 = src (DRAM payload buffer, 16-byte aligned)
 *   R1 = dst (0x40010000, RCM payload entry)
 *   R2 = size (16-byte aligned, > 0)
 *   R3 = stack (0x40007000)
 */
.globl chainload_trampoline_start
.type chainload_trampoline_start, %function
chainload_trampoline_start:
	MOV R8, R1
	MOV SP, R3
_chainload_copy:
	LDMIA R0!, {R4-R7}
	STMIA R1!, {R4-R7}
	SUBS R2, R2, #0x10
	BHI _chainload_copy
	BX R8
.globl chainload_trampoline_end
chainload_trampoline_end:
