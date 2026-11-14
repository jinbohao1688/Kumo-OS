# 架构决策记录 (Architecture Decision Records)

## ADR-001: 32 位保护模式起步

**日期**：2026-07-10

**决策**：先在 32 位保护模式（i686）下完成阶段 1~3（引导→中断→分页），
之后再过渡到 64 位长模式。

**理由**：
- 32 位保护模式的 GDT/分页/中断模型更简单，学习资料丰富（OSDev Wiki、JamesM's tutorial 等）
- 吃透 32 位机制后切 64 位只是多一层 PML4 + 寄存器变宽，心智负担小
- 直接上 64 位长模式的进入过程本身（32→PAE→长模式）就是一段不小的复杂度，
  容易在阶段 1 就卡住打击积极性

**范围影响**：交叉编译器选用 `i686-elf-gcc` 而非 `x86_64-elf-gcc`；
链接脚本、GDT/IDT 结构均按 32 位设计。

**状态更新（2026-07-11，阶段 5 完成后）**：截至阶段 5（Ring0↔Ring3 + 多任务
调度），项目保持 32 位，暂无切换 64 位计划。如阶段 6/7 遇到 64 位相关的明确
需求（如 >4GB 物理内存支持、64 位用户程序），再重新评估。当前 32 位方案在
QEMU 128MB VM 中运行良好，无 urgent pressure 切换。

## ADR-002: 交叉工具链使用已有预编译版本

**日期**：2026-07-10

**决策**：交叉工具链使用已有的预编译 `i686-elf-gcc 13.2.0`（位于
`~/i686-elf-tools/`），未从源码重新构建。

**理由**：
- 已有工具链版本足够新（GCC 13.2.0 + Binutils 2.41），完全满足内核开发需求
- 从源码构建交叉编译器需要额外依赖（libgmp-dev、libmpc-dev、libmpfr-dev）
  且编译耗时 30-60 分钟，在当前阶段没有附加价值
- 与 OSDev Wiki 教程的差异仅在于编译器版本号，不影响功能

**注意事项**：如果后续遇到编译器版本导致的问题，可以考虑从源码构建以对齐
教程推荐的版本组合（如 GCC 11.x + Binutils 2.37）。

## 经验-001: ISR 双路径必须分别用真实异常验证

**日期**：2026-07-11

**背景**：x86 异常中有的自动压入 error code（如 #GP/#PF），有的不压（如 #DE）。
我们的 ISR trampoline 使用两类宏——`ISR_NOERR`（手动 push dummy 0）和
`ISR_ERR`（不 push，CPU 已压入 error code）——来统一栈布局。

**经验**：两条路径必须**分别用真实异常触发来验证**，不能只做代码审查。

- **ISR_NOERR 路径**：用 `div %ecx`（ECX=0）触发 #DE（向量 0），验证 err_code 字段
  为占位 0、寄存器 dump 未错位。
- **ISR_ERR 路径**：用 `mov $0x18, %ax; mov %ax, %ds`（越界段选择子）触发 #GP
  （向量 13），验证 err_code = 0x0018（坏选择子值）被正确读取、栈布局未被破坏。

**为什么重要**：压栈顺序和 C 结构体字段顺序不匹配时，编译通过、不崩溃，但读出来
的寄存器值全部错一位——这是极难事后排查的 bug。两条路径分别实测，成本很低
（改一行触发代码、重编译、跑一次 QEMU），但能把 32 个 ISR 入口的宏分配错误
一网打尽。

**后续价值**：凡涉及"汇编压栈 + C 解析栈结构"的代码（上下文切换、syscall 参数
传递等），都应该套用这个思路：分别找一条触发路径来验证结构体对齐，不要相信
"看起来顺序一样"。

## ADR-003: 暂不做 NULL 页 guard（物理页 0 可访问）

**日期**：2026-07-11

**决策**：初始恒等映射范围包含物理页 0（虚拟地址 0x0 → 物理地址 0x0），
不设置 NULL 页写保护。

**理由**：
- 全物理内存恒等映射（0 到 top_of_memory）是最简单的初始方案，避免任何
  映射边界条件，降低分页开启瞬间的出错面
- 低 1MB 区域当前被 PMM 排除不用但不被破坏；如果将来需要 VGA text mode
  buffer（0xB8000）或其他低端内存用途，无需额外映射步骤
- 空指针解引用虽然不会触发 #PF，但在纯实验环境中，内核崩溃不会导致数据
  丢失——这个问题在阶段 5/6（用户态）之前不构成实际威胁

**后续动作**：在阶段 5/6（用户态）之前，可通过单独清除 PTE[0] 的 Present 位
来解映射 NULL 页，使空指针解引用触发 #PF 而非静默访问。成本仅一个 PTE 写
操作，不涉及重新分配页表。

**状态更新（2026-07-11，阶段 5 完成后）**：用户态已上线（Ring3 任务运行中），
NULL 页 guard 的触发条件已满足。当前所有用户代码均为内核控制的测试 blob，
不会主动解引用 NULL 指针，因此风险可控。阶段 6 引入 ramfs + 用户程序加载后，
如果用户程序来源不再完全受控（如从文件系统加载任意二进制），应在加载首个
外部用户程序之前完成 NULL 页 unmap。实现方式：在 paging_init() 末尾或新增
`paging_unmap_null_page()` 中清除 PTE[0].P 位 + invlpg。

**已实现（2026-07-11，阶段 8a）**：`paging_unmap_null_page()` 已实现并接入
kmain 初始化流程（paging_init() 之后、kheap_init() 之前）。实现：
- 清除 `PTE[0].P`（Present 位）
- `invlpg` 刷新地址 0x0 的 TLB 条目
- 验证：`test_null` 用户程序解引用 NULL 触发 #PF（Vector 0x0E, ErrCode 0x04），
  异常处理器正确捕获并打印寄存器 dump

## ADR-004: 用户态 syscall 指针校验 — 当前阶段记作技术债

**日期**：2026-07-11（阶段 6 引入文件系统 syscall 时）

**背景**：32 位恒等映射下，内核（Ring0）可以解引用任意用户态传进来的指针，
包括指向内核私有数据/代码的指针。x86 在 32 位模式下没有 SMEP/SMAP
（这些是 64 位长模式才有的 CR4 控制位）。新增的 read/write/open syscall
均接收用户态 buffer/path 指针，当前**不做任何校验**直接解引用。

**风险示例**：
- 用户调用 `write(0, 0x00101000, 100)` → 把内核代码区内容写到文件（信息泄漏）
- 用户调用 `read(0, 0x00101000, 100)` → 用文件内容覆盖内核代码（系统破坏）

**为什么当前不紧急**：
- 所有用户代码仍是内核手工编写的测试 blob，不会故意传恶意地址
- 阶段 6 不涉及从文件系统加载外部用户程序，攻击面为零

