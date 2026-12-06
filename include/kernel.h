#ifndef _KERNEL_H_
#define _KERNEL_H_

/*
 *  Mini Kernel
 *  A simple, lightweight, low-overhead real-time operating system kernel for ARM Cortex-M microcontrollers, designed for easy integration into any project.
 *  Martin Kopka 2023
 *  last update in December 2026
 *
 *  Provides task registration and scheduling, task sleep, system
 *  timekeeping, software timers, and fatal fault handling.
 *
 *  Uses Weighted Round-Robin scheduling algorithm with four priority levels.
 *
 *  https://github.com/m-kopka/mini-kernel
*/

#include "stdint.h"
#include "stdbool.h"

#include "platform.h"   // the application must contain platform.h, which includes the "CMSIS/core_m.." header file of the used core (typically within a HAL library)

//---------------------------------------------------------------------------------------------------------------------------------------------------------------

typedef uint32_t kernel_time_t;     // data type used for storing kernel time

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Task scheduling rate.
 *
 * Task priorities are defined by scheduling rates.
 * The scheduler executes tasks at different intervals. A task at priority level N executes 16 times as often as a task at level N+1.
 * These values specify scheduling rates, not preemptive priority levels.
 *
 * Tasks must yield cooperatively to return control to the scheduler. */
typedef enum {

    KERNEL_PRIORITY_1    = 0,   /**< Highest priority. Executes every kernel tick. */
    KERNEL_PRIORITY_16   = 1,   /**< High priority. Executes every 16 kernel ticks. */
    KERNEL_PRIORITY_256  = 2,   /**< Low priority. Executes every 256 kernel ticks. */
    KERNEL_PRIORITY_4096 = 3,   /**< Lowest priority. Executes every 4096 kernel ticks. */

} kernel_task_priority_t;

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Reserved value indicating that no valid task ID is available.
 *
 * Returned by kernel_create_task() when task creation fails and passed
 * to kernel_fatal_handler() when a HardFault cannot be attributed to
 * a specific task. */
#define KERNEL_TASK_ID_UNDEFINED 0xff

//---- INITIALIZATION FUNCTIONS ----------------------------------------------------------------------------------------------------------------------------------

/** @brief Registers a task for execution by the kernel scheduler. The task is not executed until kernel_start() is called.
 * @param task_handler   Task entry function. It should yield control periodically and should not return.
 * @param stack_size     Requested stack size in 32-bit words.
 * @param priority_level Scheduling interval for the task.
 * @return Task ID on success, or KERNEL_TASK_ID_UNDEFINED if the task cannot be registered.
 * @note Registering new tasks while the kernel is running is not supported */
uint8_t kernel_create_task(void (*task_handler)(void), uint32_t stack_size, kernel_task_priority_t priority_level);

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Initializes and starts the kernel.
 * @param core_clock_frequency_hz Core clock frequency in Hz, used to configure a 1 ms SysTick interval.
 * @note The first registered task always executes first after initialization, regardless of its configured priority.
 * @note At least one task should have been registered.
 * @warning This function does not return. */
void kernel_start(uint32_t core_clock_frequency_hz);

//---- TASK EXECUTION CONTROL FUNCTIONS --------------------------------------------------------------------------------------------------------------------------

/** @brief Yields execution from the current task to the kernel. The kernel saves the task's execution context and resumes execution of another task.
 * @warning Task switching is cooperative. A task that does not yield will prevent other tasks from executing.
 * @warning Never call this function from an interrupt handler or while interrupts are disabled. */
static inline void kernel_yield(void) {asm("svc 0");}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Suspends the current task for the specified duration.
 *
 * Repeatedly yields to the kernel until the requested duration has elapsed according to the kernel millisecond counter.
 * @param duration_ms Requested sleep duration in milliseconds. */
void kernel_sleep_ms(kernel_time_t duration_ms);

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief checks if the processor is currently executing a kernel task.
 *
 * Executing kernel_yield() inside of an interrupt handler escalates to a HardFault because kernel cannot preempt that interrupt.
 * If you call a function from an interrupt handler that normally uses yield, make sure you check kernel_in_task() before doing so.
 * @return true if executing a task; false if servicing an interrupt */
static inline bool kernel_in_task(void) {return (__get_IPSR() == 0U);}

//---- BASIC TIME-KEEPING FUNCTIONS ------------------------------------------------------------------------------------------------------------------------------

/** @brief Returns the elapsed time in microseconds since kernel startup.
 * @return Elapsed time in milliseconds.
 * @note The counter wraps around after approximately 49.7 days. */
