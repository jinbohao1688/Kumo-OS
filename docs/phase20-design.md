# 阶段 20 设计：按键事件接口与文本框控件

**状态**：设计稿（待授权实现）  
**日期**：2026-11-14  
**前置**：阶段 19 PS/2 键盘驱动（Decision-015）

---

## 1. 阶段目标与范围

把一个“只产出 ASCII 的键盘驱动”升级为“产出结构化按键事件的输入子系统”，
并在其上实现第一个文本输入控件。

**阶段 20 做**：
- 按键事件结构（键码、修饰键、ASCII、按下/释放）
- 有界 SPSC 事件环与 idle-loop 消费者
- 方向键、Home/End/Delete、Ctrl/Alt 的扩展码处理
- 窗口管理器持有的单一键盘焦点
- 文本框模型/渲染分离，支持插入、退格、删除、左右/Home/End
- READCHAR 兼容层，旧 shell 不改代码继续工作
- 宿主机纯核模糊测试 + 参考模型差分

**阶段 20 不做**（记入技术债）：
- 选区、剪贴板、撤销/重做、多行、滚屏、IME
- 光标闪烁定时器（第一版画静态光标块）
- typematic 软件重复、8042 初始化、LED 同步（沿用 Decision-015）
- 提高 PIT 频率以缩短 `K × T` 按键延迟（独立定时器/调度项目，见 3.5 节）
- 用户态 GUI 迁移（只保证事件接口不阻碍迁移）

---

## 2. 按键事件接口

### 2.1 事件结构

```c
typedef struct {
    uint16_t usage;     /* USB HID Usage Page 0x07 usage ID */
    uint8_t  ascii;     /* 0 = 该事件不携带可打印 ASCII */
    uint8_t  mods;      /* 事件发生瞬间的 MOD_* 位图 */
    uint8_t  flags;     /* KEY_FLAG_* */
    uint8_t  pressed;   /* 1 = make, 0 = break */
} key_event_t;

_Static_assert(sizeof(key_event_t) == 6,
               "key_event_t layout changed; update ring capacity math");
```

字段布局为 2 + 1 + 1 + 1 + 1 = 6 字节，`alignof == 2`，无尾部填充。
**任何字段增删都必须同步静态断言与第 3 节的容量计算。**

修饰键位图扩到 8 位，刚好放满一个 `uint8_t`：

| 位 | 含义 |
|----|------|
| 0 | 左 Shift |
| 1 | 右 Shift |
| 2 | Caps Lock 锁定态 |
| 3 | Caps 键物理按下（去抖） |
| 4 | 左 Ctrl |
| 5 | 右 Ctrl |
| 6 | 左 Alt |
| 7 | 右 Alt |

`flags` 第一版只定义：

- `KEY_FLAG_ASCII`：该事件携带可打印 ASCII，允许在“无 GUI 焦点”时路由给
  READCHAR 兼容层。

ASCII 仍由内核按当前 `mods` 查表产生，事件里同时带 `usage` 与 `ascii`，
消费者按需取用。选择 HID usage 而不是自定义枚举的原因：编码稳定、与未来
USB 键盘和用户态事件 ABI 对齐、方向键/编辑键不需要另造编号。

### 2.2 键码映射

主表（Set 1 0x00–0x7F）增加一张 `scancode → HID usage` 表，与现有
`scancode → ASCII` 表并列：

| Set 1 | 键 | HID usage |
|-------|----|-----------|
| 0x1E–0x26 | A–Z | 0x04–0x1D |
| 0x02–0x0B | 1–0 | 0x1E–0x27 |
| 0x1C | Enter | 0x28 |
| 0x01 | Esc | 0x29 |
| 0x0E | Backspace | 0x2A |
| 0x0F | Tab | 0x2B |
| 0x39 | Space | 0x2C |
| 0x1D / 0x9D | 左 Ctrl make/break | 0xE0 |
| 0x38 / 0xB8 | 左 Alt make/break | 0xE2 |
| 0x2A/0x36/0xAA/0xB6 | Shift make/break | 0xE1 / 0xE5 |

扩展码（E0 前缀）新增：

