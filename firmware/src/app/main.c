#include "app_tasks.h"
#include "task.h"

#include <at32f423.h>

void radio_panic(void)
{
    __disable_irq();
    for (;;) {
        __WFI();
    }
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    (void)name;
    radio_panic();
}

int main(void)
{
    board_init();
    RadioConfig radio_config;
    task_ui_start(&radio_config);
    task_device_start();
    task_input_start();
    task_radio_start(radio_config);
    __enable_irq();
    vTaskStartScheduler();
    radio_panic();
}
