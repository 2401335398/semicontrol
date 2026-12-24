
import time

# ==================== 寄存器地址 ====================

COMMAND = 0
STATUS = 1
SOURCE = 2
TARGET = 3
ALARM = 4
POSITION = 5

# ==================== 设备状态 ====================

IDLE = 0
RUNNING = 1
DONE = 2
FAULT = 3

# ==================== 控制命令 ====================

START = 1
RESET = 2

class DeviceError(Exception):
    """用于表示 Modbus 设备异常码。"""
    pass

class Robot:

    def __init__(
        self,
        duration=1.0,
        clock=time.monotonic
    ):

        # 寄存器初始值
        self.reg = [
            0,       # COMMAND
            IDLE,    # STATUS
            1,       # SOURCE
            101,     # TARGET
            0,       # ALARM
            1        # POSITION
        ]

        # 模拟机械臂完成动作所需的时间
        self.duration = duration

        # 允许注入时钟，方便单元测试
        self.clock = clock

        # 预计完成动作的时间
        self.finish_at = None

    # ==================== 状态推进 ====================

    def tick(self):

        # 不使用 sleep 阻塞整个模拟器
        # 而是根据时间判断动作是否完成
        if (
            self.reg[STATUS] == RUNNING
            and self.clock() >= self.finish_at
        ):

            # 工件到达目标位置
            self.reg[POSITION] = self.reg[TARGET]

            # 更新设备状态
            self.reg[STATUS] = DONE

            self.finish_at = None

    # ==================== 读取寄存器 ====================

    def read(self, address, count):

        self.tick()

        # Modbus 03读取数量限制
        if not 1 <= count <= 125:

            raise DeviceError(3)

        # 检查寄存器地址范围
        if (
            address < 0
            or address + count > len(self.reg)
        ):

            raise DeviceError(2)

        return self.reg[address:address + count]

    # ==================== 写入寄存器 ====================

    def write(self, address, value):

        self.tick()

        r = self.reg

        # 只有这三个寄存器允许写入
        if address not in (
            COMMAND,
            SOURCE,
            TARGET
        ):

            raise DeviceError(2)

        # 执行期间禁止修改参数或重复启动
        if r[STATUS] == RUNNING:

            raise DeviceError(6)

        # 写入搬运参数
        if address in (SOURCE, TARGET):

            r[address] = value

            return

        # ==================== RESET ====================

        if value == RESET:

            r[COMMAND] = 0

            r[STATUS] = IDLE

            r[ALARM] = 0

            self.finish_at = None

            # 注意：复位不改变工件实际位置
            return

        # ==================== START ====================

        # 只允许空闲设备启动
        if value != START or r[STATUS] != IDLE:

            raise DeviceError(3)

        r[COMMAND] = START

        # 检查工件是否位于指定起点
        # 同时禁止起点和终点相同
        if (
            r[SOURCE] != r[POSITION]
            or r[SOURCE] == r[TARGET]
        ):

            r[STATUS] = FAULT

            r[ALARM] = 1

            # 寄存器写入成功，但业务执行失败
            return

        # 启动机械臂
        r[STATUS] = RUNNING

        # 记录预计完成时间
        self.finish_at = (
            self.clock() + self.duration
        )