| Set 1 扩展 | 键 | HID usage | ASCII |
|-----------|----|-----------|-------|
| E0 48 / C8 | ↑ | 0x52 | 0 |
| E0 50 / D0 | ↓ | 0x51 | 0 |
| E0 4B / CB | ← | 0x50 | 0 |
| E0 4D / CD | → | 0x4F | 0 |
| E0 47 / C7 | Home | 0x4A | 0 |
| E0 4F / CF | End | 0x4D | 0 |
| E0 53 / D3 | Delete | 0x4C | 0 |
| E0 1D / 9D | 右 Ctrl | 0xE4 | 0 |
| E0 38 / B8 | 右 Alt | 0xE6 | 0 |
| E0 1C / 9C | 小键盘 Enter | 0x58 | 0 |
| E0 35 / B5 | 小键盘 / | 0x54 | `'/'` |
| E0 37 / B7 | Print Screen | 0x46 | 0 |
| E0 2A/36/AA/B6 | 假 Shift | — | 0（丢弃，不改 mods） |

E1 Pause 序列继续整体吞掉，不产事件。

### 2.3 E0/E1 状态机扩展

状态集合不变（`KBD_NORMAL`、`KBD_E0`、`KBD_E1_*`），只把 `KBD_E0` 的
“扩展码表查询”从当前的空处理升级为：

1. `E0 2A/36/AA/B6` → 返回，不改 `mods`；
2. `E0 1D/9D`、`E0 38/B8` → 更新左右 Ctrl/Alt 位，产对应修饰键事件；
3. 扩展编辑键/方向键/小键盘键 → 产事件（`ascii` 按上表）；
4. 未知扩展码 → 返回，不产字符、不改状态。

**有界性论证保持**：每个输入字节最多推进一次状态；`KBD_E0` 状态只消费
一个字节就回到 `KBD_NORMAL`；E1 子状态失配时用“循环 + 单一重投递标志”，
不递归。事件产出上限为每字节 1 个（修饰键/普通键），ASCII 仍至多 1 个。

---

## 3. 事件环与 SPSC 规则

### 3.1 环定义

```c
#define KEY_RING_SIZE 64          /* 2 的幂，便于用 & 取模 */
static key_event_t key_ring[KEY_RING_SIZE];
static volatile uint32_t key_head;   /* IRQ1 只写 */
static volatile uint32_t key_tail;   /* idle 消费者只写 */
static volatile uint32_t key_drop_count;
```

- 槽位数 64，`head == tail` 表示空，**可用容量为 63 个事件**（保留一格
  区分空/满）。
- 内存：`64 × 6 = 384` 字节；加两个索引共 392 字节，小于 1KB。
- 索引：`next = (idx + 1) & (KEY_RING_SIZE - 1)`。

### 3.2 生产者（IRQ1）

```c
uint32_t next = (key_head + 1) & (KEY_RING_SIZE - 1);
if (next == key_tail) { key_drop_count++; return; }
key_ring[key_head] = ev;
__asm__ volatile("" ::: "memory");   /* 先写数据，再推进 head */
key_head = next;
```

IRQ 路径约束与阶段 19 完全一致：一次 `inb`、零 `outb`、零分配、零串口
输出、零阻塞、无无界循环。

### 3.3 消费者（idle loop，IF=0 的有界泵）

```c
if (key_tail == key_head) return;
key_event_t ev = key_ring[key_tail];
__asm__ volatile("" ::: "memory");   /* 先读数据，再推进 tail */
key_tail = (key_tail + 1) & (KEY_RING_SIZE - 1);
```

- 消费者运行在 **idle loop，保持 IF=0**：不增加 `sti`。idle 循环每轮在泵之前
  显式 `cli`，使 IF=0 成为确定状态（`task_yield()` 返回时本来就是 IF=0；
  但 `wm_flush_dirty()` 末尾会 `sti`，所以需要在下一轮泵前重新 `cli`）。
- 每轮最多取 32 个事件；泵的 cli 窗口上界是 32 次环读 + 32 次分发，远小于
  一次窗口重绘，不会引入新的大延迟。IRQ1/IRQ12 在该窗口内被屏蔽，这是
  “有界泵”的代价，也是 SPSC 规则仍然保留的原因。
- **SPSC 规则继续保留**（防未来改动）：即使当前 IF=0 使生产者无法在泵期间
  运行，IRQ 仍只写 `key_head`、消费者仍只写 `key_tail`，先写数据再推进 head、
  先读数据再推进 tail，`volatile` + 编译器屏障。若将来把泵移到 IF=1 上下文，
  这套规则仍然成立。
- **SPSC 不变量**：IRQ 只写 `key_head`，消费者只写 `key_tail`；两侧都不写
  对方的索引。单核上 IRQ 可以抢占消费者，但生产者只推进 head，不会破坏
  消费者正在读的槽位；消费者推进 tail 时，生产者最多看到“更空”的环。
