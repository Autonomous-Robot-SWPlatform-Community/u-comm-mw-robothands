#include "microros_allocator.h"

#include <stdlib.h>

static void *mr_allocate(size_t size, void *state) {
  (void)state;
  return malloc(size);
}

static void mr_deallocate(void *pointer, void *state) {
  (void)state;
  free(pointer);
}

static void *mr_reallocate(void *pointer, size_t size, void *state) {
  (void)state;
  return realloc(pointer, size);
}

static void *mr_zero_allocate(size_t number_of_elements, size_t size_of_element,
                              void *state) {
  (void)state;
  return calloc(number_of_elements, size_of_element);
}

rcutils_allocator_t microros_get_allocator(void) {
  rcutils_allocator_t allocator = rcutils_get_zero_initialized_allocator();
  allocator.allocate = mr_allocate;
  allocator.deallocate = mr_deallocate;
  allocator.reallocate = mr_reallocate;
  allocator.zero_allocate = mr_zero_allocate;
  allocator.state = NULL;
  return allocator;
}
