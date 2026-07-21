cmake_minimum_required(VERSION 3.5)
project(srdk2_client)

set(CMAKE_C_STANDARD 99)

find_package(ament_cmake REQUIRED)
find_package(rcl REQUIRED)
find_package(rclc REQUIRED)
find_package(std_msgs REQUIRED)
find_package(rmw_microxrcedds REQUIRED)

add_executable(subscriber subscriber.c)
ament_target_dependencies(subscriber rcl rclc std_msgs rmw_microxrcedds)

add_executable(publisher publisher.c)
ament_target_dependencies(publisher rcl rclc std_msgs rmw_microxrcedds)

add_executable(ftl ftl.c)
ament_target_dependencies(ftl rcl rclc std_msgs rmw_microxrcedds)

install(TARGETS subscriber publisher ftl DESTINATION lib/${PROJECT_NAME})

ament_package()