**决策**：当前阶段在 syscall_dispatch.c 的 read/write 路径加注释标记
`FIXME: validate user buffer`，不实现校验逻辑。

**后续实现方案**（触发条件：首次从文件系统加载外部用户程序之前）：
新增两个内核函数：

```c
int copy_from_user(void *kernel_dst, const void *user_src, uint32_t size);
int copy_to_user(void *user_dst, const void *kernel_src, uint32_t size);
```

内部遍历 buffer 覆盖的每个页，查页表确认 PDE.U/S=1 且 PTE.U/S=1
（即该页确实是用户态可访问的）。任一页不满足则返回 `-EFAULT`。
实现位置：`arch/x86/paging.c`（复用页表结构知识）。

**影响范围**：所有接受用户态指针的 syscall（read/write/open 的 path/buf
指针、后续的 execve/stat 等）都需要切换为 copy_from/to_user 模式。
syscall_dispatch 中不再直接解引用用户指针，改为先 copy 到内核缓冲区
（或至少先校验页权限）。

**已实现（2026-07-11，阶段 8a）**：在 `arch/x86/paging.c` 中实现：
- `page_is_user_accessible(vaddr)` — 内部函数，检查单页的 PDE.U/S + PTE.U/S + PTE.P
- `is_user_accessible_range(vaddr, size)` — 遍历区间内所有页
- `copy_from_user(kernel_dst, user_src, size)` — 预验证 + memcpy
- `copy_to_user(user_dst, kernel_src, size)` — 预验证 + memcpy
- `copy_from_user_string(kbuf, user_ptr, max_len)` — 逐字节扫描，仅在跨越
  4KB 页边界时验证新页，遇到 NUL 即停止，绝不触碰字符串范围外的页面

接入的 syscall（共 6 个指针全部接入校验）：
- SYSCALL_OPEN — copy_from_user_string(path)
- SYSCALL_READ — kmalloc 内核缓冲区 → vfs_read → copy_to_user(user_buf)
- SYSCALL_WRITE — copy_from_user(user_buf) → vfs_write
- SYSCALL_READDIR — copy_from_user_string(path) + copy_to_user(name_buf)
- SYSCALL_RUN — copy_from_user_string(name)
- SYSCALL_WRITECONSOLE — copy_from_user(buf) → serial_putchar 逐字节输出

验证结果：
- `test_bad_ptr`：传入内核地址 0x100000 被正确拦截，OPEN 返回 -1
- `test_boundary`：路径字符串在页面偏移 0xFFD（距页尾 3 字节）处，
  逐字节扫描仅验证当前页，NUL 后停止，文件操作成功（BOUNDARY_OK）

## ADR-005: ELF 加载器 PIE-only 方案（共享页目录架构限制 → 已由阶段 12 解除）

**日期**：2026-07-11（阶段 8b），状态更新 2026-07-12（阶段 12）

**原始决策**：ELF 加载器采用 PIE-only 方案（手工 NASM PIC，零重定位），
程序通过 `call/pop ebp; sub ebp, get_eip` 做 EIP discovery，一切数据寻址
通过 `[ebp + offset]` PC-relative。不使用 .rela.dyn 重定位表。

**原始理由**（阶段 8b）：所有任务共享同一 Page Directory（TCB 无 CR3 字段）。
两个非 PIE 程序若 vaddr 重叠，内存映射必然冲突。因此程序必须用
position-independent 方式加载——这不是简化选择，而是共享 PD 架构下的必然。

**状态更新（2026-07-12，阶段 12）**：阶段 12 已引入每任务独立页目录。
每个任务拥有私有的 PD，用户态 PDE/PTE 按需克隆，物理页面通过用户/内核
区域分离（0x800000 分界）保证不重叠。**共享页目录的限制已解除**——从技术
上讲，现在每个任务可以拥有独立的虚拟地址空间，非 PIE 程序加载到各自的
固定 vaddr 不会产生冲突。

**当前仍保持 PIE-only 的原因**：隔离（每任务独立地址空间）和"支持任意加载
地址（标准 p_vaddr）"是两个正交问题。阶段 12 只解决了前者。支持标准 ELF
p_vaddr 还需要：
1. 链接脚本改为非零基址（如 0x08048000，传统 Linux i386 用户空间基址）
2. 确保不同程序的 p_vaddr 段不重叠，或实现地址空间布局随机化
3. 可能需要实现 .rela.dyn 重定位处理

当前所有用户程序（shell、test_*、hello_elf）均为手工 NASM PIC，运行良好。
切换到标准 p_vaddr 的收益（可运行 GCC 编译的标准 ELF）在当前阶段不迫切，
待后续有明确的"加载外部编译的 C 用户程序"需求时再实现。

## 决策-006: 光标 save/restore 与窗口重绘的时序交互 — 单窗口阶段暂不处理

**日期**：2026-07-12（阶段 13a）

**背景**：阶段 11b 的鼠标光标使用 save/restore 机制（cursor_save 读取
framebuffer 像素 → cursor_draw 绘制白色箭头 → cursor_restore 恢复背景）。
此机制不关心屏幕像素来源（测试图案或窗口内容），在单窗口阶段工作正常，
因为窗口内容在 `sti` 之前一次性绘制，之后不再变化。

**决策**：单窗口阶段（13a）**不处理**光标与窗口重绘的时序交互，包括：
- 光标 save 时窗口正在被重绘
- 窗口重绘覆盖光标区域导致光标"消失"
- 多个绘制源（窗口重绘 + 光标更新）的 damage region 合并

**理由**：上述所有问题只在窗口内容发生变化时才出现（窗口移动、大小改变、
内容更新、Z 序变化导致遮挡区域暴露）。单窗口阶段窗口是静态的，无重绘
事件，光标 save/restore 与窗口内容的交互等价于与阶段 10 测试图案的交互。

**后续动作**：在多窗口/可拖动窗口/Z 序合成子阶段（13c+），必须重新设计
framebuffer 写入的协调机制。预期方案：所有 framebuffer 写入路径（窗口
重绘、光标更新）先检查 cursor_visible 区域 → cursor_restore → 执行写入 →
cursor_draw。更通用的方案是引入 damage region 机制，将光标区域作为一个
独立的 damage rect 参与合并。

**重要**：这是一个**主动简化**，不是"已验证过没问题"的结论。当前阶段
依赖的前提（窗口静态、sti 前一次性绘制）会在后续子阶段被推翻。

## 决策-007: wm_draw_all() 在 IRQ12 上下文同步执行 — 已知延迟，暂不解决

**日期**：2026-07-12（阶段 13c）

**背景**：阶段 13c 引入多窗口 Z 序管理。鼠标点击 → `wm_handle_click()`
→ `wm_draw_all()` 的完整调用链运行在 IRQ12 的中断上下文（IF=0）。
`wm_draw_all()` 执行全屏桌面背景填充 + 所有窗口 bottom→top 重绘，
总像素量约 1.15M（1024×768 桌面 + 3 个 400×300 窗口）。

