import rclpy
from rclpy.node import Node
from builtin_interfaces.msg import Time

class TimeEchoNode(Node):
    def __init__(self):
        super().__init__('time_echo_node')

        # Subscriber 생성: '/current_time' 토픽 구독
        self.subscription = self.create_subscription(
            Time,
            '/current_time',
            self.listener_callback,
            10
        )

        # Publisher 생성: '/echo' 토픽으로 발행
        self.publisher = self.create_publisher(
            Time,
            '/echo',
            10
        )

        self.get_logger().info('Time Echo Node started')

    def listener_callback(self, msg):
        # 받은 메시지를 그대로 '/echo' 토픽으로 발행
        self.publisher.publish(msg)
        self.get_logger().info(f'Echoed time: sec={msg.sec}, nanosec={msg.nanosec}')

def main(args=None):
    rclpy.init(args=args)
    node = TimeEchoNode()
    rclpy.spin(node)
    node.destroy_node()
    rclpy.shutdown()

if __name__ == '__main__':
    main()
