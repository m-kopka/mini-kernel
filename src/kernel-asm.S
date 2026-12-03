
/*
 *  Mini Kernel
 *  A simple, lightweight, low-overhead real-time operating system kernel for ARM Cortex-M microcontrollers, designed for easy integration into any project.
 *  Martin Kopka 2023
 *
 *  https://github.com/m-kopka/mini-kernel
*/ 

.thumb
.syntax unified

//---- INTERNAL FUNCTIONS ----------------------------------------------------------------------------------------------------------------------------------------

// Supervisor Call interrupt handler. Triggered by the kernel_yield() function
// saves the process state to the Process Stack (referenced by PSP) and loads kernel state from the Main Stack (referenced by MSP)
// after this, the kernel scheduler resumes execution and finds next task to switch to
.type SVCall_Handler, %function
.thumb_func
.global SVCall_Handler
SVCall_Handler:

    // hardware automatically pushes the exception frame onto the Process Stack before entering this Interrupt Service Routine (ISR)
    // the task, which triggered the SVCall was executing in Thread mode so PSP was the active SP
    // the exception frame consists of PSR, PC, LR, IP, R3, R2, R1, R0 to the Process Stack pushed in this order (decreasing addresses)
    // the Process Stack Pointer (PSP) now points to the R0 value of the exception frame

    // ---- SAVE PROCESS STATE -----------------------------------------------------------------------------------------------------------------------------------
    // push LR to Process Stack (exception call automatically switches to Main Stack so push/pop operates on MSP. Therefore, we need to push to Process Stack manually
    // on entry to an ISR, the LR register is loaded with a special value EXC_RETURN = 0xFFFFFFFD, branching to this address signals the CPU to pop the exception frame 
    // and return to Thread mode using PSP (the actual return address is in the PC field of the exception frame)
    mrs  r0, psp        // load Process Stack Pointer (PSP) to R0
    subs r0, #4         // R0 = PSP - 4, decrement before storing (push order is decrement SP and store, pop loads and decrements SP after)
    mov  r1, lr         // STR instruction with register offset on Cortex-M0 only works on R0-R7, intermediate step needed to store LR
    str  r1, [r0]       // store contents of LR to PSP - 4 (push LR to Process Stack)

    // push R7, R6, R5, R4 in this order to the Process Stack
    subs  r0 , #16                  // decrement PSP by 4 words
    stmia r0!, {r4, r5, r6, r7}     // push R7, R6, R5, R4 backwards (STMIA = store multiple increment after, increments PSP back by 4 words)

    // push R11, R10, R9, R8 in this order to the Process Stack
    mov r4, r8      // STMIA instruction with register offset on Cortex-M0 only works on R0-R7, intermediate steps needed to store R11, R10, R9, and R8
    mov r5, r9
    mov r6, r10
    mov r7, r11
    subs  r0 , #32                  // undo the 4 word increment of the previous STMIA and add stack space for 4 more words
    stmia r0!, {r4, r5, r6, r7}     // push R11, R10, R9, R8 contained in R7, R6, R5 and R4
    subs  r0 , #16                  // undo the increment from STMIA, R0 now holds the new PSP
    // R0 containing the new PSP is returned to the kernel and stored in the kernel_task_t struct of the current task

    // ---- LOAD KERNEL STATE FROM STACK -------------------------------------------------------------------------------------------------------------------------
    // pop R8, R9, R10, R11, PSR, R4, R5, R6, R7 from Main Stack in this order
    pop {r1, r2, r3, r4, r5}    // POP instruction on Cortex-M0 only works with R0-R7 and PC, intermediate steps needed to pop R8-IP/R12
    mov r8,  r1             
    mov r9,  r2
    mov r10, r3
    mov r11, r4
    mov ip, r5              // IP is a scratch register used for storing and loading the kernel's Program Status Register (PSR)
    pop {r4, r5, r6, r7}

    msr psr_nzcvq, ip   // restore kernel's PSR (ALU flags etc..) stored in IP (R12)
    pop {pc}            // pop LR from stack to Program Counter (PC) (jump to kernel code) (the last element in the stack frame was the __kernel_switch_to_task() return vector)

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// performs the context switch from kernel to a task. Retreives its execution context from its Process Stack. Takes task's PSP as an argument (stored in R0)
// called by the kernel to save the kernel state to the Main Stack and load the process state
.type __kernel_switch_to_task, %function
.thumb_func
.global __kernel_switch_to_task
__kernel_switch_to_task:

    // ---- SAVE KERNEL STATE ------------------------------------------------------------------------------------------------------------------------------------
    // the function was called from the kernel, which executes in Handler mode so Main Stack Pointer (MSP) is the active SP
    mrs ip, psr     // store the kernel's Program Status Register (PSR, ALU flags etc..) in IP (R12), IP itself is a scratch register that is not saved

    // push LR, R7, R6, R5, R4, PSR, R11, R10, R9, R8 to Main Stack in this order
    push {r4, r5, r6, r7, lr}
    mov  r1, r8                 // PUSH instruction on Cortex-M0 only works with R0-R7 and LR, intermediate steps needed to push R8-IP/R12
    mov  r2, r9
    mov  r3, r10
    mov  r4, r11
    mov  r5, ip                 // IP contains kernel's status flags (PSR)
    push {r1, r2, r3, r4, r5}

    // ---- LOAD PROCESS STATE -----------------------------------------------------------------------------------------------------------------------------------
    // pop R8, R9, R10, R11, R4, R5, R6, R7, LR from Process Stack in this order (we are running this subroutine in Handler mode and using Main Stack, so we have to push to Process Stack manually)
    ldmia r0!, {r4, r5, r6, r7}     // LDMIA = load multiple increment after
    mov   r8 , r4                   // LDMIA instruction with register offset on Cortex-M0 only works on R0-R7, intermediate steps needed to LOAD R8, R9, R10, and R11
    mov   r9 , r5
    mov   r10, r6
    mov   r11, r7
    ldmia r0!, {r4, r5, r6, r7}
    ldmia r0!, {r1}                 // load LR value
    mov   lr, r1                    // LR contains the value EXC_RETURN = 0xFFFFFFFD

    msr psp, r0     // set Process Stack Pointer to specified task stack
    bx lr           // jump to task. branch to 0xFFFFFFFD causes exception return and automatic return to the task

    // branching to 0xFFFFFFFD triggers an exception return and the processor will automatically pop the task's R0, R1, R2, R3, LR, PC and PSR from the exception frame in the Process Stack

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// sets the current stack to the Process Stack, then triggers the Supervisor Call interrupt which pushes the process state onto the Process Stack. After returning, the kernel now runs in the Main Stack.
// the function receives a pointer to a dummy 17-element stack
.type __kernel_init_stack, %function
.thumb_func
.global __kernel_init_stack
__kernel_init_stack:

    mrs ip, psr     // move Program Status Register (PSR) to IP (R12)

    // push LR (return address), R7, R6, R5, R4, R12, R11, R10, R9, R8 in this order to Main Stack 
    push {r4, r5, r6, r7, lr}
    mov  r1, r8
    mov  r2, r9
    mov  r3, r10
    mov  r4, r11
    mov  r5, r12
    push {r1, r2, r3, r4, r5}

    msr psp, r0     // move R0 (function argument) to Process Stack Pointer, pointer to the dummy stack

    movs r0, #2     
    msr control, r0 // switch to Process Stack and priviledged thread mode (bit 0 of CONTROL is nPRIV, bit 1 is SPSEL)
    isb             // flush instruction pipeline before proceeding

    // trigger Supervisor Call interrupt, this triggers a context switch as if a task was yielding execution to the kernel. 
    // The SVCall ISR pushes current execution context to the dummy stack, which is later discarded
    // the stack frame in the Main Stack constructed above is loaded and the handler returns in Handler mode to the return address of this function
    // from that point onwards, the kernel executes in Handler mode and is using the Main stack, while the tasks use the Process stack
    svc 0

    bx lr           // return from subroutine (should never be reached)

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