**耗时估算**（QEMU TCG 模拟，无 KVM）：

| 操作 | 像素量 |
|------|--------|
| 桌面背景 fill_rect | ~786K |
| 3 窗口 body fill | ~324K |
| 3 窗口标题栏 fill | ~24K |
| 3 窗口边框 draw_rect | ~15K |
| 标题 draw_string | ~4K |
| **合计** | **~1.15M put_pixel** |

单次 `put_pixel()` 在 QEMU TCG 中约几十到几百条宿主机指令。
保守估计全量重绘需 **数百毫秒到 1 秒**。

**PIT 与中断时序影响**：当前 PIT 频率 18.2 Hz（BIOS 默认，未重编程），
tick 周期 ≈ 55ms。一次 `wm_draw_all()` 会延迟 10~20 个 tick。

**但中断不丢失**。8259 PIC 对 CPU 的 INTR 信号是电平触发（level-sensitive）：
IF=0 期间 PIC 持续维持 INTR 有效；IRQ12 的 `iret` 恢复 IF=1 后，CPU
立即响应排队的 IRQ0。tick 计数落后一截，但 PIT 硬件自由运行，时间基准
不漂移。

**决策**：当前阶段**不解决**此延迟问题。理由：

1. KumoOS 无实时性需求，点击时调度延迟几百毫秒在当前开发阶段可接受
2. 阶段 13d（damage tracking）将全屏 ~1M 像素缩小到脏矩形 ~100K 像素，
   重绘耗时自动降一个数量级，问题自然缓解
3. 阶段 13c 只有 3 个 demo 窗口，手动点击频率极低，用户感知不到

**备选方案（3 行兜底）**：如果 damage tracking 之前就需要解决，只需：

```c
/* IRQ12 回调中设置 flag，不在中断上下文重绘 */
static volatile int wm_needs_redraw = 0;

/* idle loop 中检查并执行（IF=1，不阻塞中断） */
if (wm_needs_redraw) { wm_draw_all(); wm_needs_redraw = 0; }
```

IRQ12 回调改为 `wm_needs_redraw = 1;` 即返回，重绘在 idle loop 中以
IF=1 执行，完全解耦中断延迟与重绘开销。3 行改动，不涉及架构调整。

**触发条件**（何时需要采取备选方案）：
- 窗口数量增加导致重绘时间超过 100ms，或
- 引入窗口拖动（motion 事件频率远高于 click），或
- 出现计时相关 bug 追溯到 IRQ0 延迟

**后续动作**：阶段 13d（damage tracking）实现后，全量重绘次数大幅减少，
此问题自动降级。如 damage tracking 后仍有关键路径触发全屏重绘，再评估
是否引入 deferred redraw。

## 决策-008: 按钮 pressed 态视觉不跟随光标移动实时更新

**日期**：2026-07-12（阶段 14）

**背景**：按钮按下（`g_pressed_button != NULL`）后，光标移出按钮范围时，
多数 GUI 系统会将按钮视觉恢复为 idle 色（hover-leave 效果），移回时
重新显示 pressed 色。这能提供"按住不放但反悔了"的直观反馈。

**决策**：当前阶段不做移动中的动态视觉更新。按下后保持 pressed 色直到释放，
无论光标移动到哪里。

**理由**：

1. **缺少 motion callback 机制**：当前 `g_mouse_click_callback` 仅在按钮
   状态变化（按下/释放）时触发，不生效率。移动事件（dx/dy packet）不调用
   此回调。要实现动态视觉反馈，需新增 `g_mouse_move_callback`，这本身
   是一个独立的小设计——移动回调频率远高于点击回调（每个 PS/2 packet 都
   携带 dx/dy），且需在回调中做按钮 hit test。
2. **无法在自检中验证**：当前所有验证通过 `sti` 前直接调用 `on_mouse_click()`
   来模拟，移动事件无法模拟。即使实现了动态反馈，也无法在串口自检中验证
   其正确性。
3. **逻辑正确性不依赖视觉**：按钮状态机（释放位置决定触发/取消）与视觉
   是否跟随光标移动是两个正交问题。`g_pressed_button` 的语义只取决于
   按下/释放两个时间点的 hit test 结果，中间的视觉状态不影响最终行为。

**后续接入方案**（需要时）：在 `mouse.h` 新增 `mouse_move_callback_t` 类型
和 `g_mouse_move_callback` 变量（与 `mouse_click_callback` 同级）；
`mouse_process_packet()` 在移动分支（dx != 0 || dy != 0）调用此回调。
button 模块注册此回调，在回调中根据 `g_pressed_button` 状态和当前光标位置
动态调用 `button_draw()` 切换颜色。改动量约 20 行，不涉及架构调整。

## 决策-009: 自检代码的 KUMO_DEV_BUILD gate 规则

**日期**：2026-07-13（阶段 17 收尾）

**背景**：KumoOS 在 `kmain()` 初始化路径中积累了大量自检代码（Phase 10
绘图展示、Phase 13c 窗口 Z 序验证、Phase 15 计算器 5+3=8、Phase 16 拖动
位置验证+draw_line 投毒测试、Phase 17 关闭按钮验证等）。这些自检在
`sti` 之前通过直接调用 `on_mouse_click()` / `on_mouse_move()` 等函数来模拟
用户操作，验证功能正确性。

Phase 12 引入了 `KUMO_DEV_BUILD` 宏（通过 `make DEV_BUILD=1` 启用），
最初用于隔离 probe_a/probe_b 隔离验证（该测试会故意触发 #PF 导致系统 HALT）。

但 Phase 15/16/17 的自检代码在编写时**没有**使用此 gate，原因是开发者
在心理上把 `KUMO_DEV_BUILD` 窄化理解为"仅用于会 HALT/崩溃的测试"。
Phase 15/16/17 的自检不崩溃，只是"移动窗口、点击按钮、关闭窗口"——
看起来无害，实际上每次启动都会**不可逆地修改用户可见的系统状态**。

**已发生的实际问题**（阶段 17）：

阶段 17 自检中的 4 项关闭按钮测试（关闭 Demo B → 拖动 A 过程中关闭 C →
关闭正在拖动的 A 自身）在默认构建中执行后，三个 Demo 窗口全部从 Z 序
数组中永久移除，仅剩计算器。用户通过 VNC 连接后看到的是自检跑完的"残局"，
而非开发者的设计预期（4 个窗口同时可用）。

这不是第一次同类问题——阶段 16 的拖动自检会永久改变 Demo A 的位置，
阶段 15 的计算器自检会永久改变计算器显示（从 "0" 变成 "8"）。只是这
两次的状态修改较轻微（窗口还在、计算器仍可用），没有像阶段 17 这样
直接导致窗口消失，所以之前未被注意到。