- `volatile` 只保证不被缓存进寄存器；编译器屏障保证数据写入/读取不被
  重排到索引更新之后/之前。**不依赖 `cli`**，因为两个索引各有一个写者。
- 若将来出现第二个消费者（例如内核线程 + idle 同时泵），必须改为加锁；
  第一版以注释和命名（`keyboard_pump_events()` 只允许 idle 调用）约束。

### 3.4 丢弃策略

环满时 `key_drop_count++`，不阻塞、不覆盖。DEV 构建下由 idle 消费者在
首次发现丢弃时输出一行 `[kbd] events dropped=`；release 不含该字符串。
沿用 Decision-013 的“有界输出”口径。

### 3.5 idle 路由延迟分析

**前提事实**（以当前调度器为准）：
- IRQ0 = 18.2 Hz，每个 tick 调一次 `task_yield()`，即抢占周期
  `T ≈ 54.9 ms`；
- 调度是环形轮转，idle 也是链表中的一个任务；若有 `K` 个可运行任务，
  idle 两次获得 CPU 的最坏间隔为 `K × T`；
- 当前 `task_yield()` 内部先 `cli` 再 `switch_to`，idle 从 `task_yield()`
  返回时 EFLAGS.IF=0；`wm_flush_dirty()` 末尾会 `sti`。为了让泵始终在
  IF=0 下执行，idle 循环每轮在泵之前显式 `cli`（**不增加 `sti`**），然后
  泵最多 32 个事件，再照常 `wm_flush_dirty()` 和 `task_yield()`。
- IF=0 泵的代价：泵期间 IRQ1/IRQ12 被屏蔽，上界约 32 次环读 + 分发，
  远小于一次窗口重绘的 cli 窗口。旧 ASCII 环的生产者此时是 idle 泵
  （IF=0），消费者是 READCHAR 系统调用（0xEE 中断门，同样 IF=0）；
  二者在单核上不可能并发，因此无需额外加锁。焦点切换时由同一个
  IF=0 泵执行旧 ASCII 环清空，也安全。

**最坏延迟（有 GUI 焦点时，按键 → 文本框可见）**：
- 按键若刚好错过 idle 本轮：等待 `(K-1) × T` 到下一次 idle；
- 泵每轮上限 32 个事件；若积压 `B` 个事件，需要 `ceil(B/32)` 轮；
- 最坏 `B = 63`（环容量）时需要 2 轮，约 `2K × T`。
- 以当前任务集（idle + shell，`K≈2`）估算：约 110–220 ms；加入一个
  不让出的计算任务后 `K≈3`，约 165–330 ms。

**最坏延迟（无 GUI 焦点，按键 → shell 的 READCHAR）**：
- 额外多一次 shell 轮询延迟。shell 在没有字符时走 `YIELD`，通常在一个
  调度轮次内被唤醒，因此与上面的量级相同，不超过 `2K × T`。

**事件环溢出的条件**：
- 键盘事件产生率 `R`：普通打字约 10–20 事件/s（make+break 各算一个），
  按住键的 typematic 上限约 30 键/s ≈ 60 事件/s；
- idle 服务率 `S = 32 / (K × T) ≈ 582/K 事件/s`；
- **持续**溢出条件：`R > S`，即 `K > 582/R`。对 `R = 60`，约 `K > 9.7`
  才会持续溢出；当前 `K≈2–3` 有约 4–9 倍余量；
- **突发**溢出条件：idle 被推迟期间累计事件超过 63。按 60 事件/s 计，
  需要约 1.05 s 没有 idle 轮次；或 IRQ1 被屏蔽/关闭超过同样的时间。
- 必须区分两层缓冲：即使软件事件环还有空间，**8042 输出缓冲只有 1 字节**。
  若 IRQ1 被长时间屏蔽（例如内核 `cli` 超过数个字节时间），硬件先丢字节，
  软件丢弃计数不会增加。T8 只能观察软件层；硬件层丢失表现为“按键完全
  没出现”，需结合 `info pic` 判断。

**IRQ12 / 鼠标路径与 flush 共享状态的确认结果**（2026-11-14 代码核查）：
- `kernel/main.c:410-411` 的 `on_mouse_move()` 在 IRQ12 上下文调用
  `wm_mark_dirty()`，**会写 `g_dirty`**（脏矩形列表）；
- `wm_handle_click()` 在点击置顶路径直接调用 `wm_draw_all()`
  （`wm/wm.c:69`），会写 framebuffer 并调用 `mouse_cursor_show()`；
