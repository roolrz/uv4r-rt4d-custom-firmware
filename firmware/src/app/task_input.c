#include "app_tasks.h"
#include "queue.h"
#include "task.h"

enum { INPUT_QUEUE_LENGTH = 32 };
static StaticTask_t task_data;
static StackType_t stack[192];
static StaticQueue_t queue_data;
static uint8_t queue_storage[INPUT_QUEUE_LENGTH * sizeof(InputEvent)];
static QueueHandle_t queue;

void input_wait(TickType_t timeout)
{
    InputEvent event;
    /* Leave the event queued for panel_read, including its original timestamp. */
    (void)xQueuePeek(queue, &event, timeout);
}

bool input_read_event(InputEvent *event)
{
    return xQueueReceive(queue, event, 0) == pdTRUE;
}

static void task_input(void *argument)
{
    (void)argument;
    TickType_t wake = xTaskGetTickCount();
    uint32_t candidate = 0;
    uint32_t stable = 0;
    uint32_t ambiguous_before = 0;
    for (;;) {
        uint32_t raw = board_keys();
        uint32_t ambiguous = raw & KEY_AMBIGUOUS ? raw : 0u;
        uint32_t keys = ambiguous ? (stable & ~KEY_PTT) | (raw & KEY_PTT) : raw;
        bool changed = keys == candidate && keys != stable;
        if (changed) {
            stable = keys;
        }
        if (changed || ambiguous != ambiguous_before) {
            InputEvent event = {.keys = stable, .ambiguous = ambiguous, .at = xTaskGetTickCount()};
            if (xQueueSend(queue, &event, 0) != pdTRUE) {
                /* Resync held keys without replaying truncated press/release pairs. */
                xQueueReset(queue);
                event.resync = true;
                xQueueSend(queue, &event, 0);
            }
        }
        candidate = keys;
        ambiguous_before = ambiguous;

        if (!xTaskDelayUntil(&wake, pdMS_TO_TICKS(10))) {
            wake = xTaskGetTickCount();
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
}

void task_input_start(void)
{
    queue = xQueueCreateStatic(INPUT_QUEUE_LENGTH, sizeof(InputEvent), queue_storage, &queue_data);
    configASSERT(queue != NULL);
    configASSERT(xTaskCreateStatic(task_input, "task_input", sizeof stack / sizeof stack[0],
                                   NULL, INPUT_PRIORITY, stack, &task_data));
}
