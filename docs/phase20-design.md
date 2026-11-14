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

### 3.3 消费者（idle loop，IF=1）

```c
if (key_tail == key_head) return;
key_event_t ev = key_ring[key_tail];
__asm__ volatile("" ::: "memory");   /* 先读数据，再推进 tail */
key_tail = (key_tail + 1) & (KEY_RING_SIZE - 1);
```

- 消费者必须运行在 **idle loop（非 IF=0 上下文）**，每轮最多取 32 个事件，
  避免长时间占用 idle 而饿死调度器。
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

**焦点切换时的陈旧输入**：文本框获得焦点时，调用一次
`keyboard_flush_ascii()`（有界清空旧 ASCII 环），防止获得焦点前积压的
字符在失焦后被 shell 读到。该操作在 idle/点击处理路径执行，不在 IRQ 内。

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

- 鼠标左键按下命中某个文本框 → `wm_set_focus(tb)`，并
  `keyboard_flush_ascii()`。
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
#define TEXTBOX_MAX 64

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
| Enter（0x28） | 第一版忽略（无提交回调） |
| Ctrl/Alt/Shift | 只更新 `mods`，文本框忽略 |

按键释放（`pressed == 0`）不改变文本；字符插入只发生在 make 事件，
避免 typematic 之外的重复。

### 6.3 与按钮/应用路由的关系

鼠标按下路由顺序扩展为：

1. 关闭按钮；
2. 计算器等应用的控件（`calc_handle_click`）；
3. 文本框焦点命中；
4. WM Z 序/拖动。

文本框只处理**键盘**事件，不截获鼠标移动；鼠标点击已在第 5 节处理。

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
| T7 溢出 | 暂停 idle 消费者后注入 >63 事件 | `key_drop_count` 增加，DEV 只报一行 |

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
| 3 | `keyboard: 事件环与 idle 消费者` | 64 槽 SPSC 环、SPSC 规则/屏障、idle 泵、READCHAR 路由、丢弃计数 | T1/T3/T6/T7 |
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
