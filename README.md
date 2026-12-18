# Micro Communication Middleware for Robothands

## Partition Setting
```sh
cp microros/firmware/include/* $(Partition Path)/lib
cp microros/firmware/libmicroros.a $(Partition Path)/lib/microros
cp microros_custom_transport* $(Partition Path)/src/
cp current.c $(Partition Path)/src/
cp rtworks.json $(Builder Path)/
cp build_config.json $(Builder Path)/
```


## micro-ROS Agent Setting
```sh
cd uros-agent
docker compose build micro-ros-agent-dev
docker compose up
docker compose exec micro-ros-agent-dev bash

# Docker 
ros2 run micro_ros_agent micro_ros_agent udp4 --port 8888 -v6
```

## host ROS2 App
```
source /opt/ros/humble/setup.bash
python3 test3.py
```

remote server 
```sh
git clone http://git.rtst.co.kr/rtos/common/remote

# Symbolic Link for TFTP
ln -sf ~/rtworks/builder/rtworks_merged.elf rtworks_merged.elf
ln -sf ~/rtworks/builder/load.scr load.scr

python3 remote.py -b t2080rdb
```

## rtworks
- host : ubuntu 22.04
- toolchain : arm-none-eabi-7.3.0_20230102_ubuntu20.04_x86_64.tar.xz
- kernel : prototype
- partition : prototype
- builder : master

## rtworks/ (RTWORKS2 micro-ROS client + SRDK-II Agent, 2026)
STM32MP157D-EV1(RTWORKS2) micro-ROS client, SRDK-II micro-ROS Agent, 측정 대시보드.
구성과 빌드 순서는 [rtworks/README.md](rtworks/README.md) 참조.

## ptp/ (linuxptp, PTP 시간동기)
upstream linuxptp master `dacf9dc`(v1.8 이후 64커밋, 2017-11-25) 소스. 빌드는 `make -C ptp/linuxptp`.