**规则定义**：

> **任何自检代码，如果执行会改变用户可见的系统状态（窗口位置/Z 序/显示
> 内容/可操作对象的存在性），无论是否会导致系统崩溃或 HALT，都必须用
> `KUMO_DEV_BUILD`（或等效的条件编译开关）gate，默认 release 构建不执行。**

**规则边界说明**：

| 代码类型 | 是否 gate | 理由 |
|---------|----------|------|
| 会 HALT/崩溃的自检（如 probe_a 触发 #PF） | 必须 gate | Phase 12 规则，直接破坏可用性 |
| 修改窗口/UI 状态的自检（拖动、关闭、点击按钮） | 必须 gate | Phase 17 教训，间接破坏可用性 |
| 核心健全性检查（PMM sanity alloc、kheap tests） | 不 gate | 不修改用户可见状态，且是系统初始化的必要验证 |
| 初始屏幕内容绘制（Phase 10 绘图展示） | 不 gate | 这是"初始状态"本身，不是自检 |
| 系统初始化（窗口创建、驱动加载、回调注册） | 不 gate | 这是"产出的系统"，不是验证代码 |
| 纯 read-only 的诊断输出（如 GDB 验证中的串口打印） | 不 gate | 不修改任何状态 |

**执行方式**：

1. 编写新功能的自检代码时，第一反应是把它放在 `#ifdef KUMO_DEV_BUILD` 内
2. 自检代码提交前，对照上述边界表自问：**"这段代码跑完后，系统状态跟
   没跑之前完全一样吗？"** 如果不是，就 gate
3. 默认构建（`make`，不带 `DEV_BUILD=1`）启动后，用户看到的应该是干净的
   初始系统状态，没有任何代码自动帮用户操作过

**长期期望**：这条规则应成为后续阶段（damage tracking、键盘驱动等）开始前
的默认检查项，不应依赖"用户报告了一个真实问题"才被重新发现。这不是一条
需要反复验证的假设，而是一条已经两次被证明会出问题的纪律。

## Decision-011: Damage tracking 架构从 IRQ12 同步绘制迁移到 idle-loop 延迟重绘

**日期**：2026-07-14

**状态**：已决策，待 VNC 验证（含极端拖动场景）

### 背景：阶段 18 三次尝试的完整时间线

阶段 18（Damage Tracking）的目标是将窗口拖动从全屏重绘（~1.15M put_pixel）
缩小为增量脏矩形重绘。以下是从 Phase 17 基准（commit 49d0c1b）出发的全部尝试：

| 轮次 | 代码状态 | 结果 |
|------|---------|------|
| **0 (Phase 17 基准)** | `on_mouse_move()` 调用 `wm_draw_all()`，在 IRQ12 上下文（IF=0）中执行全屏重绘 + cursor hide/show | **正常运行，拖动流畅** |
| **1 (commit e978444, 已回滚)** | 新增 `wm_mark_dirty()` + `wm_flush_dirty()`。IRQ12 上下文中执行：cursor_hide → dirty fill_rect → 窗口 draw → on_redraw → cursor_show | **系统卡死**（画面静止，鼠标不响应） |
| **2 (test-1)** | 同第 1 轮，但 `wm_flush_dirty()` 中的 `mouse_cursor_hide/show()` 被 `#if 0` 禁用。IRQ12 handler 中 cursor_restore/draw 照常工作 | **不卡死，但窗口拖动出现条纹残影** |
| **3 (test-2)** | 保持 test-1 的 `#if 0`，额外禁用 IRQ12 handler 中的 `cursor_restore()` 和 `cursor_draw()` | **再次卡死**，画面残留两个固定光标 |

第 2 轮和第 3 轮的症状差异（启用 cursor_draw/restore → 不卡死，禁用 → 卡死）
具有 Heisenbug 特征——改一行不相关的代码就改变症状，暗示问题可能是竞争条件或
状态污染，而非某个函数的静态逻辑错误。

### 关键发现

**三轮尝试（第 1/2/3 轮）都有一个相同的、从未被禁用的代码路径**：

`wm_flush_dirty()` 中 `area > screen / 2` 时回退到 `wm_draw_all()`（全量重绘），
而 `wm_draw_all()` 内部第 28/39 行直接调用 `mouse_cursor_hide/show()`，不受任何
`#if 0` 保护。

由于 `wm_mark_dirty()` 做 AABB 合并（单调扩张），拖动距离越长 dirty rect 越大。
**超过 50% 阈值不是偶发边界条件，是长距离拖动的必然结果。** 这意味着每次
长距离拖动都会触发一条与短距离拖动完全不同、且从未在 test-1/test-2 的
`#if 0` 中受到保护的代码路径。

test-1 没有卡死，最可能的原因不是它"修复"了什么——因为所有 `#if 0` 都绕过了
`wm_draw_all()` 中的 cursor hide/show——而是测试时拖动距离不够大，dirty rect
从未超过 50%，从未踩进回退路径。

### 核心问题

>50% 回退路径制造了一个**不连续的复杂度跳变**：dirty rect 从 49% 到 51%，
代码路径突然从 fill_rect + N 窗口变成 wm_draw_all（全屏 fill +
cursor hide/show），cli 窗口从数十毫秒跳到数百毫秒。这个跳变在代码中不可见，
也不会在短距离拖动测试中被触发。

**卡死的根本机制从未被完全定位。** 可能的候选原因包括：
- 长时间 IF=0（IRQ12 上下文或 idle loop 中 cli 保护的重绘）导致 PS/2 数据
  丢失或状态机错乱
- `wm_flush_dirty` 和 `mouse_process_packet` 之间的隐式状态依赖（cursor_backup[]、
  cursor_old_x/y 等全局变量）
- dirty rect 膨胀到 >50% 触发 wm_draw_all 时，cursor hide/show 与已经在 IRQ12
  handler 中执行过的 cursor_restore/draw 之间的未预期交互

以上均未被证实或证伪。

### 决策：放弃 IRQ12 同步绘制，迁移到 idle-loop 延迟重绘

**新架构：**

```
IRQ12 handler (IF=0):
  cursor_restore()       ← 光标 save/restore 照常工作
  更新 cursor_x, cursor_y
  cursor_draw()
  on_mouse_move → wm_mark_dirty(old_rect)   ← O(1)，不绘制
                → wm_mark_dirty(new_rect)

idle loop (IF=1):
  for (;;) {
      if (wm_has_dirty()) {
          wm_flush_dirty();  // 内部 cli 保护绘制序列
      }
      task_yield();
  }
```

**理由：**

1. IRQ12 上下文不再执行任何帧缓冲写入，从根本上消除了"IRQ 上下文中绘制操作
   的时序交互"这个整个问题类别
