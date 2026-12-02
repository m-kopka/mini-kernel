#ifndef _KERNEL_H_
#define _KERNEL_H_

/*
 *  Mini Kernel
 *  Lightweight cooperative real-time operating system kernel
 *  Martin Kopka 2023
 *  last update in December 2026
 * 
 *  https://github.com/m-kopka/mini-kernel
*/ 

#include "stdint.h"
#include "stdbool.h"

#include "platform.h"   // the project must contain platform.h, which includes the "CMSIS/core_m.." header file of the used core (typically within a HAL library)

//---------------------------------------------------------------------------------------------------------------------------------------------------------------

typedef uint32_t kernel_time_t;     // data type used for storing kernel time

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// task priorities are defined by scheduling rates. 
// all tasks with the priority level N execute 16 times as often as tasks at priority level N+1.
typedef enum {

    KERNEL_PRIORITY_1    = 0,   // highest priority, scheduled every kernel tick
    KERNEL_PRIORITY_16   = 1,   // high priority, scheduled every 16 kernel ticks
    KERNEL_PRIORITY_256  = 2,   // low priority, scheduled every 256 kernel ticks
    KERNEL_PRIORITY_4096 = 3,   // lowest priority, scheduled every 4096 kernel ticks

} kernel_task_priority_t;

#define KERNEL_TASK_ID_UNDEFINED 0xff

//---- INITIALIZATION FUNCTIONS ----------------------------------------------------------------------------------------------------------------------------------

// creates a new kernel task and returns its task id. Returns KERNEL_TASK_ID_UNDEFINED if the task creation fails
// CAUTION: task creation while the kernel is running is prohibited (after calling kernel_start())
uint8_t kernel_create_task(void (*task_handler)(void), uint32_t stack_size, kernel_task_priority_t priority_level);

// starts the RTOS kernel. Never returns after calling
void kernel_start(uint32_t core_clock_frequency_hz);

//---- TASK EXECUTION CONTROL FUNCTIONS --------------------------------------------------------------------------------------------------------------------------

// yields execution to the kernel
static inline void kernel_yield(void) {asm("svc 0");}

// suspends current task for the specified time. Yields execution to the kernel in the process
void kernel_sleep_ms(kernel_time_t duration_ms);

//---- BASIC TIME-KEEPING FUNCTIONS ------------------------------------------------------------------------------------------------------------------------------

// returns time since kernel startup [ms]
static inline kernel_time_t kernel_get_time_ms(void)  {
    
    extern volatile kernel_time_t kernel_time_ms;
    return kernel_time_ms;
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// returns system time passed since previous time [ms]
static inline kernel_time_t kernel_get_time_since_ms(kernel_time_t since)  {return (kernel_get_time_ms() - since);}

// returns time since start [us] (executes much slower compared to kernel_get_time_ms())
uint64_t kernel_get_time_us(void);

//---- KERNEL SOFTWARE TIMER FUNCTIONS ---------------------------------------------------------------------------------------------------------------------------

// kernel timer struct
typedef struct {

    kernel_time_t start_time;   // absolute time of timer start relative to time of kernel initialization [ms]
    kernel_time_t duration_ms;  // timer duration [ms], value of 0 means the timer is stopped

} kernel_timer_t;

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// starts a timer
static inline void kernel_timer_start(kernel_timer_t *timer, kernel_time_t duration_ms) {

    timer->duration_ms = duration_ms;
    timer->start_time = kernel_get_time_ms();
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// stops a timer
static inline void kernel_timer_stop(kernel_timer_t *timer) {

    timer->duration_ms = 0;
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// returns true if the timer is running
static inline kernel_time_t kernel_timer_is_running(kernel_timer_t *timer) {

    return (timer->duration_ms > 0);
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// returns time since the timer start [ms], returns 0 if the timer is stopped
static inline kernel_time_t kernel_timer_get_time_ms(kernel_timer_t *timer) {

    if (!kernel_timer_is_running(timer)) return 0;
    return (kernel_get_time_since_ms(timer->start_time));
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// returns true if the timer is expired, a stopped timer is always considered not expired
static inline bool kernel_timer_is_expired(kernel_timer_t *timer) {

    if (!kernel_timer_is_running(timer)) return false;
    return (kernel_get_time_since_ms(timer->start_time) >= timer->duration_ms);
}

//---- KERNEL FATAL FAULT HANDLING -------------------------------------------------------------------------------------------------------------------------------

// a fatal fault is occurs after a HardFault exception or after a task oveflows its stack to the neighboring task's stack
// at that point, the state of execution cannot be trusted and proceeding further may lead to undefined behavior
// kernel escalates this to a full system reset

// The application gets an opportunity to put its hardware in a safe state or perform diagnostics before the reset.
// It can define a kernel_fatal_handler(const uint8_t task_id, const kernel_exception_frame_t *exception_frame) function, which gets called by the kernel.
// task_id contains the task id of the task causing the overflow. In case of a HardFault, KERNEL_TASK_ID_UNDEFINED is passed instead
// On return, a system reset is performed automatically

// exception frame passed to kernel_fatal_handler() after a fatal fault contains the CPU register contents before the fault occured. Can be used for diagnostics
typedef struct {
    
    uint32_t r0;
    uint32_t r1;
    uint32_t r2;
    uint32_t r3;
    uint32_t r12;
    uint32_t lr;    // Link Register (LR) return address
    uint32_t pc;    // Program Counter (PC) address of an instruction executed
    uint32_t psr;   // Program Status Register (PSR) contains ALU flags etc..

} kernel_exception_frame_t;

//----------------------------------------------------------------------------------------------------------------------------------------------------------------

#endif /* _KERNEL_H_ */