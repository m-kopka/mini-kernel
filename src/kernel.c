
/*
 *  Mini Kernel
 *  Lightweight cooperative real-time operating system kernel
 *  Martin Kopka 2023
 *  last update in December 2026
 * 
 *  https://github.com/m-kopka/mini-kernel
*/ 

#include "kernel.h"

//---- CONSTANTS -------------------------------------------------------------------------------------------------------------------------------------------------

#define KERNEL_MAX_TASK_COUNT 32        // max task count

// return to Thread mode and use the process stack for return
#define KERNEL_EXC_RETURN_TO_THREAD_MODE_USE_PSP 0xFFFFFFFD

// on task creation, the kernel stores this magic value at the bottom of the task's stack
// if the task overflows its stack, this value gets overwritten and the kernel detects it
#define KERNEL_STACK_CANARY_VALUE 0x4BC8AE00

//---- STRUCTS ---------------------------------------------------------------------------------------------------------------------------------------------------

typedef struct {

    uint32_t *psp;                          // task's current Process Stack Pointer
    uint32_t *stack_bottom;                 // end of task's stack, used in stack overflow detection (stack canary stored there)
    uint32_t stack_size;                    // required stack size in words (32bit integers), only used during initialization
    void (*task_handler)(void);             // task's entry vector, only used during initialization
    kernel_task_priority_t priority_level;  // task priority level / scheduling rate, only used during initialization

} kernel_task_t;

//---- INTERNAL DATA ---------------------------------------------------------------------------------------------------------------------------------------------

static kernel_task_t    task[KERNEL_MAX_TASK_COUNT];    // task list
static uint32_t         task_count = 0;                 // size of the task list
static bool             kernel_is_running = false;      // guard preventing the creation of more tasks after the kernel is started
volatile kernel_time_t  kernel_time_ms = 0;             // milliseconds since kernel startup. Updated by the SysTick interrupt

//---- INTERNAL FUNCTION PROTOTYPES ------------------------------------------------------------------------------------------------------------------------------

static void __kernel_init(void);                            // switches the CPU to use the Main Stack in the kernel and the Process Stack when executing a task
void        __kernel_init_stack(uint32_t *stack);           // assembly side of __kernel_init()
uint32_t*   __kernel_switch_to_task(uint32_t *task_psp);    // performs the context switch from kernel to a task. Retreives its execution context from its Process Stack (implemented in assembly)
static void __kernel_task_exit_trap(void);                  // if the user returns from the task, it gets caught in this continuously yielding function, preventing a lockup

void __attribute__((noreturn)) __kernel_enter_fatal_handler(uint8_t task_id, kernel_exception_frame_t *exception_frame);    // entry stub for the application's kernel_fatal_handler
void kernel_fatal_handler(const uint8_t task_id, const kernel_exception_frame_t *exception_frame);

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// resumes execution of a task specified by its task id
static inline void __kernel_resume_task(uint8_t task_id) {

    // resume execution of a task with the given task_id and store the new Process Stack Pointer after it yields
    task[task_id].psp = __kernel_switch_to_task(task[task_id].psp);

    // check if the stack canary was overwritten and raise a fatal fault if that happened
    // the canary sits at the bottom of the task's stack. Overwriting it means the task overflowed its stack to the adjacent task's stack
    if (*task[task_id].stack_bottom != KERNEL_STACK_CANARY_VALUE) __kernel_enter_fatal_handler(task_id, (kernel_exception_frame_t*)(task[task_id].psp + 9));
}

//---- INITIALIZATION FUNCTIONS ----------------------------------------------------------------------------------------------------------------------------------