- `drivers/mouse.c` 的 IRQ12 路径调用 `cursor_restore()` / `cursor_draw()`
  和 `cursor_save()`，共享 framebuffer、`cursor_backup[]`、`cursor_old_x/y`、
  `cursor_visible`；
- 因此 IRQ12 与 `wm_flush_dirty()` **确实共享 `g_dirty`、渲染/光标状态**。
  现有协议是：`wm_flush_dirty()` 在 `cli` 下快照并清空 `g_dirty`，绘制序列
  也在 `cli` 下执行；IRQ12 只能在这两个 `cli` 窗口之外写。
- 阶段 20 的 idle 泵不触碰 `g_dirty`、framebuffer 或光标状态，且自身在
  IF=0 下运行，所以 IRQ12 不可能在泵执行期间插入。泵与 flush 的先后顺序
  不引入新的共享状态问题；原有 `cli` 协议继续负责 IRQ12 ↔ flush。
- 结论：**保持 IF=0 泵是安全的，无需为阶段 20 增加 `sti` 或新的锁。**

**技术债（不在阶段 20 范围）**：`K × T` 的按键延迟（`K≈2` 约
110–220 ms）来自 18.2 Hz 的 PIT 频率。评估提高 PIT 频率是一个独立的
定时器/调度项目，需单独讨论其副作用（tick 输出频率、轮转粒度、失效
诊断输出），本阶段只记录，不修改 PIT。

**方案对比**：

| | A. 保持 idle 路由（推荐） | B. 改回 IRQ 内直接路由 |
|---|---|---|
| shell 延迟 | 最坏 `2K × T`（约 0.1–0.5 s） | 接近 READCHAR 轮询，通常 < 1 个轮次 |
| IRQ 路径 | 只写事件环，保持最小 | 需读焦点状态并写旧 ASCII 环，逻辑分成两条 |
| 焦点竞争 | 只在 idle 中读焦点，顺序简单 | IRQ 中读焦点，点击与按键可交错，需原子快照 |
| 溢出风险 | 事件环 63 槽，当前负载下不易溢出 | 旧 ASCII 环仍可能满；事件环压力不变 |
| 与阶段 18 架构一致性 | 一致（IRQ 标记，idle 执行） | 不一致（IRQ 直接分发） |
| 可测试性 | 单消费者，便于确定性测试 | 双路径，需覆盖“焦点切换瞬间按键” |

**推荐 A**：当前键盘事件率远低于 idle 服务率，最坏延迟在可接受范围；
它保持阶段 19 的中断纪律和阶段 18 的“IRQ 只记录、idle 执行”模型。
如果 T8 实测延迟或丢键不可接受，再只把“无焦点时的 ASCII 路由”移入
IRQ（GUI 事件仍走事件环），而不是整体改回。

**新增验证项 T8**：在 DEV 构建下创建一个不让出的 CPU 密集用户任务
（循环计算、不调用 `YIELD`），同时通过 QMP 连续输入字符；观察：
1. `key_drop_count` 是否保持 0（预期：抢占仍让 idle 获得轮次）；
2. shell/文本框收到字符的最大延迟是否落在 `2K × T` 内；
3. 任务结束后输入是否恢复正常、无挂起。
该场景同时验证“不让出 ≠ 饿死 idle”，因为定时器仍然抢占。

**T8 实测（提交 3，2026-11-15）**：实际任务集为 `idle + spin + ELF + shell
+ regtest A + regtest B`，即 **K ≈ 6**（其中 ELF/regtest 是 DEV/T8 构建
额外带入的任务，不在最简运行集里）。按 `K × T` 计算，最坏 idle 间隔
约 `6 × 54.9 ms ≈ 330 ms`。

这与 3.5 节前面“加入一个不让出任务后 K≈3、约 165–330 ms”的估算不同：
估算假设最简任务集是 `idle + shell + spin`，而 T8 构建实际还调度了
ELF 与两个 regtest 任务，所以 K 取 6。差异来自测试构建的任务组成，
不是路由设计本身；实测未直接插桩单键延迟，而是验证了在该间隔下：
以 18.7 字符/秒（约 37 事件/秒）连续输入 200 字符，事件环丢弃为 0、
200 字符全部到达 shell。按 330 ms 最坏间隔估算，积压约 12–13 个事件，
仍远低于 63 槽容量。

---

## 4. READCHAR 兼容层

旧 shell 通过 `SYSCALL_READCHAR` → `keyboard_poll_char()` 读 ASCII，
阶段 20 不修改 shell。

采用 **“单事件环 + idle 路由”**：