2. 多次快速 `wm_mark_dirty()` 自然合并为一次重绘（自动帧率限制），不需要额外
   的节流逻辑
3. Decision-007 中已论述此方案的 3 行兜底骨架，现在正式采用

**两个竞态的处理：**

1. **g_dirty 读写竞态**：`wm_flush_dirty()` 在 cli 保护下快照 g_dirty 到局部变量
   并立即清空 valid（snapshot-and-clear）。cli 窗口 < 1μs。后续所有操作使用局部
   快照，与全局 g_dirty 彻底解耦。新 mark_dirty 写入干净的新 g_dirty，下一轮
   idle loop 自然处理。

2. **空闲 loop 中 cursor hide/show 与 IRQ12 cursor_restore/draw 的交织**：
   整个 flush 绘制序列（cursor_hide → fill_rect → 窗口重绘 → cursor_show）
   在 cli 保护下作为不可分割的临界区执行。dirty rect 典型场景下 cli 窗口
   10-40ms，远小于 Phase 17 在 IRQ12 上下文中每次运动包触发全屏重绘的耗时
   （~200-600ms）。

**>50% 回退路径已删除：** 原 `if (area > screen / 2) { wm_draw_all(); }` 回退
被移除。理由：
- 脏矩形面积上限为 100% 屏幕，fill_rect 脏矩形的像素量永不超过全屏 fill_rect，
  "全量重绘更快"的原有假设在像素量指标上不成立
- 删除回退消除了脏矩形从 49%→51% 时代码路径的不连续跳变，cli 窗口大小连续依赖
  于用户拖动距离，无隐藏的复杂度突变

### 已知未验证风险

**卡死根本机制未被完全定位。** 当前方案通过架构调整规避问题，而非真正修复了
一个已确认的 bug。如果长时间 IF=0 确实是原始崩溃的机制，新架构下长距离拖动
（dirty rect 接近全屏）的 cli 窗口仍可达 ~100-150ms，理论上可能触发相同的
问题。

如果后续 VNC 测试中在该场景下复现卡死，考虑将 fill_rect 拆分为多个横向 strip，
每 strip 独立 cli/sti。当前步骤不做此优化以保持架构简单。

### VNC 测试要求

测试必须覆盖两个场景，不可只测 typical 大小的拖动：

1. 短距离小幅拖动 — 验证增量重绘基本功能
2. **窗口从屏幕一角拖到对角** — 验证极端拖动下的 cli 窗口不触发卡死

### 相关决策

- Decision-007：IRQ12 上下文重绘延迟分析，首次提出 idle-loop 延迟重绘作为
  备选方案（3 行兜底）
- Decision-009：自检代码的 KUMO_DEV_BUILD gate 规则
- Decision-010：DEV_BUILD 和默认构建不可混用于 VNC 测试
- Decision-012：阶段 18 条纹残影的完整排查过程与"共享错误输入的交叉验证失效"
  方法论教训

## Decision-012: 阶段 18 条纹残影排查 —— 共享错误输入的交叉验证失效

**日期**：2026-07-15

**状态**：已解决

### 问题

窗口拖动时出现条纹状残影（striped artifacts），但 DIAG 独立 AABB 累加器的
交叉验证从未报告过 COVERAGE GAP——每次 `expected` 和 `actual` 完全一致。

### 排查过程

1. **第一轮诊断代码**：在 `main.c` 中添加独立 AABB 累加器 `g_cycle_expected`，
   在空闲循环中与 `wm_get_last_snap()` 的返回值做交叉验证。产生大量 COVERAGE GAP
   误报，全部分为两类：
   - **类型 1**：累加器未做帧缓冲边界裁剪，expected 底部超出屏幕 2-4 像素
   - **类型 2**：竞态条件——`g_cycle_expected` 在空闲循环中快照，`g_dirty` 在
     `wm_flush_dirty()` 中快照，不在同一个 `cli` 窗口下，IRQ12 可能在两者之间
     插入并向累加器追加新矩形

2. **第二轮诊断代码**：将 `g_cycle_expected` 移入 `wm.c`，与 `g_dirty` 在同一个
   `cli` 块中原子快照。同时为累加器添加与 `wm_mark_dirty` 完全一致的帧缓冲裁剪。
   两种误报全部消除。用户用 VNC 进行真实抖动拖拽测试——预期与实际完全一致，
   一次 COVERAGE GAP 都没有。

3. **方向转换**：DIAG 证明了 dirty rect 的 AABB 合并逻辑本身**完全正确**。
   残影依然存在 → 根因不在"该重绘的区域算错了"，而在"该重绘的区域没有被真正
   清干净"。排查方向从 dirty rect 计算逻辑转移到 fill_rect/window_draw 的绘制
   执行本身。

### 根因

**`draw_rect`（边框绘制）与 `fill_rect`（填充）之间的 1 像素语义不一致。**

- `draw_rect(x, y, w, h)` 使用 Bresenham 直线绘制边框，直线的两端点都包含。
  右侧边框覆盖 `x = x+w`，底部边框覆盖 `y = y+h`。整个窗口（含边框）实际占据
  **(w+1) × (h+1)** 像素。

- `fill_rect(x, y, w, h)` 的语义是 **[x, x+w) × [y, y+h)**（半开区间），
  右/下边界不包含。

- `wm_mark_dirty(x, y, w, h)` 使用 `w` 和 `h` 作为宽度/高度，
  `fill_rect` 因此只填充 w×h 像素，仅覆盖 `[x, x+w) × [y, y+h)`。

窗口拖动时，`on_mouse_move()` 标记旧位置和新位置的脏矩形都使用 `win->w, win->h`。
`fill_rect` 清除旧位置的桌面背景色时，只清除了 **[old_x, old_x+w) × [old_y, old_y+h)**，
漏掉了旧窗口右侧边框列 `x = old_x+w` 和底部边框行 `y = old_y+h`，恰好各 1 像素宽。
窗口移走后，这些 1 像素边框残留形成条纹残影。

### 修复

`on_mouse_move()` 中 `wm_mark_dirty()` 使用 `w+1, h+1`（`main.c:423-428`）。

### 方法论教训：共享错误输入的交叉验证失效

这是整个阶段 18 中最有价值的收获，**比 bug 本身更重要**。

DIAG 的诊断架构是：
1. 独立 AABB 累加器（`g_cycle`）在 IRQ12 上下文中接收与 `g_dirty` 相同的
   `wm_mark_cycle()` / `wm_mark_dirty()` 调用
2. 空闲循环中比较两者的快照，检测是否一致

**但如果两个累加器共享同一个错误的输入源，它们的输出会"一致地错误"。**