static inline kernel_time_t kernel_get_time_ms(void)  {

    extern volatile kernel_time_t kernel_time_ms;
    return kernel_time_ms;
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Returns the elapsed time since a reference timestamp.
 *
 * Computes the difference between the current kernel time and the supplied timestamp using unsigned arithmetic.
 * @param since Reference timestamp, typically obtained earlier using kernel_get_time_ms().
 * @return Elapsed time in milliseconds, timer wraparound is accounted for assuming the actual time difference is less than 49.7 days. */
static inline kernel_time_t kernel_get_time_since_ms(kernel_time_t since)  {return (kernel_get_time_ms() - since);}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Returns the elapsed system time in microseconds.
 *
 * Combines the millisecond counter with the current SysTick counter to estimate time within the current millisecond.
 * @return Elapsed time in microseconds since kernel startup.
 * @note More computationally expensive than kernel_get_time_ms().
 * @note Accuracy depends on SysTick configuration and interrupt timing. */
uint64_t kernel_get_time_us(void);

//---- KERNEL SOFTWARE TIMER FUNCTIONS ---------------------------------------------------------------------------------------------------------------------------

/** @brief Software timer state. */
typedef struct {

    kernel_time_t start_time;   /**< Kernel timestamp when the timer was started. */
    kernel_time_t duration_ms;  /**< Timer duration in milliseconds; zero means stopped. */

} kernel_timer_t;

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Starts or restarts a software timer.
 *
 * Records the current kernel time and sets the timer duration.
 * @param timer       Pointer to the timer object.
 * @param duration_ms Timer duration in milliseconds.
 * @note A duration of zero leaves the timer stopped. */
static inline void kernel_timer_start(kernel_timer_t *timer, kernel_time_t duration_ms) {

    timer->duration_ms = duration_ms;
    timer->start_time = kernel_get_time_ms();
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Stops a software timer.
 * @param timer Pointer to the timer object. */
static inline void kernel_timer_stop(kernel_timer_t *timer) {

    timer->duration_ms = 0;
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Checks whether a software timer is running.
 * @param timer Pointer to the timer object.
 * @return true if the timer is running; otherwise false. */
static inline bool kernel_timer_is_running(const kernel_timer_t *timer) {

    return (timer->duration_ms > 0);
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Returns the elapsed time since the timer was started.
 * @param timer Pointer to the timer object.
 * @return Elapsed time in milliseconds if the timer is running, or zero if it is stopped.
 * @note The returned value is not capped at the configured duration. Timer expiration must be checked using kernel_timer_is_expired(). */
static inline kernel_time_t kernel_timer_get_time_ms(const kernel_timer_t *timer) {

    if (!kernel_timer_is_running(timer)) return 0;
    return (kernel_get_time_since_ms(timer->start_time));
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Checks whether a software timer has expired.
 * @param timer Pointer to the timer object.
 * @return true if the timer is running and its duration has elapsed; otherwise false.
 * @note A stopped timer is never considered expired. */
static inline bool kernel_timer_is_expired(const kernel_timer_t *timer) {

    if (!kernel_timer_is_running(timer)) return false;
    return (kernel_get_time_since_ms(timer->start_time) >= timer->duration_ms);
}

//---- KERNEL FATAL FAULT HANDLING -------------------------------------------------------------------------------------------------------------------------------

/** @brief CPU exception frame captured on exception entry.
 *
 * Represents the eight 32-bit registers automatically stacked by the Cortex-M processor when entering a standard exception handler.
 * The frame contains the caller's general-purpose argument registers, return address, program counter, and program status register.
 *
 * @warning The frame's validity depends on the fault and the integrity of the active stack.
 *          Under specific conditions, a faulty task may set the stack pointer to an invalid adress, which prevents construction of the exception frame afterwards. */
typedef struct {

    uint32_t r0;    /**< General-purpose register R0. */
    uint32_t r1;    /**< General-purpose register R1. */
    uint32_t r2;    /**< General-purpose register R2. */
    uint32_t r3;    /**< General-purpose register R3. */
    uint32_t r12;   /**< Intra-procedure-call scratch register R12. */
    uint32_t lr;    /**< Link Register value stacked on exception entry. */
    uint32_t pc;    /**< Program Counter at the interrupted instruction. */
    uint32_t psr;   /**< Program Status Register at exception entry. */

} kernel_exception_frame_t;

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

/** @brief Application-overridable callback handler for fatal kernel faults.
 *
 * The kernel calls this function when a fatal fault is detected, such as a HardFault or task stack overflow.
 *
 * Applications may provide their own implementation of this function to perform diagnostics
 * or place hardware in a safe state before the kernel resets the processor.
 *
 * @param task_id         ID of the affected task, or KERNEL_TASK_ID_UNDEFINED if the fault cannot be attributed to a specific task.
 * @param exception_frame Pointer to the captured CPU exception frame.
 * @note The kernel provides a weak default implementation that does nothing. If this function returns, the kernel performs a system reset.
 * @warning The exception frame may be incomplete or corrupted, depending on the nature of the fault.
 * @warning The application should never call this function directly. */
void kernel_fatal_handler(const uint8_t task_id, const kernel_exception_frame_t *exception_frame);

//----------------------------------------------------------------------------------------------------------------------------------------------------------------

#endif /* _KERNEL_H_ */
