/**************************************************************************************************
 * @file    bsp_log.h
 * @brief   Debug UART log initialization wrapper.
 **************************************************************************************************/

#ifndef LINUX_BUILD_BSP_LOG_H
#define LINUX_BUILD_BSP_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the debug log UART according to board_config.h. */
void bsp_log_init(void);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_BUILD_BSP_LOG_H */
