#ifndef _KERNEL_H_
#define _KERNEL_H_

/*
 *  Mini Kernel
 *  Lightweight cooperative real-time operating system kernel
 *  Martin Kopka 2023
*/ 

#include "stdint.h"
#include "stdbool.h"
#include "platform.h"   // the project must contain platform.h, which includes the "CMSIS/core_m.." header file of the used core (typically within a HAL library)

//---------------------------------------------------------------------------------------------------------------------------------------------------------------

typedef uint32_t kernel_time_t;     // data type used for storing kernel time

//---- INITIALIZATION FUNCTIONS ----------------------------------------------------------------------------------------------------------------------------------

// creates new kernel task and initializes its stack
// CAUTION: this function can only be called before the kernel starts (before calling kernel_start())
int8_t kernel_create_task(void (*task_handler)(void), uint32_t stack_size, kernel_time_t worstcase_execution_period);

// starts the RTOS kernel. Returns when stack integrity is compromised - resolution of this is up to the user; however, a full system reset is recommended
void kernel_start(uint32_t core_clock_frequency_hz);

//---- TASK EXECUTION CONTROL FUNCTIONS --------------------------------------------------------------------------------------------------------------------------

// yield execution to the kernel
static inline void kernel_yield(void) {asm("svc 0");}

// suspends current task for the specified time. Yields execution to the kernel in the process
void kernel_sleep_ms(kernel_time_t duration_ms);

//---- BASIC TIME-KEEPING FUNCTIONS ------------------------------------------------------------------------------------------------------------------------------

// returns time since start [ms]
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

    kernel_time_t start_time;   // absolute time of timer start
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

//----------------------------------------------------------------------------------------------------------------------------------------------------------------

#endif /* _KERNEL_H_ */