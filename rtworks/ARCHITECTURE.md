## micro-ROS Client
micro-ROS client가 RTWORKS (ARINC653 기반 RTOS) 동작.
micro-ROS 의 hw 는 stm32mp157d 이다.
LWIP 의 UDP를 통해 DDS 통신을 한다.

## micro-ROS Agent
micro-ROS agent는 코아시아 넥셀에서 만든 SRDK-II 보드를 사용하고. linux위 docker 안에서 실행된다.
ssh root@192.0.2.100 로 접속ssh root@192.0.2.100 로 접속가능

refs 모드 대신 xml 을 사용하도록 하는게 좋을것 같고, QoS 를 새로 만들어서 적용하면 좋겠어.

