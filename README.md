# Micro Communication Middleware for Robothands

## Partition Setting
```sh
cp microros/firmware/include/* $(Partition Path)/lib
cp microros/firmware/libmicroros.a $(Partition Path)/microros
cp microros_custom_transport* $(Partition Path)/src/
cp current.c $(Partition Path)/src/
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
