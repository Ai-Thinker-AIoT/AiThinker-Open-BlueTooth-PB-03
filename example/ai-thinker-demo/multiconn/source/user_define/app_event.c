/**************************************************************************************************
    @file     app_event.c
    @brief    Application Event Layer implementation — lightweight publish-subscribe
              bridge between BLE stack callbacks and consumer modules (AT, LOG, etc.).

    Design:
      - Multi-subscriber model: handlers are called synchronously in
        registration order.
      - Zero heap allocation — all event data is passed by const pointer from
        stack-allocated structs at the call site.
      - No ISR context protection needed — BLE callbacks run in OSAL task
        context, same as the AT UART send path.

    Dependencies: app_event.h only. No SDK headers.
**************************************************************************************************/

#include "app_event.h"

/*==========================================================================
 * Local Variables
 *==========================================================================*/

static app_evt_handler_t m_handlers[APP_EVENT_MAX_HANDLERS];
static uint8_t           m_handler_count;

/*==========================================================================
 * Public API
 *==========================================================================*/

void app_event_init(void)
{
    uint8_t i;

    for (i = 0; i < APP_EVENT_MAX_HANDLERS; i++)
    {
        m_handlers[i] = NULL;
    }

    m_handler_count = 0;
}

void app_event_register(app_evt_handler_t handler)
{
    if (handler == NULL || m_handler_count >= APP_EVENT_MAX_HANDLERS)
    {
        return;
    }

    m_handlers[m_handler_count++] = handler;
}

void app_event_notify(app_evt_type_t type, const void* data)
{
    uint8_t i;

    for (i = 0; i < m_handler_count; i++)
    {
        if (m_handlers[i] != NULL)
        {
            m_handlers[i](type, data);
        }
    }
}