1. IRQ1 只产事件，不直接往旧 ASCII 环写字符。
2. idle 消费者取出事件后：
   - 若当前有文本框拥有键盘焦点 → 交给文本框，**不**写旧 ASCII 环；
   - 否则若 `ev.flags & KEY_FLAG_ASCII` 且 `ev.pressed` → 把 `ev.ascii`
     写入旧的 256 字节 ASCII 环，供 `keyboard_poll_char()` 读取。
3. `keyboard_poll_char()` 的签名与语义不变，shell 无感知。

这样避免“同一次按键既进文本框又进 shell”的双重消费，也不需要维护两个
并行生产者。

**焦点切换时的陈旧输入（有意的行为变化）**：文本框获得焦点时，设置
`kbd_ascii_flush_pending`；idle 消费者在下一次泵事件前有界清空旧 ASCII 环
（最多 256 字节），然后清除该标志。该操作不在 IRQ 内执行。

这条规则是一次**明确的行为变化**：旧实现中，凡是在“无 GUI 焦点”期间
产生的字符都会留在 ASCII 环里等待 shell 读取；新实现中，获得焦点会丢弃
**尚未被 shell 的 READCHAR 取走的那部分 ASCII 字符**。已经进入 shell
用户态行缓冲（`user/shell.asm` 的 127 字节行缓冲）的字符不受影响，因为
它们已经离开了内核 ASCII 环。

丢失的具体内容与原因：
- 丢失的是内核 256 字节环里积压的、最多几百毫秒内未读的按键；
- 若用户正在输入 shell 命令时突然点击文本框，命令末尾尚未被 shell 轮询
  到的字符会消失，而此前已回显的字符保留在 shell 行缓冲中；
- 选择丢弃而不是保留，是为了避免焦点清空后这些“过期的 shell 输入”
  突然被 shell 读到，造成延迟幽灵输入；输入归属以点击瞬间的焦点为准。

**并发模型**：阶段 20 中旧 ASCII 环的生产者是 **idle 泵**（IF=0），
消费者是 **READCHAR 系统调用**（0xEE 中断门，IF=0）。两者都在 IF=0 下
运行，单核上不可能并发；环形索引的两个写者天然互斥。焦点切换时由同一个
IF=0 泵执行 `kbd_ascii_flush_pending` 的清空，因此清空操作也安全。
该结论不依赖“IF=0”之外的新锁；若未来把泵改为 IF=1，则需重新审视。

**优先级语义**：GUI 焦点存在时键盘输入属于 GUI，shell 暂停接收；焦点
清空后自动回到 shell。这是有意设计，不是丢输入。

---

## 5. 焦点管理

### 5.1 所有权

键盘焦点由 **WM 单一持有**，不放在各窗口内部：

```c
static textbox_t *g_kbd_focus;   /* NULL = 无 GUI 焦点 */

void wm_set_focus(textbox_t *tb);          /* NULL 清除 */
textbox_t *wm_get_focus(void);
void wm_clear_focus_for(window_t *win);    /* 窗口销毁路径调用 */
```

理由：系统只有一个键盘；焦点是全局互斥状态。若每个窗口各存一个
`focused` 标志，必然出现多窗口同时“自认为聚焦”的一致性问题。

### 5.2 设置与清除

- 鼠标左键按下命中某个文本框 → `wm_set_focus(tb)`，并设置
  `kbd_ascii_flush_pending`；实际清空在 idle 泵中完成（见第 4 节）。
- 左键按下未命中任何文本框 → `wm_set_focus(NULL)`（同时照常做 Z 序/按钮
  路由）。
- **窗口关闭/销毁**：`wm_remove_window(win)` 在从 Z 序数组移除窗口前调用
  `wm_clear_focus_for(win)`；若焦点文本框属于该窗口，置 `g_kbd_focus =
  NULL`。这是本阶段新增的强制不变量：**窗口不在 Z 序数组中时，不得有
  指向其内部控件的键盘焦点**。
- 焦点指针的写发生在 IRQ12（点击）或 idle（路由）；读发生在 idle。
  由于是单核 32 位对齐字，读写本身原子；但为保证“先清焦点再移除窗口”
  的顺序，`wm_remove_window` 内用短 `cli/sti` 临界区，idle 读取焦点时
  同样用短临界区。临界区内不绘图、不分配。

### 5.3 DEV 自检（必须 gate）

新增一条 `#ifdef KUMO_DEV_BUILD` 自检，会在界面创建测试文本框并关闭其
窗口，属于“修改用户可见状态”，按 Decision-009 **必须 gate**：