.extern __kernel_enter_fatal_handler    // C entry stub for the application's kernel_fatal_handler. Automatically performs a system reset when the applications fault handler returns

// HardFault interrupt handler. Triggered afer a fatal fault such as executing an invalid instruction or accessing an invalid address
// retrieves the exception frame for diagnostics and jumps to a C stub function, which leads to the application's kernel_fatal_handler
// the application then gets an opportunity to perform safety-critical functions and diagnostics before a system reset is performed
.type HardFault_Handler, %function
.thumb_func
.global HardFault_Handler
HardFault_Handler:

    movs r0, #255    // task_id is undefined (argument 0)

    // Check bit 2 of EXC_RETURN to find which stack holds the frame
    mov  r2, lr
    movs r3, #4
    tst  r2, r3
    beq  use_msp    // EXC_RETURN is 0xFFFFFFF1, exception occured in Handler mode, excpetion frame is on the Main stack

    mrs r1, psp     // EXC_RETURN is 0xFFFFFFFD, exception occured in Thread mode, excpetion frame is on the Process stack, use PSP as argument 1
    b frame_ready

use_msp:
    mrs r1, msp     // use MSP as argument 1

frame_ready:
    bl __kernel_enter_fatal_handler     // branch to the C stub

1:
    b 1b    // __kernel_enter_fatal_handler should never return

//----------------------------------------------------------------------------------------------------------------------------------------------------------------