在这个案例中：
- `wm_mark_dirty(old_x, old_y, win->w, win->h)` — 使用 `win->w`，少算了 1 像素
- `wm_mark_cycle(old_x, old_y, win->w, win->h)` — 同样使用 `win->w`，同样少算 1 像素
- Expected 和 actual 在数学上永远一致，交叉验证根本不可能发现这个错误

**这不是诊断代码设计得不好——这类 bug 对交叉验证是免疫的。** 当两套"独立"
计算都从一个共享的、但恰好错误的输入源获取数据时，任何基于两者比较的验证机制
都会失效。能发现这个 bug 的唯一途径是换一个**完全不同的视角**——从"两个累加器
彼此是否一致"（dirty rect vs cycle accumulator）切换到"累加器覆盖的范围与实际
像素绘制操作覆盖的范围是否一致"（dirty rect vs draw_rect 实际覆盖范围）。

**推广到一般情况**：任何交叉验证系统的设计者都应该问自己——
**"被验证方和验证方之间，有没有共享任何假设、输入源或计算逻辑？"**
如果有，这些共享点就是验证的盲区。交叉验证只能检测两套计算**在它们不同的部分**
是否产生分歧——而它们共享的部分，无论对错，都会被验证系统视为"正常"。

### 相关文件

- `wm/wm.c`：`wm_mark_dirty()`（脏矩形标记）、`wm_flush_dirty()`（闲置循环重绘）
- `gfx/primitives.c`：`fill_rect()`（[x,x+w) 半开区间）、`draw_rect()`（含两端点边框）
- `kernel/main.c`：`on_mouse_move()`（拖动时标记脏矩形的调用点）

---

## Decision-013: 现存两处 read-only 诊断输出的保留判断

**日期**：2026-08-13（阶段 19 重做前的项目管理整理）

**背景**：Decision-009 的边界表把"纯 read-only 的诊断输出"列为**不 gate**。
但当时没有给出"什么算可接受的低频诊断、什么算噪音"的具体判据。重做阶段 19
前，对现存两处历史诊断代码做一次明确判断，避免"不置可否"地留着。

**判断对象与结论**：

| 位置 | 内容 | 频率/边界 | 结论 |
|------|------|----------|------|
| `kernel/main.c` `g_drag_move_diag`（阶段 16） | 每次拖动前 8 个移动事件打印 `DRAG: move #N (x,y)` | 每次拖动最多 8 行，且仅在真实拖动时触发 | **保留，不 gate** |
| `drivers/mouse.c` "Diag: first 5 real packets"（阶段 11b） | 启动后前 5 个真实鼠标包 dump flags/dx/dy | 一次性，累计 5 行 | **保留，不 gate** |

**判断依据**：两者都满足 Decision-009 的三个豁免条件——
1. 只读（仅串口输出，不写帧缓冲、不改窗口/鼠标/文件等任何用户可见状态）
2. 有界（8 行/拖动、5 行/启动），不会无限累积
3. 服务于开发调试（拖动命中诊断、鼠标包边界验证），且是当初定位真实 bug 的线索

**反例对照（为什么丢弃了阶段 19 的 `poll_count`）**：上轮 `drivers/keyboard.c`
里的 `poll_count` 诊断每 1024 次 `keyboard_poll_char()` 无条件打印，而 Shell
主循环是"轮询→无数据→yield"的紧循环，1024 次调用只需几秒——结果是**无界、
持续性**的串口刷屏，与上述两处"一次性/低频率"有本质区别。

**由此提炼的判据**（补强 Decision-009）：

> read-only 诊断输出是否可豁免，取决于**频率是否有界**。一次性（前 N 次）、
> 每次事件重置计数（每拖动 8 行）这类有界输出可豁免；随系统持续运行而
> 无限刷屏的输出（每 N 次调用、每 tick、每次轮询）应 gated 或移除。

**执行**：这两处代码保持现状，不改动、不加 gate。

---

## Decision-014: 修复内核堆 backward 合并的“页首必为块头”假设（技术债偿还）

**日期**：2026-11-14（阶段 19 键盘调试中暴露）

**背景**：阶段 19 调试中，执行 `help` 后 shell 永久挂起、IRQ1 不再响应。
现场 `EIP` 位于 `mm/kheap.c` 的 `coalesce_backward()` 循环，`EFLAGS.IF=0`，
`pic0 irr=0x03 / imr=0xb8 / isr=0x00`（IRQ0/IRQ1 都在挂起、均未屏蔽）。
根因不是键盘驱动，而是阶段 3 引入、阶段 8b 保留至今的堆合并缺陷。

**根因**：`kheap_init()`（16 页）和 `heap_expand()`（4 页）把一次连续
`pmm_alloc_contiguous_pages()` 的结果当作**一个多页块**插入空闲链表。
`kmalloc` 切分后，块会跨页；但 `coalesce_backward()` 仍从
`page_of(b)`（页首）起走 size 链。块跨页时页首落在某个块的**数据区**，
读到的“size”是用户数据：读 0 就死循环；读成看似合法的值就可能把 `b`
的跨度合并到一个非相邻块上，破坏 `Σ块size == 区域长度` 不变量。

**决策**：
1. 维护一个**堆区域表**（base/end），初始区和每次扩展各登记一项；
2. `coalesce_backward()` 从 `region->base` 起走链，必须精确落在 `b`；
3. 加入有界保护：size ≥ `MIN_BLOCK_SIZE`、8 字节对齐、不越出 `region_end`、
   每步严格前进、不得越过 `b`；任一失败即放弃合并，由 `kfree` 走
   `fl_insert(b)`，**绝不死循环**；
4. `coalesce_forward()` 的**合并范围保持“仅本页内”不变**，只加合法性检查
   （包括不越过 `region_end`）。跨页 forward 合并涉及分配行为变化，另开提交。

**不变量**：区域内所有块 `size` 之和恒等于区域长度；链首为 `region.base`，
链尾精确等于 `region.end`。打破它的路径：旧 backward 从页首起走、size 被
写坏后的 forward 误合并、地址加法回绕、非 `kmalloc` 指针/double free。
新保护使这些情况最多导致“放弃合并”，不会挂死。

**失败行为**：区域表满时 `heap_expand()` 在 `pmm_alloc` **之前**返回 0，
`kmalloc` 返回 `NULL`，调用方已有处理，不泄漏页。区域上限由
`MAX_HEAP_REGIONS = ((MAX_HEAP_PAGES - HEAP_INIT_PAGES) / EXPAND_PAGES) + 1`
推导（当前 1+60=61），不再使用与页容量无关的“64”。

**验证**（DEV_BUILD 自测 + release 交互）：
- 未修复 coalesce：`[heap_check] OK` 后，自测在 `kfree` 多页块内的块时
  停住；串口最后一行 `kfree mid-page block (pre-fix hang expected)`，
  `EIP` 在 `coalesce_backward` 循环，`IF=0`。