1. 创建带文本框的测试窗口并 `wm_set_focus(tb)`；
2. 调用 `wm_remove_window(win)`；
3. 断言 `wm_get_focus() == NULL`、窗口已不在 Z 序数组、系统未挂起；
4. 向事件环注入一个 ASCII 事件并泵一次，断言它进入 READCHAR 兼容环，
   即“键盘回到 shell”。

---

## 6. 文本框控件

### 6.1 模型/渲染分离

```c
#define TEXTBOX_MAX 128

typedef struct {
    int x, y, w, h;              /* 相对父窗口 */
    char buf[TEXTBOX_MAX];
    uint16_t len;
    uint16_t cursor;             /* 0..len */
} textbox_t;

void textbox_draw(const textbox_t *tb, window_t *parent);
void textbox_handle_event(textbox_t *tb, const key_event_t *ev);
```

- 模型只保存文本与光标，不直接碰 framebuffer；`textbox_draw` 负责背景、
  边框、字符串、光标块。
- 容量为 **128 字节**，与 shell 行缓冲（127 字符 + 终止符）保持同一量级。
  初稿曾写 64，没有任何技术依据（128 字节仅增加 64 字节常驻内存），
  按约定改回 128。
- 第一版单行、固定容量、无水平滚动；超出宽度按像素裁剪，光标仍在
  `[0, len]` 内移动。
- 未聚焦时不画光标；聚焦时在 `cursor` 位置画一个反色块。

### 6.2 输入行为（第一版）

| 事件 | 行为 |
|------|------|
| `KEY_FLAG_ASCII` 且 `pressed` 且 `ascii` 为可打印 | 在光标处插入；`len == TEXTBOX_MAX` 时忽略 |
| Backspace（usage 0x2A） | `cursor > 0` 时删除光标前一字符 |
| Delete（0x4C） | `cursor < len` 时删除光标处字符 |
| ← / →（0x50/0x4F） | 光标左/右移，边界钳制 |
| Home / End（0x4A/0x4D） | 光标到 0 / len |
| Enter（0x28） | 第一版忽略：不插入、不清空缓冲、不移动 caret；无 `on_submit` 回调 |
| Shift | 只更新 `mods`；大小写已体现在事件 `ascii` 中 |
| Ctrl 或 Alt（按住） | **忽略所有可打印字符**：即使事件带 `KEY_FLAG_ASCII` 也不插入 |

按键释放（`pressed == 0`）不改变文本；字符插入只发生在 make 事件，
避免 typematic 之外的重复。

**Enter / `on_submit` 决定（提交 4）**：本阶段模型不提供 `on_submit`
回调，Enter 被识别为控制键但不改变缓冲。理由：阶段 20 还没有提交
消费者（无应用层命令、无对话框）；此时定义“提交后是否清空”只能靠猜，
而清空会销毁用户输入，回调又会让纯模型依赖调用方状态。等真正接入
应用提交语义（后续阶段）时再补 `on_submit` 与清空策略，届时用单测
固定行为。

### 6.3 与按钮/应用路由的关系

鼠标按下路由顺序扩展为：

1. 关闭按钮；
2. 计算器等应用的控件（`calc_handle_click`）；
3. 文本框焦点命中；
4. WM Z 序/拖动。

文本框只处理**键盘**事件，不截获鼠标移动；鼠标点击已在第 5 节处理。

**焦点规则（提交 5 定稿）**：

- 鼠标按下命中文本框矩形 → `wm_set_key_focus(&textbox.focus)`；仅标脏，
  不直接绘制。
- 任何其他位置的鼠标按下（桌面、其他窗口正文、计算器按钮、同一窗口
  标题栏/关闭按钮）→ 清除键盘焦点。标题栏点击即使在聚焦窗口自身也
  先清焦点再进入拖动。
- Esc 在 `wm_dispatch_key()` 中、分发给焦点持有者之前拦截：清除焦点并
  消费该事件；控件只会因脏矩形在下一轮 idle `wm_flush_dirty()` 重绘。
- `wm_remove_window()` 关闭持有焦点的窗口时清除焦点（已实现），并因
  窗口移除整体重绘。
- 焦点得失都会标脏焦点窗口，用于切换边框颜色（聚焦/未聚焦）和静态
  光标的有无。

### 6.4 提交 4 单测清单（文本框模型）

模型层测试不依赖 framebuffer，优先做成宿主单测或 DEV 自检：

- 插入、Backspace、Delete、←/→、Home/End 的边界行为（空缓冲、
  光标在 0 / len、`len == TEXTBOX_MAX` 时插入被忽略）；
