/**************************************************************************************************
 * @file    gcc_compat.h
 * @brief   Auto-included GCC compatibility shims for Keil ARMCC5-targeted SDK/demo code.
 *
 * Injected via `-include` by tools/gcc_build/mk/toolchain.mk so Keil demos can compile
 * under arm-none-eabi-gcc without modifying upstream SDK headers or breaking Keil builds.
 **************************************************************************************************/

#ifndef TOOLS_GCC_BUILD_PORT_GCC_COMPAT_H_
#define TOOLS_GCC_BUILD_PORT_GCC_COMPAT_H_

#if defined(__GNUC__)

#ifndef __align
#define __align(x) __attribute__((aligned(x)))
#endif

#endif /* defined(__GNUC__) */

#endif /* TOOLS_GCC_BUILD_PORT_GCC_COMPAT_H_ */