- 修复后：自测返回；`[heap_check] OK regions=1 blocks=3 free=3`（自测后）；
  20 次 `help` + `ls` + `echo hi` 后 `CPL=3`、`pic0 irr=00 / imr=b8 / isr=00`。
- GDB：`b=0x154550, size=0x2AB0`（`SYSCALL_WRITECONSOLE`，len=233），
  `page_of(b)=0x154000` 而 `region->base=0x153000`；函数返回 0，未挂死。

**遗留**：`mm/kheap.h` 顶部注释仍写着“blocks never span pages / every heap
page starts with a valid block header”，与事实不符；按本次“仅改 `mm/kheap.c`”
的范围约束未改，应作为文档债在下一次堆相关提交中修正。

---

## Decision-015: 阶段 19 键盘补完的范围取舍与技术债

**日期**：2026-11-14

**背景**：阶段 19 验收发现 Caps Lock 缺失、0xE0 扩展码被下放到主表处理、缓冲区溢出静默丢弃。补完只覆盖输入正确性相关部分，以下能力明确不做，作为技术债记录。

**本次完成**：
1. 0xE0/0xE1 有界状态机；假 Shift（E0 2A/36/AA/B6）与 E0 1C（小键盘 Enter）不产字符、不改修饰键；小键盘 `/` 放行为 `'/'`；
2. 左右 Shift 独立位图，释放其一不影响另一位；
3. Caps Lock（仅字母 XOR，typematic 重复 make 不重复翻转）；
4. 环形缓冲丢弃计数 + DEV 构建一次性串口报告（release 二进制不含报告字符串）。

**不做的技术债**：
1. **typematic 配置**：未通过 0xF3 设置延迟/速率，重复依赖 BIOS 默认（约 500ms/30Hz），无软件重复实现。
2. **8042 控制器初始化**：未做自检、disable/enable、translation 确认，完全依赖 BIOS 默认（translation 开启）。
3. **LED 同步**：未发送 0xED，Caps/Num/Scroll 指示灯不与软件状态同步。

**已知限制**：
- E0 前缀后的字节若丢失，下一次真实按键会被当作扩展码吞掉（不产字符、不改修饰键），随后状态回到 NORMAL；即该键丢失一次。
- Caps Lock 的 break 丢失时，`MOD_CAPS_DOWN` 保持置位：下一次 make 被忽略、其 break 清除，再下一次 make 才恢复翻转（最多两下按键自愈）。
- 小键盘映射（QEMU 实测）：`kp_0` → 0x52，主表为 0，未实现 NumLock 故不产字符；`kp_multiply` → 0x37，主表即 `'*'`；`kp_divide` → E0 35，扩展路径放行 `'/'`；`kp_enter` → E0 1C，按设计忽略。

**Why**：保持驱动最小、可验证；当前 shell 只需要 ASCII 文本输入。

**How to apply**：阶段 20 文本框若需要方向键/编辑键，需先扩展扩展码映射并补 key-up 事件；typematic/8042/LED 在真正需要时再实现并单独验证。

---

## Decision-016: 阶段 20 按键事件接口与文本框架构

**日期**：2026-11-14  
**状态**：已定稿（提交 0–5 与满缓冲诊断修复已合入；焦点策略已人工验证）  
**详设**：`docs/phase20-design.md`

**背景**：阶段 19 的键盘驱动只产出 ASCII，无法表达方向键、编辑键、修饰键和按键释放，也无法安全地同时服务 shell（READCHAR）与 GUI 文本框。阶段 20 需要在不破坏旧 shell 的前提下引入结构化输入。

**决策**：

1. **事件模型采用 USB HID Usage Page 0x07 键码**，事件结构固定为
   `{uint16_t usage; uint8_t ascii; uint8_t mods; uint8_t flags; uint8_t pressed;}`
   = 6 字节，并加 `_Static_assert(sizeof(key_event_t) == 6)`。ASCII 仍由内核按
   `mods` 查表产生，事件同时携带 usage 与 ascii。
2. **64 槽 SPSC 事件环**（容量 63，保留空/满区分）。IRQ1 只写 `key_head`，
   idle 消费者只写 `key_tail`；先写数据再推进 head，先读数据再推进 tail，
   使用 `volatile` + 编译器屏障。环本身不依赖 `cli`；消费者在 idle loop
   运行，**保持 IF=0**：每轮泵之前显式 `cli`（不增加 `sti`），每轮最多取
   32 个事件。SPSC 规则保留，防止未来把泵移到 IF=1 上下文时退化。
3. **单事件环 + READCHAR 路由**：IRQ 不再直接写旧 ASCII 环。idle 消费者
   在有文本框焦点时把事件交给控件，否则把带 `KEY_FLAG_ASCII` 的 make 事件
   写入旧 256 字节 ASCII 环，`keyboard_poll_char()` 签名与语义不变，
   旧 shell 零改动。文本框获得焦点时设置 pending 标志，由 idle 有界清空
   旧 ASCII 环，防止陈旧输入泄漏。这是**有意的行为变化**：被丢弃的是
   内核 256 字节环中尚未被 shell READCHAR 取走的字符；已经进入 shell
   用户态行缓冲的字符不受影响。选择丢弃是为了避免失焦后出现延迟幽灵
   输入，输入归属以点击瞬间的焦点为准。
4. **键盘焦点由 WM 单一持有**（`textbox_t *g_kbd_focus`）。点击文本框设置，
   点击非文本框清除；`wm_remove_window()` 必须调用 `wm_clear_focus_for(win)`，
   保证“窗口不在 Z 序数组中时没有指向其控件的焦点”。焦点读写用短
   `cli/sti` 临界区固定顺序。
5. **文本框模型/渲染分离**：`textbox_t` 保存 `buf/len/cursor`，`textbox_draw`
   负责绘制。第一版只做单行、固定 128 字节、插入/退格/删除/左右/Home/End，
   不做选区、剪贴板、多行、滚屏、光标闪烁和 Enter 提交。初稿的 64 字节
   没有技术依据，按与 shell 行缓冲（127 字符）同量级的约定改为 128。
6. **宿主机可测试性**：把状态机与映射表抽为纯函数
   `drivers/keyboard_core.c`，驱动层只保留 I/O、事件环与 READCHAR 环。
   宿主 fuzz 的恢复属性为：垃圾前缀后喂 2 个干净字节，断言
   `kbd_core_state() == KBD_NORMAL` 且输出与按当前 `mods` 查表一致，
   并与独立参考模型做逐字节差分。Shift 位只允许被真实
   `0x2A/0x36/0xAA/0xB6` 改动（属性 2 保持）。
7. **窗口关闭自检必须 gate**：聚焦文本框 → 关闭窗口 → 断言焦点为 NULL、
   窗口已移除、后续输入回到 shell。该自检修改用户可见状态，按
   Decision-009 用 `KUMO_DEV_BUILD` 包裹。

