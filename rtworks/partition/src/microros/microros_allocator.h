#ifndef MICROROS_ALLOCATOR_H
#define MICROROS_ALLOCATOR_H

#include <rcutils/allocator.h>

/* newlib malloc/free 기반 rcutils allocator (파티션 힙 = RW 잔여 전체) */
rcutils_allocator_t microros_get_allocator(void);

#endif /* MICROROS_ALLOCATOR_H */
