import rclpy
from rclpy.node import Node
from rclpy.qos import QoSProfile, ReliabilityPolicy, HistoryPolicy
from std_msgs.msg import Int64


class PingPongRelay(Node):
    """평범한 ROS 2 노드(rclpy) — stm32mp1 micro-ROS 클라이언트의
    rtworks_ping 을 그대로 rtworks_pong 으로 되돌린다.
    micro-ROS Agent가 이미 클라이언트 토픽을 네이티브 DDS에 올려두므로,
    이 노드는 XRCE-DDS/rmw_microxrcedds가 전혀 필요 없다."""

    def __init__(self):
        super().__init__("rtworks_ping_pong_relay")
        # pong 퍼블리셔는 RELIABLE로 둔다: DDS 매칭 규칙상 RELIABLE reader는 RELIABLE
        # writer가 있어야 매칭되지만, RELIABLE writer는 BEST_EFFORT reader와도 호환되므로
        # 이 writer 하나로 4가지 QoS 모드(BEST_EFFORT/RELIABLE x AUTOREAD 여부)를 전부 커버한다.
        pub_qos = QoSProfile(
            reliability=ReliabilityPolicy.RELIABLE,
            history=HistoryPolicy.KEEP_LAST,
            depth=10,
        )
        # ping 구독은 BEST_EFFORT 유지 (stm32mp1의 ping 퍼블리셔가 항상 BEST_EFFORT).
        sub_qos = QoSProfile(
            reliability=ReliabilityPolicy.BEST_EFFORT,
            history=HistoryPolicy.KEEP_LAST,
            depth=10,
        )
        self.pub = self.create_publisher(Int64, "rtworks_pong", pub_qos)
        self.sub = self.create_subscription(Int64, "rtworks_ping", self.on_ping, sub_qos)
        self.n = 0
        self.get_logger().info("relay ready: rtworks_ping(BEST_EFFORT) -> rtworks_pong(RELIABLE)")

    def on_ping(self, msg: Int64):
        self.pub.publish(msg)
        self.n += 1
        if self.n <= 5 or self.n % 50 == 0:
            self.get_logger().info(f"relayed {self.n} messages (last data={msg.data})")


def main():
    rclpy.init()
    node = PingPongRelay()
    try:
        rclpy.spin(node)
    finally:
        node.destroy_node()
        rclpy.shutdown()


if __name__ == "__main__":
    main()