**备选与拒绝理由**：
- 每窗口一条键盘队列：单键盘场景下引入多队列同步与“谁收输入”歧义，拒绝。
- 直接让 IRQ 分发/绘制：违反阶段 19 的中断路径约束（零输出、零阻塞），拒绝。
- 事件直接进用户态：阶段 20 仍是内核态 GUI，迁移是长期方向；事件结构不含
  内核指针，已为后续 syscall/消息队列预留。

**后果与遗留**：
- 旧 ASCII 环与事件环在过渡期并存，语义由 idle 路由统一；T3/T4 场景必须
  覆盖“失焦后 shell 恢复”。
- `sizeof(key_event_t)` 变化会破坏容量计算，静态断言强制同步。
- typematic 软件重复、8042 初始化、LED 同步仍为技术债（Decision-015）。
- 扩展键映射须先用 QEMU trace 实测 Set 1 字节再写断言。

**补充（2026-11-14 审阅）**：

1. **ASCII 路由的延迟分析**：当前 IRQ0 抢占周期 `T ≈ 54.9 ms`，环形轮转下
   有 `K` 个可运行任务时 idle 最坏间隔为 `K × T`；每轮泵最多 32 个事件，
   63 槽积压最坏需 2 轮，即约 `2K × T`（当前 `K≈2` 时约 110–220 ms）。
   idle 服务率约 `582/K 事件/s`，而普通打字约 10–20 事件/s、按住键的
   typematic 上限约 60 事件/s；持续溢出条件约 `K > 9.7`，突发溢出需
   约 1.05 s 没有 idle 轮次（或 IRQ1 被屏蔽同等时间）。注意 8042 输出
   缓冲只有 1 字节，长时间屏蔽 IRQ1 会先在硬件层丢字节，软件计数看不到。
   **方案 A（推荐）：保持 idle 路由**，延迟有界、IRQ 路径最小、与阶段 18
   一致；**方案 B：IRQ 内直接路由 ASCII**，延迟更低但引入焦点竞争与双路径
   语义，GUI 事件仍需事件环。仅当 T8 实测不可接受时，才考虑只把“无焦点
   的 ASCII 路由”移入 IRQ。
2. **IF 状态定为 IF=0 的有界泵**：`task_yield()` 返回 idle 时 IF=0，
   `wm_flush_dirty()` 末尾会 `sti`，因此 idle 每轮在泵之前显式 `cli`，
   **不为阶段 20 增加 `sti`**。泵上界 32 个事件，cli 窗口远小于一次重绘。
   旧 ASCII 环的生产者（idle 泵，IF=0）与消费者（READCHAR 系统调用，
   0xEE 门，IF=0）在单核上不可能并发；焦点切换时由同一个泵清空，也安全。
   SPSC 规则保留，防未来改动。
3. **文本框容量改为 128 字节**：初稿 64 无技术依据；128 与 shell 行缓冲
   （127 字符 + 终止符）同量级，仅增加 64 字节常驻内存。
4. **焦点清空旧 ASCII 环是有意行为变化**：丢弃的是内核环中尚未被
   READCHAR 取走的字符；shell 已进入用户态行缓冲的内容不受影响。理由与
   丢失范围见 `docs/phase20-design.md` 第 4 节。
5. **验证新增 T8**：DEV 下运行不让出的 CPU 密集用户任务并连续输入，
   观察不挂起、`key_drop_count` 预期为 0、延迟不超过 `2K × T`、
   任务结束后输入恢复。
6. **IRQ12 共享状态核查（2026-11-14）**：IRQ12 路径确实写 `g_dirty`
   （`on_mouse_move()` → `wm_mark_dirty()`），并通过 `wm_handle_click()`
   的置顶路径调用 `wm_draw_all()`；mouse 驱动还共享 framebuffer 与
   `cursor_backup/old/visible`。现有 `wm_flush_dirty()` 用 `cli` 快照
   `g_dirty` 并在 `cli` 下完成绘制，IRQ12 只能在这两个窗口之外写。
   阶段 20 的泵不触碰这些状态且在 IF=0 下运行，因此 IRQ12 不可能插入
   泵；保持 IF=0 泵安全。详见 `docs/phase20-design.md` 3.5 节。
7. **PIT 频率技术债**：`K × T`（`K≈2` 约 110–220 ms）的来源是 18.2 Hz
   PIT。提高 PIT 频率需评估 tick 输出、调度粒度与诊断噪声，另立
   定时器/调度项目，不在阶段 20 范围。

**补充（2026-11-15 提交 4b）**：

8. **Enter 在阶段 20 为 no-op**：不插入字符、不清空缓冲、不移动 caret，
   且不提供 `on_submit` 回调。原因：当前没有提交消费者（无应用命令、
   无对话框），此时定义“提交后是否清空”只能靠猜；清空会销毁用户输入，
   回调又会让纯模型依赖调用方状态。第一个真实消费者出现时再补
   `on_submit` 与清空策略，并用单测固定行为。详见
   `docs/phase20-design.md` 6.2 节。
9. **HID usage 与修饰位单一来源**：`KBD_MOD_*` 与编辑器用到的
   `KBD_USAGE_*` 统一声明在纯头文件 `drivers/keyboard_core.h`，
   `wm/textbox_model.c` 直接 include，不再本地镜像；驱动映射表也改用
   这些常量，避免三处字面量漂移。该头文件不引入内核依赖，宿主机测试
   可原样编译。

**补充（2026-11-15 提交 5 与人工验证）**：

10. **焦点策略是已验证的决定**：人工在 VNC 下确认——点击文本框获得焦点；
    点击同窗口标题栏、关闭按钮、桌面、计算器按钮均清除焦点；Esc 清除
    焦点；关闭持有焦点的窗口不崩溃且输入回到 shell。手感可接受，
    **维持现状**，不再作为待定技术债跟踪。未来若引入多文本框或键盘
    导航，再评估 Tab 焦点切换与全局焦点链。
11. **阶段 20 之后的技术债清单**（明确不在阶段 20 内处理）：
    - **PIT 频率提升**：18.2 Hz 决定 idle 最坏间隔（K≈6 时约 330 ms）。
      提高频率需评估 tick 输出、调度粒度与诊断噪声，另立定时器/调度项目。
    - **文本框高级编辑**：选区、剪贴板、多行、滚屏、光标闪烁。
    - **Enter 回调**：`on_submit` 与提交后清空策略，等第一个真实消费者。
    - **事件环阻塞式读**：当前 READCHAR 是非阻塞轮询 + YIELD；用户态若需
      阻塞读取，应为每个消费者提供等待队列，不能在事件环上忙等。
    - **鼠标事件队列**：IRQ12 仍直接分发点击/移动并标脏，尚未事件化；
      多窗口拖拽或高精度输入前需要独立的鼠标事件队列与消费者。