// creates a new kernel task and returns its task id. Returns KERNEL_TASK_ID_UNDEFINED if the task creation fails
// CAUTION: task creation while the kernel is running is prohibited (after calling kernel_start())
uint8_t kernel_create_task(void (*task_handler)(void), uint32_t stack_size, kernel_task_priority_t priority_level) {

    if (kernel_is_running) return KERNEL_TASK_ID_UNDEFINED;                     // task queue is static for performance reasons. Altering it while the kernel is running is prohibited
    if (task_count >= KERNEL_MAX_TASK_COUNT) return KERNEL_TASK_ID_UNDEFINED;   // task list already full

    if (priority_level > KERNEL_PRIORITY_4096) priority_level = KERNEL_PRIORITY_4096;

    task[task_count].stack_size = stack_size + 17;      // at least 17 words of stack space are needed for storing the execution context
    task[task_count].priority_level = priority_level;
    task[task_count].task_handler = task_handler;

    return (task_count++);
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// starts the RTOS kernel. Never returns after calling
void __attribute__((noreturn)) kernel_start(uint32_t core_clock_frequency_hz) {

    __kernel_init();        // kernel stack initialization. Returns operating in Handler mode and using the Main Stack Pointer

    if (task_count == 0) while (1);      // no tasks to run

    //- - TASK STACK INITIALIZATION - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

    // calculate total required stack size of all tasks
    uint32_t task_stack_size_sum = 0;
    for (int task_index = 0; task_index < task_count; task_index++) task_stack_size_sum += task[task_index].stack_size;

    // allocate stack 
    uint32_t task_stack[task_stack_size_sum];
    uint32_t *stack_bot = task_stack;

    // initialize task stacks. Preload the task's stack frames
    for (int task_index = 0; task_index < task_count; task_index++) {
        
        // set the task Process Stack Pointer to the end of the task's stack and allocate 17 words for preloading the exception frame
        uint32_t* task_psp = stack_bot + task[task_index].stack_size - 17;

        // we need to preload the exception frame with data to be retreived by the __kernel_switch_to_task() function to properly enter into the task entry point
        *(task_psp + 16) = (uint32_t) 0x01000000;                                   // this becomes the PSR (Program Status Register) upon first entry to the task (only Thumb bit set, no flags yet)
        *(task_psp + 15) = (uint32_t) task[task_index].task_handler;                // this becomes the Program Counter upon first entry to the task (task entry point)
        *(task_psp + 14) = (uint32_t) __kernel_task_exit_trap;                      // this becomes the LR upon first entry to the task. Returning from the task will automatically trap it in an perpetual yield, preventing a HardFault
        *(task_psp +  8) = (uint32_t) KERNEL_EXC_RETURN_TO_THREAD_MODE_USE_PSP;     // this becomes the LR before entry to the task. Branching to this value will cause the processor to pop the exception frame and restore the process state and continue execution in Thread mode
        // the rest of the exception frame is general purpose registers and they remain unitialized until being saved after switching from the task
        
        // store the stack canary at the end of the task's stack
        // if the task overflows its stack, this value gets overwritten and the kernel detects it
        *(stack_bot + 0) = KERNEL_STACK_CANARY_VALUE;
        
        task[task_index].psp = task_psp;
        task[task_index].stack_bottom = stack_bot;

        stack_bot += task[task_index].stack_size;   // advance the bottom of the available stack. task 0 is at the top, task 1 under it and so on ..
    }

    //- - SYSTEM TIMER (SysTick) AND INTERRUPT INITIALIZATION - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

    // init the SysTick timer to generate an interrupt every millisecond
    SysTick_Config(core_clock_frequency_hz / 1000);
    NVIC_SetPriority(SysTick_IRQn, 15);

    // set SVC priority to low
    NVIC_SetPriority(SVCall_IRQn, 15);

    //- - SCHEDULER TASK QUEUE INITIALIZATION - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

    // reduce to highest priority to reduce scheduler overhead if the lower priority values are unused (no tasks at this level)
    // a lower level task always executes 16x as often as a higher level one. Shifting the priorities lower makes sure the inner scheduler loop is utilized leading to a more efficient execution
    while (1) {
        
        // check if the KERNEL_PRIORITY_1 level is unused
        bool no_level_1_tasks = true;
        for (int task_index = 0; task_index < task_count; task_index++) {

            if (task[task_index].priority_level == KERNEL_PRIORITY_1) {
                
                no_level_1_tasks = false;
                break;
            }
        }

        // priorities reduced to lowest level, done
        if (no_level_1_tasks == false) break;

        // reduce priority level of all tasks
        for (int task_index = 0; task_index < task_count; task_index++) task[task_index].priority_level--;
    }
    
    // count how many tasks are in each priority level and fill task queues of each prioriy level
    uint8_t task_queue_size[4] = {0};
    uint8_t task_queue[4][KERNEL_MAX_TASK_COUNT];
    for (int task_index = 0; task_index < task_count; task_index++) {

        uint8_t priority_level = task[task_index].priority_level;                       // get the task's priority level
        task_queue[priority_level][task_queue_size[priority_level]++] = task_index;     // add the task index to that priority level's queue and increment its size
    }

    //- - MAIN KERNEL LOOP - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

    uint32_t tick_counter = 0;  // tick counter used for scheduling tasks with varying priority levels

    // always execute task 0 first regardless of its priority level
    // this allows the application to initialize a debug interface first and then report a potential fault while another task initializes
    __kernel_resume_task(0);

    while (1) {

        // execute all tasks with KERNEL_PRIORITY_1 each tick
        for (uint8_t pos = 0; pos < task_queue_size[0]; pos++) __kernel_resume_task(task_queue[0][pos]);

        tick_counter++;

        // execute all tasks with KERNEL_PRIORITY_16 every 16 ticks
        if ((tick_counter & 0xf) == 0) {

            for (uint8_t pos = 0; pos < task_queue_size[1]; pos++) __kernel_resume_task(task_queue[1][pos]);

            // execute all tasks with KERNEL_PRIORITY_256 every 256 ticks
            if ((tick_counter & 0xff) == 0) {

                for (uint8_t pos = 0; pos < task_queue_size[2]; pos++) __kernel_resume_task(task_queue[2][pos]);

                // execute all tasks with KERNEL_PRIORITY_4096 every 4096 ticks
                if ((tick_counter & 0xfff) == 0) {

                    for (uint8_t pos = 0; pos < task_queue_size[3]; pos++) __kernel_resume_task(task_queue[3][pos]);

                    tick_counter = 0;   // reset the tick counter to make sure it wraps safely
                }
            }
        }
    }

    //- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 
}

//---- TASK EXECUTION CONTROL FUNCTIONS --------------------------------------------------------------------------------------------------------------------------

// suspends current task for the specified time. Yields execution to the kernel in the process
void kernel_sleep_ms(kernel_time_t duration_ms) {

    kernel_time_t start = kernel_get_time_ms();

    do {

        kernel_yield();

    } while (kernel_get_time_since_ms(start) < duration_ms);
}

//---- BASIC TIME-KEEPING FUNCTIONS ------------------------------------------------------------------------------------------------------------------------------

// returns time since start [us] (executes much slower compared to kernel_get_time_ms())
uint64_t kernel_get_time_us(void) {

    uint32_t irq_status = __get_PRIMASK();
    __disable_irq();    // disable interrupts to avoid corrupted values

    // read the completed milliseconds + 1 and subtract the remaining time calculated from the progress of the SysTick timer
    uint64_t time_us = (((uint64_t)kernel_get_time_ms() + 1) * 1000) - (SysTick->VAL * 1000 / SysTick->LOAD);

    __set_PRIMASK(irq_status);   // return the interrupt enable to the previous value 

    return (time_us);
}

//---- INTERNAL FUNCTIONS ----------------------------------------------------------------------------------------------------------------------------------------

// switches the CPU to use the Main Stack in the kernel and the Process Stack when executing a task
static void __kernel_init(void) {

    // __kernel_init_stack() sets the current stack to the Process Stack, then triggers the Supervisor Call interrupt which pushes the process state 
    // onto the Process Stack. After returning, the kernel now runs in the Main Stack.
    // We need to pass a dummy task stack to the function to simulate returning from a task before switching to a Main Stack
    uint32_t dummy_task_stack[17];
    __kernel_init_stack(dummy_task_stack + 17);
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// if the user returns from the task, it gets caught in this continuously yielding function
static void __attribute__((noreturn)) __kernel_task_exit_trap(void) {

    while (1) kernel_yield();
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// entry stub for the application's kernel_fatal_handler. Automatically performs a system reset when the applications fault handler returns
// the application gets an opportunity to perform safety-critical functions and diagnostics before a system reset is performed
void __attribute__((noreturn)) __kernel_enter_fatal_handler(uint8_t task_id, kernel_exception_frame_t *exception_frame) {

    kernel_fatal_handler(task_id, exception_frame);

    NVIC_SystemReset();
    while (1);
}

//- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - 

// default kernel_fatal_handler if the application does not define it
void __attribute__((weak)) kernel_fatal_handler(const uint8_t task_id, const kernel_exception_frame_t *exception_frame) {

    // do nothing and return
}

//---- INTERRUPT HANDLERS ----------------------------------------------------------------------------------------------------------------------------------------

// triggered every millisecond to increment the system time counter
void SysTick_Handler() {

    kernel_time_ms++;
}

//----------------------------------------------------------------------------------------------------------------------------------------------------------------
