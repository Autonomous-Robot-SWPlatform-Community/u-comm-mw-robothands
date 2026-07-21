set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_CROSSCOMPILING 1)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# RTWORKS2 크로스컴파일러 (docker 안에 /opt/toolchain으로 마운트 — 파티션 빌드와 동일 툴체인)
set(TOOLCHAIN_PREFIX "/opt/toolchain/bin/arm-none-eabi-")
set(CMAKE_C_COMPILER   ${TOOLCHAIN_PREFIX}gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_PREFIX}g++)
set(CMAKE_AR           ${TOOLCHAIN_PREFIX}ar CACHE FILEPATH "Archiver")

# STM32MP157D-EV1: Cortex-A7 — 파티션 BSP_ARCH_FLAGS(misc/cmake/stm32mp157d-ev1.cmake)와 일치시킬 것
set(CPU_FLAGS "-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard")
set(OPT_FLAGS "-O2 -ffunction-sections -fdata-sections -fno-exceptions -nostdlib")

# CLOCK_MONOTONIC=4: RTWORKS POSIX 레이어의 clock id — 없으면 rcl 타이머 init이 TIMEOUT
set(CMAKE_C_FLAGS_INIT
    "-std=c11 ${CPU_FLAGS} ${OPT_FLAGS} -DCLOCK_MONOTONIC=4")
set(CMAKE_CXX_FLAGS_INIT
    "-std=c++14 ${CPU_FLAGS} ${OPT_FLAGS} -fno-rtti -DCLOCK_MONOTONIC=4")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