- 按键释放（`pressed == 0`）不改变文本或光标；
- **Ctrl 或 Alt 按住时，任何带 `KEY_FLAG_ASCII` 的可打印事件都必须
  被忽略**（不改变文本、不移动光标）；Shift 不单独拦截，大小写由
  `ascii` 决定；
- 焦点由 WM 单一持有：失焦后事件不再进入该文本框，重新聚焦后恢复。

---

## 7. 与用户态 GUI 迁移的关系

- 事件以 HID usage + 修饰位图 + 按下/释放表示，不依赖内核指针，未来可
  原样通过 syscall/消息队列投递给用户态进程。
- 第一版把 Set 1 → HID 的翻译留在内核；迁移时可下放到用户态输入服务，
  事件 ABI 不变。
- 文本框模型（buffer/cursor/编辑操作）与渲染分离，便于整体搬到用户态；
  不引入“控件直接调用内核绘图”以外的耦合。
- 不把 `window_t *` 等内核指针写进事件结构，避免未来 ABI 固化。

---

## 8. 宿主机模糊测试

### 8.1 重构范围（评估）

当前 `drivers/keyboard.c` 把“端口 I/O + 环形缓冲 + 状态机 + ASCII 表”
放在一起。为在宿主机测试，做**最小拆分**：

- 新增 `drivers/keyboard_core.h/.c`：纯状态机 + 映射表 + 事件产出，
  不引用 `inb/outb`、串口、ring；
- `drivers/keyboard.c`：保留 `keyboard_init`、IRQ 入口、事件环、旧 ASCII
  环、DROP 统计，调用 `kbd_core_step(sc, &out)`；
- 宿主测试用系统 `gcc` 编译 `keyboard_core.c` + 测试驱动，不链接内核。

核心接口：

```c
typedef struct {
    key_event_t events[2];   /* 每字节最多：按键事件 + 可能的 ASCII 路由 */
    int count;
} kbd_core_out_t;

void kbd_core_reset(void);
void kbd_core_step(uint8_t sc, kbd_core_out_t *out);
uint8_t kbd_core_state(void);
uint8_t kbd_core_mods(void);
```

该拆分不改变驱动行为；阶段 19 的 V1–V6 必须原样回归。

### 8.2 模糊测试属性

对任意随机字节流（长度、前缀随机，建议 1,000,000 字节，分多轮）：

1. **有界/不崩溃**：`kbd_core_step` 总是返回；状态始终是枚举内值；
   每字节产出事件数 `≤ 1`，ASCII 数 `≤ 1`。
2. **Shift 位只被真实按键改动**：`MOD_LSHIFT/RSHIFT` 只可能因
   `0x2A/0x36/0xAA/0xB6` 在 `KBD_NORMAL` 状态下改变；任何 `E0`
   后的假 Shift 序列不得改变 Shift 位（属性 2 保持不变）。
3. **有界恢复 + 差分**：先喂任意垃圾前缀，再喂 **2 个干净字节**
   （例如 `0x1E` make + `0x9E` break，即 'a'），断言：
   - 两个字节处理完后 `kbd_core_state() == KBD_NORMAL`；
   - 第一个字节的 ASCII 输出等于“按当前 `mods` 查表”的结果；
   - 与参考模型对该垃圾前缀 + 干净字节的输出完全一致。

**参考模型**：独立实现一个朴素版本（显式 `shift_l/shift_r/caps/caps_down/
ctrl_l/...` 布尔、显式 E0/E1 阶段、直接查表），不复用驱动代码。对同一
随机流逐字节比较事件序列；任何差异都必须能解释为“驱动有 bug”或
“参考模型写错”，并在测试中留下最小复现输入。

### 8.3 差分范围

参考模型只覆盖“基础键 + 假 Shift + E1 Pause + 真实 Shift”，扩展编辑键
由定向用例覆盖；避免参考模型变成第二份需要维护的驱动。

---

## 9. 验证计划

### 9.1 宿主机

```bash
make -C tests/host_kbd_fuzz run
# 或：gcc -std=c11 -Wall -Wextra ... keyboard_core.c test_fuzz.c -o fuzz && ./fuzz
```

输出：随机流字节数、各属性通过/失败、最小反例（失败时）。

### 9.2 QEMU 自动化（QMP `input-send-event`）

