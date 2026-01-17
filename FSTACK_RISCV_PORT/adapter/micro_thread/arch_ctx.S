
/**
 * Tencent is pleased to support the open source community by making MSEC available.
 *
 * Copyright (C) 2016 THL A29 Limited, a Tencent company. All rights reserved.
 *
 * Licensed under the GNU General Public License, Version 2.0 (the "License"); 
 * you may not use this file except in compliance with the License. You may 
 * obtain a copy of the License at
 *
 *     https://opensource.org/licenses/GPL-2.0
 *
 * Unless required by applicable law or agreed to in writing, software distributed under the 
 * License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
 * either express or implied. See the License for the specific language governing permissions
 * and limitations under the License.
 */


#
#  context  x86 or x86_64 save and restore
#
#  x86_64    x86    
# 0	%rbx    %ebx
# 1	%rsp    %esp
# 2	%rbp    %ebp
# 3	%r12    %esi
# 4	%r13    %edi
# 5	%r14    %eip
# 6	%r15
# 7	%rip



#if  defined(__amd64__) || defined(__x86_64__)

##
#  @brief save_context
##
	.text
	.align 4
	.globl save_context
	.type save_context, @function
save_context:
	pop  %rsi			
	xorl %eax,%eax	
	movq %rbx,(%rdi)
	movq %rsp,8(%rdi)
	push %rsi	
	movq %rbp,16(%rdi)
	movq %r12,24(%rdi)
	movq %r13,32(%rdi)
	movq %r14,40(%rdi)
	movq %r15,48(%rdi)
	movq %rsi,56(%rdi)	
	ret

	.size save_context,.-save_context

##
#  @brief restore_context
##
	.text
	.align 4
	.globl restore_context
	.type restore_context, @function
restore_context:
	movl %esi,%eax			
	movq (%rdi),%rbx
	movq 8(%rdi),%rsp
	movq 16(%rdi),%rbp
	movq 24(%rdi),%r12
	movq 32(%rdi),%r13
	movq 40(%rdi),%r14
	movq 48(%rdi),%r15
	jmp *56(%rdi)

	.size restore_context,.-restore_context

##
#  @brief replace_esp
##
	.text
	.align 4
	.globl replace_esp
	.type replace_esp, @function
replace_esp:
	movq %rsi,8(%rdi)
	ret

	.size replace_esp,.-replace_esp


#elif defined(__i386__)

##
#  @brief save_context
##
	.text
	.align 4
	.globl save_context
	.type save_context, @function
save_context:
	movl 4(%esp),%edx
	popl %ecx
	xorl %eax,%eax
	movl %ebx,(%edx)
	movl %esp,4(%edx)
	pushl %ecx
	movl %ebp,8(%edx)
	movl %esi,12(%edx)
	movl %edi,16(%edx)
	movl %ecx,20(%edx)
	ret

	.size save_context,.-save_context


##
#  @brief restore_context
##
	.text
	.align 4
	.globl restore_context
	.type restore_context, @function
restore_context:
	movl 4(%esp),%edx
	movl 8(%esp),%eax
	movl (%edx),%ebx
	movl 4(%edx),%esp
	movl 8(%edx),%ebp
	movl 12(%edx),%esi
	movl 16(%edx),%edi
	jmp *20(%edx)

	.size restore_context,.-restore_context

##
#  @brief replace_esp
##
    .text
    .align 4
    .globl replace_esp
    .type replace_esp, @function
replace_esp:
	movl 4(%esp),%edx
	movl 8(%esp),%eax
    movl %eax,4(%edx)
    ret

    .size replace_esp,.-replace_esp


#elif defined(__riscv) && (__riscv_xlen == 64)

/* ==========================================================================
 * RISC-V 64-bit (RV64) Context Switching
 * ==========================================================================
 * 
 * RISC-V LP64D ABI Callee-Saved Registers:
 *   Integer:  s0-s11 (x8-x9, x18-x27), sp (x2), ra (x1)
 *   FP:       fs0-fs11 (f8-f9, f18-f27)
 *
 * Context Layout (208 bytes with FPU, 112 bytes without):
 *   0:   s0      8:   sp      16:  s1      24:  s2
 *   32:  s3      40:  s4      48:  s5      56:  s6
 *   64:  s7      72:  s8      80:  s9      88:  s10
 *   96:  s11     104: ra
 *   112: fs0     120: fs1     128: fs2     136: fs3
 *   144: fs4     152: fs5     160: fs6     168: fs7
 *   176: fs8     184: fs9     192: fs10    200: fs11
 */

##
#  @brief save_context
##
    .text
    .align 4
    .globl save_context
    .type save_context, @function
save_context:
    /* Save integer callee-saved registers */
    sd   s0,  0(a0)
    sd   sp,  8(a0)
    sd   s1,  16(a0)
    sd   s2,  24(a0)
    sd   s3,  32(a0)
    sd   s4,  40(a0)
    sd   s5,  48(a0)
    sd   s6,  56(a0)
    sd   s7,  64(a0)
    sd   s8,  72(a0)
    sd   s9,  80(a0)
    sd   s10, 88(a0)
    sd   s11, 96(a0)
    sd   ra,  104(a0)

#ifndef COMPAS_CTX_NO_FPU
    /* Save FP callee-saved registers (LP64D ABI) */
    fsd  fs0,  112(a0)
    fsd  fs1,  120(a0)
    fsd  fs2,  128(a0)
    fsd  fs3,  136(a0)
    fsd  fs4,  144(a0)
    fsd  fs5,  152(a0)
    fsd  fs6,  160(a0)
    fsd  fs7,  168(a0)
    fsd  fs8,  176(a0)
    fsd  fs9,  184(a0)
    fsd  fs10, 192(a0)
    fsd  fs11, 200(a0)
#endif

    /* Return 0 */
    li   a0, 0
    ret

    .size save_context, .-save_context

##
#  @brief restore_context
##
    .text
    .align 4
    .globl restore_context
    .type restore_context, @function
restore_context:
    /* Restore integer callee-saved registers */
    ld   s0,  0(a0)
    ld   sp,  8(a0)
    ld   s1,  16(a0)
    ld   s2,  24(a0)
    ld   s3,  32(a0)
    ld   s4,  40(a0)
    ld   s5,  48(a0)
    ld   s6,  56(a0)
    ld   s7,  64(a0)
    ld   s8,  72(a0)
    ld   s9,  80(a0)
    ld   s10, 88(a0)
    ld   s11, 96(a0)
    ld   ra,  104(a0)

#ifndef COMPAS_CTX_NO_FPU
    /* Restore FP callee-saved registers (LP64D ABI) */
    fld  fs0,  112(a0)
    fld  fs1,  120(a0)
    fld  fs2,  128(a0)
    fld  fs3,  136(a0)
    fld  fs4,  144(a0)
    fld  fs5,  152(a0)
    fld  fs6,  160(a0)
    fld  fs7,  168(a0)
    fld  fs8,  176(a0)
    fld  fs9,  184(a0)
    fld  fs10, 192(a0)
    fld  fs11, 200(a0)
#endif

    /* Set return value and jump to saved ra */
    mv   a0, a1
    jr   ra

    .size restore_context, .-restore_context

##
#  @brief replace_esp
##
    .text
    .align 4
    .globl replace_esp
    .type replace_esp, @function
replace_esp:
    sd   a1, 8(a0)
    ret

    .size replace_esp, .-replace_esp


#else
#error "Linux cpu arch not supported"
#endif

