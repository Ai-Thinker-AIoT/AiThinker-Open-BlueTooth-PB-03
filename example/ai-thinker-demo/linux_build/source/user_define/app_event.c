/**************************************************************************************************
 * @file    app_event.c
 * @brief   Lightweight publish-subscribe event bus implementation (zero SDK dependencies).
 **************************************************************************************************/

#include "app_event.h"

static app_evt_handler_t s_handlers[APP_EVENT_MAX_HANDLERS];
static size_t s_handler_count = 0u;

void app_event_init(void)
{
    for (size_t i = 0u; i < APP_EVENT_MAX_HANDLERS; i++)
    {
        s_handlers[i] = NULL;
    }
    s_handler_count = 0u;
}

bool app_event_register(app_evt_handler_t handler)
{
    if (handler == NULL)
    {
        return false;
    }

    for (size_t i = 0u; i < s_handler_count; i++)
    {
        if (s_handlers[i] == handler)
        {
            return false;
        }
    }

    if (s_handler_count >= APP_EVENT_MAX_HANDLERS)
    {
        return false;
    }

    s_handlers[s_handler_count++] = handler;
    return true;
}

void app_event_unregister(app_evt_handler_t handler)
{
    if (handler == NULL)
    {
        return;
    }

    for (size_t i = 0u; i < s_handler_count; i++)
    {
        if (s_handlers[i] == handler)
        {
            for (size_t j = i; (j + 1u) < s_handler_count; j++)
            {
                s_handlers[j] = s_handlers[j + 1u];
            }
            s_handler_count--;
            s_handlers[s_handler_count] = NULL;
            return;
        }
    }
}

void app_event_notify(app_evt_type_t type, const void *data)
{
    for (size_t i = 0u; i < s_handler_count; i++)
    {
        if (s_handlers[i] != NULL)
        {
            s_handlers[i](type, data);
        }
    }
}