| 场景 | 操作 | 断言 |
|------|------|------|
| T1 基础输入 | 点击文本框，输入 `abc` | 文本框显示 `abc`；shell 无输入 |
| T2 编辑键 | `ab`，←，Backspace，Delete，Home，End | 文本与光标按第 6.2 节变化 |
| T3 失焦回 shell | 点击桌面空白，输入 `echo hi\n` | shell 正常执行；GUI 无输入 |
| T4 关闭窗口 | 聚焦文本框后点关闭按钮 | 不崩溃；焦点为 NULL；后续输入回 shell |
| T5 修饰键 | Shift+a、Caps、Ctrl/Alt make/break | 事件 `mods` 与 ASCII 正确 |
| T6 回归 | 阶段 19 V1–V6 + V5 20 轮 | 计数与阶段 19 一致 |
| T7 溢出 | 一次性注入 64 个事件（环 63 槽可用） | 实测丢弃 1 个、drained 63；DEV 只报一行。**作为已知上限记录，不作为失败条件** |
| T8 不让出任务 | DEV 下运行 CPU 密集、不 `YIELD` 的用户任务，同时连续输入 | 无挂起；输入窗口内 `key_drop_count` 为 0；任务结束后输入恢复 |

**T7 实测上限（阶段 20 提交 3）**：一次性注入 64 个事件时丢弃 1 个
（64 − 63 可用槽）。事件环容量不因此调大；若未来持续输入率逼近环
服务率，再单独评估方案 B（IRQ 内直接路由）。

鼠标点击/拖拽的真实人工交互在无头环境按约定单列“待用户本地确认”，
不以自动化结果冒充。

### 9.3 DEV/release 检查

- DEV：新增自检全部执行，最后仍进入 shell；
- release：`strings` 不含 `[kbd] events dropped=`、自检字符串；
- 静态断言在两种构建下都编译通过；
- `nm` 确认 release 无测试专用符号。

---

## 10. 提交拆分建议

| # | 提交 | 内容 | 验证 |
|---|------|------|------|
| 1 | `keyboard: 抽出纯核并定义按键事件` | `keyboard_core.h/.c`、`key_event_t`、主表 usage 映射、静态断言；驱动改为调用 core，行为不变 | V1–V6、V5 |
| 2 | `keyboard: 扩展方向键/编辑键与 Ctrl/Alt` | E0 扩展表、修饰位图扩 8 位、事件产出 | T2/T5 定向 + V5 |
| 3 | `keyboard: 事件环与 idle 消费者` | 64 槽 SPSC 环、SPSC 规则/屏障、idle 泵、READCHAR 路由、丢弃计数 | T1/T3/T6/T7/T8 |
| 4 | `wm: 键盘焦点所有权与窗口销毁清理` | `wm_set_focus/get_focus/clear_focus_for`、移除窗口清焦点、短临界区 | T4 + DEV 自检 |
| 5 | `wm: 文本框控件模型与渲染` | `textbox.h/.c`、点击聚焦路由、编辑键行为 | T1/T2 |
| 6 | `tests: 宿主机键盘模糊测试与参考模型` | `tests/host_kbd_fuzz`、属性 1–3、差分 | 模糊测试全部通过 |
| 7 | `docs: 记录阶段20实现与交互限制` | PROGRESS/phase-notes/Decision-016 落地记录 | 文档一致性 |

每个提交单独跑 V5 回归并贴计数；涉及 GUI 的提交另跑对应 T 场景。

---

## 11. 风险与取舍

| 取舍 | 选择 | 理由 |
|------|------|------|
| 键码模型 | HID usage | 稳定、可迁移用户态、方向键无需自定义编号 |
| 事件环位置 | 内核全局，WM 消费 | 单键盘、单焦点；避免每窗口队列的同步问题 |
| 消费者 | idle loop | IRQ 内只写环，不在中断里分发/绘图；与阶段 18 的延迟重绘模型一致 |
| READCHAR | 单环 + 路由 | shell 零改动；避免双生产者/双消费者 |
| 焦点所有权 | WM 单一持有 | 防止多窗口同时自认聚焦 |
| 第一版选区/剪贴板 | 不做 | 保持可验证的最小闭环 |
| 宿主测试重构 | 抽出 `keyboard_core` | 纯函数可确定性测试；驱动层保持薄 |

**已知风险**：
1. 焦点指针与鼠标 IRQ 的并发——用短 `cli` 临界区固定顺序；
2. 过渡期事件环与旧 ASCII 环的语义差异——T3/T4 必须覆盖“失焦后 shell
   恢复”；
3. 扩展键映射依赖 Set 1 实测字节——实现前先用 QEMU trace 确认方向键/
   Home/End/Delete 的实际序列，再写断言。
