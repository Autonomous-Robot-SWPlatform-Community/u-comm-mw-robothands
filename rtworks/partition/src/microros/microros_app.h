#ifndef MICROROS_APP_H
#define MICROROS_APP_H

/* 보드/agent 네트워크 설정 — partition/apply.sh 가 env.local 로 microros_netcfg.h 를 생성한다.
 * 생성 파일이 없으면 아래 기본값(문서용 예시 주소)을 쓴다. */
#if defined(__has_include)
#if __has_include("microros_netcfg.h")
#include "microros_netcfg.h"
#endif
#endif
#ifndef MICROROS_CLIENT_IP
#define MICROROS_CLIENT_IP      "192.0.2.50"
#endif
#ifndef MICROROS_CLIENT_NETMASK
#define MICROROS_CLIENT_NETMASK "255.255.255.0"
#endif
#ifndef MICROROS_CLIENT_GW
#define MICROROS_CLIENT_GW      "192.0.2.1"
#endif
#ifndef MICROROS_AGENT_IP
#define MICROROS_AGENT_IP       "192.0.2.100"
#endif
#ifndef MICROROS_AGENT_PORT
#define MICROROS_AGENT_PORT     8888
#endif

/* micro-ROS publisher 앱 — ARINC 프로세스 엔트리로 spawn된다 (main.c 참조).
 * /rtworks_ping (std_msgs/Int32) 카운터를 10Hz publish. */
void microros_app_process(void);

#endif /* MICROROS_APP_H */
