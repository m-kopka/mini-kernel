# Mini Kernel

A deliberately simple, low-overhead real-time operating system ([RTOS](https://en.wikipedia.org/wiki/Real-time_operating_system)) kernel for ARM Cortex-M microcontrollers. 
It is designed to be easy to integrate into firmware projects across the Cortex-M family.

The project began in 2023 and has been refined through use in multiple projects. 
Its design prioritizes a small footprint, predictable [cooperative scheduling](https://en.wikipedia.org/wiki/Cooperative_multitasking), and straightforward integration over features that would add overhead or complexity.

The core is written in ARM Assembly using Cortex-M0 instructions, enabling upwards compatibility with the wider Cortex-M family.

## Features

-   Cooperative multitasking with four relative scheduling rates
-   Up to 32 statically allocated tasks
-   Non-blocking task delays with `kernel_sleep_ms()`
-   Millisecond and microsecond timekeeping utilities
-   Lightweight software timers
-   Stack-canary checks for task stack overflow detection
-   Fatal-fault callback for application diagnostics and safety actions
-   Compatibility with other CPU cores from the ARM Cortex-M family
-   Small code footprint: approximately 632 bytes on Cortex-M0+ with GCC `-Os` (912 bytes with `-O3`)
-   Designed by a human

## What is it for?

Mini Kernel is intended for embedded applications that need to perform several independent activities at different rates without building a complex scheduler around a traditional superloop.

For example, a device might need to process a communication interface, refresh a display, update control outputs, and blink status LEDs. 
With a superloop, each activity must return promptly so that the others can run. 
Blocking delays or long-running routines can delay the whole application.

Mini Kernel lets each activity run as a separate task. 
A task keeps its local execution state while it yields, and resumes from where it stopped when the scheduler selects it again. 
This makes firmware easier to divide into independent, reusable modules, while allowing tasks to wait without stopping other tasks from running.

Mini Kernel is best suited to applications with a known set of tasks that cooperate by yielding regularly. 
It is not a preemptive RTOS: a task that never yields can stall the entire system.

## Getting started

### 1. Add the source files

You can add the repository as a Git submodule:

``` sh
git submodule add https://github.com/m-kopka/mini-kernel.git lib/mini-kernel
```

The source files do not have to live in a `lib` directory. 
You can also copy the source files directly into your project.

### 2. Provide `platform.h`

Your project must provide a `platform.h` header that includes the CMSIS core header, usually through your vendor's device header. 
The kernel uses it to access Cortex-M core registers and definitions of your specific core.

For example, for an STM32G4 project:

``` c
#ifndef _PLATFORM_H_
#define _PLATFORM_H_

#include "stm32g4xx.h"  // internally includes "CMSIS/core_cm4.h"

#endif /* _PLATFORM_H_ */
```

You can include other common project headers here if that fits your project structure.

### 3. Check the exception vector table

The vector table must reference the following exception handler symbols:

-   `SysTick_Handler`
-   `SVC_Handler`
-   `HardFault_Handler`

These names follow the common CMSIS startup-file convention so any vendor's HAL library should work automatically.
The kernel uses SysTick for timekeeping and SVC to yield to the scheduler. 
Make sure your application or HAL does not also define conflicting handlers or take ownership of these interrupt handlers.

### 4. Create tasks and start the kernel

Register all tasks before calling `kernel_start()`. 
The kernel starts the first registered task immediately, regardless of its priority and then proceeds with normal scheduling.

``` c
#include "kernel.h"

void uart_task(void);
void led_task(void);

int main(void) {

    kernel_create_task(uart_task, 16, KERNEL_PRIORITY_1);
    kernel_create_task(led_task, 16, KERNEL_PRIORITY_256);

    kernel_start(F_CORE_HZ);

    // Not reached: kernel_start() does not return.
    while (1);
}

void uart_task(void) {

    uart_init();

    while (1) {
        if (uart_get_rx_count() > 0) {
            char message[128];
            uart_read(message, sizeof(message));
            printf("You said: %s\n", message);
        }

        kernel_yield();
    }
}

void led_task(void) {

    gpio_set_dir(LED_GPIO, GPIO_DIR_OUTPUT);

    while (1) {
        gpio_toggle(LED_GPIO);
        kernel_sleep_ms(500);
    }
}
```

The example is illustrative: functions such as `uart_init()`, `gpio_toggle()`, and the constant `F_CORE_HZ` must be supplied by your application or platform.

## Task scheduling

Mini Kernel uses cooperative [Round-Robin](https://en.wikipedia.org/wiki/Round-robin_scheduling) scheduling with four priority levels. 
Priorities represent **relative scheduling rates**, not preemption or execution urgency. 
Each level runs 16 times less often than the preceding level.

| Priority | Macro | Relative scheduling rate |
|---:|---|---|
| 0 | `KERNEL_PRIORITY_1` | Every scheduler tick |
| 1 | `KERNEL_PRIORITY_16` | Every 16 ticks |
| 2 | `KERNEL_PRIORITY_256` | Every 256 ticks |
| 3 | `KERNEL_PRIORITY_4096` | Every 4096 ticks |

Tasks at a given level are scheduled in Round-Robin order. 
The scheduler's tick is a scheduling unit, not a fixed duration in milliseconds. 
The time between executions depends on how long tasks take to run and yield.

> The first registered task (task ID `0`) runs first during startup regardless of its configured priority. 
> This can be used to initialize a debug interface before other tasks start and report their potential faults during initialization.

### Yielding and sleeping

A task must yield to let other tasks run:

``` c
kernel_yield();
```

`kernel_yield()` saves the current task's execution context and lets the scheduler select another task.

To wait for a duration without blocking other tasks, use:

``` c
kernel_sleep_ms(500);
```

The task repeatedly yields until the requested duration has elapsed. 

> **Important:** If a task enters an infinite loop without yielding, the scheduler cannot run other tasks. 
> Use watchdog protection where a stalled application must recover automatically.

> **Warning:** Never call `kernel_yield()`, while executing an interrupt handler or while interrupts are disabled. 
> The processor cannot execute the yield, escalating to a HardFault exception.
> If you yield in a function, that may potentially be called from an interrupt handler, make sure to check `kernel_in_task()` first (`if (kernel_in_task()) kernel_yield();`).

### Handling long-running work

Split time-consuming operations into smaller chunks and yield between them. 
This is especially useful for large transfers performed without DMA or interrupt-driven I/O.

``` c
void display_task(void) {

    display_init();

    while (1) {
        for (int chunk = 0; chunk < CHUNK_COUNT; chunk++) {
            write_chunk(chunk);
            kernel_yield();
        }

        kernel_sleep_ms(17);  // Approximately 60 updates per second.
    }
}
```

## Timekeeping

The kernel's millisecond system timer starts when `kernel_start()` initializes SysTick. 
The time API uses `kernel_time_t`, which is equivalent to `uint32_t`. 
The millisecond counter wraps after approximately 49.7 days.

``` c
kernel_time_t kernel_get_time_ms(void);
kernel_time_t kernel_get_time_since_ms(kernel_time_t since);
uint32_t kernel_get_time_us(void);
```

-   `kernel_get_time_ms()` returns the millisecond counter.
-   `kernel_get_time_since_ms(since)` returns the elapsed milliseconds since a previously captured timestamp, using unsigned wraparound-safe arithmetic.
-   `kernel_get_time_us()` provides a microsecond estimate based on the system timer. Its resolution and accuracy depend on the clock and timer configuration.

Example:

``` c
void do_a_thing(void) {

    kernel_time_t start = kernel_get_time_ms();

    start_the_thing();
    while (!the_thing_is_done()) kernel_yield();

    kernel_time_t elapsed = kernel_get_time_since_ms(start);
    printf("The operation took %lu ms.\n", elapsed);
}
```

## Software timers

The software timer API provides elapsed-time and timeout checks without running a background timer service. 
A timer stores a timestamp and duration; its state changes only when the application calls the API.

``` c
void kernel_timer_start(kernel_timer_t *timer, kernel_time_t duration_ms);
void kernel_timer_stop(kernel_timer_t *timer);
bool kernel_timer_is_running(const kernel_timer_t *timer);
kernel_time_t kernel_timer_get_time_ms(const kernel_timer_t *timer);
bool kernel_timer_is_expired(const kernel_timer_t *timer);
```

Example: send a message and wait for a response, with a timeout:

``` c
bool establish_connection(void) {

    transmit_message();

    kernel_timer_t timeout_timer;
    kernel_timer_start(&timeout_timer, 10);

    while (!response_received()) {
        kernel_yield();
        if (kernel_timer_is_expired(&timeout_timer)) return false;
    }

    return true;
}
```

## Fatal-fault handling

The kernel handles HardFault exceptions and detected task stack-canary corruption as fatal faults. 
Before the kernel resets the processor, it calls an application-overridable callback:

``` c
void kernel_fatal_handler(const uint8_t task_id, const kernel_exception_frame_t *exception_frame);
```

The kernel provides a weak default implementation, so the application does not have to define this function. 
If you override it, use it for diagnostics or to place hardware in a safe state. 
**Do not call `kernel_fatal_handler()` directly**; it is a callback invoked by the kernel.

`task_id` identifies the task whose stack canary was corrupted. 
It is `KERNEL_TASK_ID_UNDEFINED` when the fault cannot be attributed to a specific task, such as a HardFault.

The exception frame contains the hardware-stacked CPU registers captured at exception entry: `r0`--`r3`, `r12`, `lr`, `pc`, and `psr`. 
Depending on the fault, the frame or the state it describes may not be reliable if the fault resulted in a corrupted stack pointer.

Example override:

``` c
void kernel_fatal_handler(const uint8_t task_id, const kernel_exception_frame_t *exception_frame) {

    // Put safety-critical hardware into a safe state.
    stop_the_motor();
    if (about_to_explode()) dont();

    // Report diagnostics
    if (task_id == KERNEL_TASK_ID_UNDEFINED) uart_write_polling("HardFault\n");
    else uart_write_polling("Task stack overflow\n");

    // The kernel resets the processor after this function returns.
}
```

> **Fault-handler limitation:** During HardFault handling, the processor is executing a fault exception that cannot be preempted by normal interrupts. 
> Interrupt-driven diagnostic output may therefore fail to complete. 
> Prefer polling-based output in this callback when diagnostics must be transmitted before reset.

### Task stack overflow detection

Each task receives the stack space requested when it is registered. 
The kernel places a canary value at the bottom of each task's stack and checks it when a task yields. 
If the canary is corrupted, the kernel treats this as a fatal fault.

A stack overflow can overwrite adjacent task data or execution context, so the kernel resets rather than attempting to continue in a potentially corrupted state. 
Choose stack sizes carefully; the canary detects some stack overflows but is not a substitute for appropriate stack sizing and testing.

## Design choices

### Cooperative rather than preemptive scheduling

Mini Kernel only switches tasks when the running task yields. 
This keeps the implementation small and gives each task control over when it yields, which can simplify timing-sensitive peripheral code.

The trade-off is that every task must yield regularly. 
A task that fails to yield can stall the whole system. 
Use this kernel when the application's tasks are under your control and can be designed to cooperate.

Cooperative scheduling also reduces the risk of tasks producing race conditions while updating shared data. 

### Static task list

Tasks are registered before the kernel starts. 
Task creation after `kernel_start()` is not supported, and task resources are not reclaimed for reuse if a task stops running.

This avoids the overhead and complexity of dynamic task creation and suits firmware with a fixed set of activities, while enabling certain performance optimizations.

### Small scheduler with relative rates

The scheduler uses [Round-Robin](https://en.wikipedia.org/wiki/Round-robin_scheduling) queues with four relative scheduling rates instead of a more complex deadline-based algorithm. 
This is intended for applications with a fixed set of periodic or event-checking tasks where predictable relative execution frequency is more useful than deadline scheduling.

The rate levels let frequently updated tasks run often while less time-sensitive tasks run less often, reducing unnecessary polling by background tasks.

## Limitations and integration notes

-   The kernel is cooperative, not preemptive. Every task must yield regularly.
-   All tasks run in privileged mode to have full hardware access and there is no memory-protection or isolation mechanism.
-   Task registration is static and must happen before `kernel_start()`.
-   The kernel uses SysTick, SVC, and HardFault handlers. Check for conflicts with your application and HAL.
-   Timing depends on task execution time and scheduler activity. `kernel_sleep_ms()` is not a hard real-time deadline guarantee.

## API reference

The main public functions are:

``` c
uint8_t kernel_create_task(void (*task_handler)(void), uint32_t stack_size, kernel_task_priority_t priority_level);
void kernel_start(uint32_t core_clock_frequency_hz);

void kernel_yield(void);
void kernel_sleep_ms(kernel_time_t duration_ms);

kernel_time_t kernel_get_time_ms(void);
kernel_time_t kernel_get_time_since_ms(kernel_time_t since);
uint64_t kernel_get_time_us(void);

void kernel_timer_start(kernel_timer_t *timer, kernel_time_t duration_ms);
void kernel_timer_stop(kernel_timer_t *timer);
bool kernel_timer_is_running(const kernel_timer_t *timer);
kernel_time_t kernel_timer_get_time_ms(const kernel_timer_t *timer);
bool kernel_timer_is_expired(const kernel_timer_t *timer);
```

See `kernel.h` for the full declarations, types, priority
definitions, timer API, and detailed documentation.

## License

This project is licensed under the MIT License.
See the [LICENSE](LICENSE) file for details.
