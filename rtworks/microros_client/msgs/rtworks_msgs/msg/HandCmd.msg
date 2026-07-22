# 로봇핸드 관절 명령 (샘플 커스텀 메시지)
# 고정 크기 필드만 사용 — micro-ROS에서 수신측 메모리 할당 불필요
int32 finger_id      # 손가락 index (0-4)
float32 position     # 목표 각도/위치 (rad)
float32 effort       # 힘 제한 (Nm)
int64 stamp_ns       # 송신측 타임스탬프 (ns)
