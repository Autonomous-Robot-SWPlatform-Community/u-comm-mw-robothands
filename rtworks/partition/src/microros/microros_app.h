#ifndef MICROROS_APP_H
#define MICROROS_APP_H

/* micro-ROS publisher 앱 — ARINC 프로세스 엔트리로 spawn된다 (main.c 참조).
 * /rtworks_ping (std_msgs/Int32) 카운터를 10Hz publish. */
void microros_app_process(void);

#endif /* MICROROS_APP_H */
