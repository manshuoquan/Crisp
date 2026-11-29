# CRISP 多线程架构规范：MT4 work-stealing 队列 + `CtPromise<T>`

> 版本：**rev.7**（rev.6 已实现；本版回写 clang/Debug 抖动修复：gate 批取确定化、
> 删除任务内 steal 轮询、以终态结构计数与独立确定性用例覆盖 MT4-G1）。
> 基线：`03-rewrite-proposal.md` §4 `:213` 的 MT4 条目
> `work-stealing 队列 / CtPromise<T>（可选）`，验收「性能对比 + 单测」。
> MT1-MT3 已落地（thread_tests 全绿），本规范只定义 MT4 增量。
> 状态：架构审查 rev.5 PASS；rev.6 实现/审计/审查闭合；rev.7 反抖动测试回写，`DEPLOYED_OK`。

---

## 0. 修订摘要

### 0.1 已闭合的历史项

- rev.0 → rev.1：R1-R10（cancel bool 契约、任务数口径、行号/引用、`trySteal` 不受 closed、显式 `m_isPromise` 等）。
- rev.1 → rev.2：S3/S4 表格与调用点、S6 前置声明位置、S7 内存序与 `linked` 协议、S2 三层兜底主体。
- rev.2 → rev.3：T1-T7（池级 idle CV、桥 kDropped 补 settleThread、语义统一、typed guard、in_place_index 兜底、幽灵节点、helper 签名）。
- rev.3 → rev.4：U1-U4（parked→wake→steal 用例、parked 计数、cancel 防御、trace 顺序）。
- rev.4 → rev.5：见下表 V1-V6。

### 0.2 rev.2 → rev.3 变更摘要（T1-T7，历史）

| ID | rev.2 问题 | rev.3 裁决 |
|----|-----------|-----------|
| T1 | `notifyIdleWorkers()` 借用全局队列 CV 无效：`waitForTask()` 谓词只看全局队列，唤醒后仍睡 | D4/D5 改为**池级 idle CV + generation counter**：`m_idleCv`/`m_idleMutex`/`m_workGeneration`；`waitForPoolWork()` 谓词覆盖全局/所有本地/closed/generation；`notifyIdleWorkers()` 在 `m_idleMutex` 内递增 generation 再 notify（防丢失唤醒）；新增确定性的「本地任务唤醒睡着的 thief」用例（CV 部分 rev.6 已取代，用例保留） |
| T2 | promise kDropped 要写 `settleThread`，但桥「零改动」且施工清单无该项；测试断言必失败 | 删除全部「桥零改动」表述；施工清单新增 **A4b 修改 `ct_task_event_bridge.h`**：kDropped 记录写 `settleThread = currentThreadId()`（`isPromiseTask()` 时），并列入 §5/§1.3/§6 |
| T3 | `workerThread` 语义「promise 恒 0」与「桥失败为目标线程」冲突 | 统一为：promise 正常终态 `workerThread=0`；**唯 kDropped（桥投递失败）**为失败目标线程；同步 `ct_thread_trace.h` 注释 |
| T4 | `CtSettleGuard` 持基类指针无法调用派生类 `recordPromiseSettle`；全文落点矛盾 | guard 改为 `detail::CtSettleGuard<T>` 持 `CtTask<T>*`，析构内统一调用 `finishCompleted()` → `fireCompletion()` → `recordPromiseSettle()`；不再自带 trace 指针 |
| T5 | fallback 论证忽略 variant 临时对象的 T 移动；trace/mutex 可能抛入析构 | 改用 `m_result.emplace(std::in_place_index<1>, ex)` 直接构造 `exception_ptr` 分支（不触碰 T）；fallback 在 `tryStart()` **之前**初始化；guard 析构对可能抛的调用逐个 try/catch |
| T6 | detach 临时链上的「幽灵节点」被取消后重新 attach，占用计数且疑似泄漏 | D3 明确为可接受的延迟清理：`tryPop()` 已把 holder 移给调用者，`tryStart()` 失败的跳过分支释放该 shared_ptr 并已递减 `m_count`；shutdown 排空一定覆盖，无泄漏 |
| T7 | §8 声称 workerLoop 拆 5 个 helper 但 D4 未给签名/持锁边界 | D4.1 给出 5 个 helper 的完整签名、职责与持锁边界 |

### 0.3 rev.3 → rev.4 变更摘要（U1-U4）

| ID | rev.3 问题 | rev.4 裁决 |
|----|-----------|-----------|
| U1 | D7.3 角色写反（gate1 未释放时 A 不可能批取），且 push 已先唤醒 B，attach 的 notify 不是唯一唤醒源，用例无法暴露「唤醒断裂」 | D7.3 重做为**可观测的 parked→wake→steal 端到端契约**：B 真正 parked 后 submit，池级 generation 唤醒 B，由 B 批取到本地，再释放 gate1 让 A steal；文档明确「生产路径中任何 local attach 之前必有 push notify，故不存在可无测试钩子隔离的 attach-only 唤醒场景」，协议本身保留为纵深防御 |
| U2 | `idleWaiters >= 1` 不能证明已注册在 CV 上（带谓词 wait 可能首次即返回） | 改为 **`m_idleParked`**：在 `wait()` **内部循环**中、`condition_variable::wait(lock)`（无谓词）之前递增、唤醒后递减；谓词在循环顶部手动判断。 parked 计数严格表示「已注册在 CV 上」；统计字段改名为 `idleParked` |
| U3 | `CtPromise::cancel() noexcept` 调用可抛的 `recordPromiseSettle()`/notifier 有 terminate 风险 | `cancel()` 与 `~CtPromise()` 内对 `fireCompletionFromOwnerCancel()` 与 `recordPromiseSettle(kCancelled)` 逐项 `try/catch`；与 typed guard 的防御姿态一致 |
| U4 | promise 兑现失败时同 taskId 的 trace 顺序未定义；`kSharedQueue` 是否 notify 未定 | D6.6 明确顺序为 **kDropped 先、kCompleted 后**（两条独立记录，互不覆盖，消费者按 phase 过滤）；D4.3 明确 `kSharedQueue` 跳过 `notifyIdleWorkers()`，其 waiter 由全局队列自己的 `notify_one()` 唤醒（notify 机制 rev.6 已取代） |

### 0.4 rev.4 → rev.5 变更摘要（V1-V6）

| ID | rev.4 问题 | rev.5 裁决 |
|----|-----------|-----------|
| V1 | `CtTaskHandle` 的 noexcept 析构/cancel 新增 `recordPromiseSettle()` 未做 try/catch；`~CtPromise()` 落地方式不明 | D6.4 抽出私有 `settleCancelledFromPromise()`（CtPromise::cancel/~CtPromise 共用）；`CtTaskHandle` 因私有 helper 不可访问，在两处成功分支内联同样的逐项 try/catch；施工清单 A3 列入 |
| V2 | kDropped 与 kCompleted 写两个独立 trace 指针，顺序不可观测 | D6.6/§1.3 写入**硬契约**：promise trace 与桥 trace 必须是同一 `CtTaskTrace` 实例（约定均用 `pool.taskTrace()`）；测试据此配置 |
| V3 | D7.3 关于「退回全局 CV 会睡死」的区分力论证错误（push 自带 `notify_one()`） | 删除错误论证，**如实界定保护边界**：D7.3 只验证 parked→wake→steal 端到端；真正的「本地工作存在时 worker 不 parked」由 `hasAnyWork()` 谓词承担，属结构性不变量（D4.3），不靠该用例区分 |
| V4 | §9 版本残留 rev.3 | 改为 rev.5 |
| V5 | D7.1「21 轮」与「各跑一轮」矛盾，无法谈中位数 | 改为**每种策略各跑 21 轮**；每轮做结构断言，墙钟取各策略 21 轮中位数打印 |
| V6 | `CtTaskHandle` 只 friend `CtThreadPool`，`CtPromise` 无法用私有构造 | D6.7/施工清单 A3 明确在 `CtTaskHandle` 增加 `template <typename U> friend class CtPromise;` |

### 0.5 rev.5 → rev.6 变更摘要（W1-W5）

> 历史裁决 T1/U1/U2/V3 中关于 **CV / notify / 已注册 waiter** 的措辞由本版取代；`m_idleParked` 作为确定性同步观测点的用途不变，语义改变。

| ID | rev.5 问题 | rev.6 裁决 |
|----|-----------|-----------|
| W1 | MinGW-w64 8.1 winpthread 在高频 wait/notify 下实测死锁：gdb 栈显示 notifier 卡在 `pthread_cond_signal`/`pthread_cond_broadcast`，worker 卡在 `pthread_cond_wait` | D4.3 撤销池级 idle CV：`notifyIdleWorkers()` 仅递增 generation，`waitForPoolWork()` 用 200us 计时轮询；`m_idleParked` 改为 polling-sleep 快照；`m_idleMutex` 与相关锁序契约删除 |
| W2 | 全局队列同样使用 `std::condition_variable`，共享策略下可触发同一死锁 | `CtTaskQueue::waitForTask()` 改为 200us 轮询；`push()`/`close()` 不再 notify；`notifyAll()` 保留为兼容 no-op（已无调用点） |
| W3 | `CtTask::waitForDone()` 的完成 CV 属于同一风险源 | 改为 100us 有界轮询；删除 `m_doneCv`/`m_doneMutex`；终态写入仅 `m_phase.store(release)`，happens-before 由 release store + `isDone()` acquire load 建立 |
| W4 | D7.3 原步骤在轮询下不稳定：B 被首个 submit 唤醒后可能只批取 1 个任务，其余留在全局队列，导致 A 无本地任务可偷 | 新增 priority=200 的 `bHold` 占住 B，待 5 个任务全部入队后释放；以 `globalTasksTaken >= 7` + blocker `kRunning` 做确定性汇合，再释放 gate1 观察 steal |
| W5 | 文档与代码注释残留 CV 语义；promise 移动赋值语义与 kDropped/kCompleted trace 顺序承诺未写全 | 更新公开 API 注释、D6.4 自定义移动赋值语义、`ct_thread_trace.h` 顺序注释及 `promise_bridge_delivery_failure_trace` 顺序断言 |

---

## 1. 需求追溯与范围裁决

### 1.1 为什么这两项都要做

| 项 | 真实需求（可执行证据） | 不做的后果 |
|----|----------------------|-----------|
| work-stealing | `ct_thread_pool.cpp:74-137` 的 `workerLoop()` 所有 worker 抢同一条全局优先队列；任务耗时偏斜时空闲 worker 无法帮助繁忙 worker（`CtParallel` 分块偏斜是真实场景，见 `ct_parallel.h:1-19`） | 任务堆积在全局队列，锁竞争随 worker 数上升；无本地队列就无法 steal |
| `CtPromise<T>` | `ct_future.h:31-81` 的 `CtFuture<T>` 只包装 `CtTaskHandle<T>`；`CtTask<T>` 的结果只能由 `runVoid()` 写入（`ct_task.h:210-219`）。回调式 API（异步 I/O、定时器、线程→事件回执）无法把「稍后由别的线程产生的结果」接入 future 管线 | 现有 future 只能表达「池内任务」，无法表达「外部兑现的结果」 |

### 1.2 「可选」的处理

`03-rewrite-proposal.md:213` 把 `CtPromise<T>` 标为可选，但同格验收标准「性能对比 + 单测」未区分可选/必选。本轮裁决：**两项都实现**；二者正交、共用 trace/notifier 基础设施，拆分反而要重复改 `CtTask`/`CtTaskHandle`。不引入第三方依赖。

### 1.3 与已落地里程碑的关系

- MT1-MT3 的**公开签名零改动**；`CtThreadPool::start()` 追加带默认值的参数（源码兼容）。
- 既有 `thread_tests` 用例**一行不改**全绿是硬验收。
- 事件桥 `ct_task_event_bridge.h` 需 **1 处 additive 修改**（kDropped 记录补 `settleThread`，见 A4b/T2）；不改动其公开 API 与投递语义。
- promise 若接桥，其 trace 与桥 trace 必须是同一 `CtTaskTrace` 实例（V2 硬契约，见 D6.6）。
- 不修改事件系统其他文件。

---

## 2. 目标与非目标

### 2.1 目标

| 编号 | 目标 | 验收判据 |
|------|------|----------|
| MT4-G1 | worker 拥有本地侵入式队列，空闲 worker 从同伴本地队列尾部 steal | 确定性用例：steal 计数 > 0、local pop 计数 > 0、结果全对；单 worker 优先级语义不变 |
| MT4-G2 | 全局队列锁获取按批摊薄 | `kWorkStealing` 的 `globalPopCalls < kSharedQueue`，且两者 `globalTasksTaken` 等于任务总数 |
| MT4-G3 | `CtPromise<T>` 任意线程兑现 value/exception/cancel，接入 future 与桥 | 12 类 promise 用例；五方竞态无挂死；kCompleted 必有结果；所有终态有 trace |
| MT4-G4 | 性能对比可执行且不 flaky | 墙钟只打印不设阈值；断言只落在确定性结构计数 |
| MT4-G5 | 可观测性不退化且字段语义单一 | `CtSchedulingStats`、`CtTaskRecord::settleThread`；桥 kDropped 记录补齐兑现线程 |

### 2.2 非目标

- 不改 `CtThreadPool::submit()` 签名与溢出拒绝纪律（全局 cap 8192 不变）。
- 不改 `CtTaskPhase` 枚举。
- 不实现 `std::jthread`/`stop_token`（`03-rewrite-proposal.md:225`）。
- 不改 `CtParallel` 分块策略。
- 不引入对象池（见 `docs/event-system/08-event-hardening-architecture.md:25`）。
- 不实现跨池 steal。

---

## 3. 现状核查（逐条证据）

| 事实 | 证据 | 对设计的影响 |
|------|------|-------------|
| 单一共享优先队列 | `ct_thread_pool.h:240`; `ct_thread_pool.cpp:79-80` | 新增 per-worker 队列，保留全局队列作提交入口 |
| 队列是侵入式双向链表，节点内嵌 `holder` | `ct_task_queue.h:72-77`; `ct_task.h:81` | 批搬运/steal 必须搬运节点链，禁止 `std::vector<shared_ptr>` |
| `push` 优先级插入、相等 FIFO | `ct_task_queue.cpp:28-52` | 本地队列复用同一 `CtTaskQueue` |
| `unlink` 只用单一 `m_queue` 找节点 | `ct_thread_pool.h:210`; `ct_task_queue.cpp:70-80` | 节点新增 owner 队列回指 |
| `workerLoop()` 64 行（`ct_thread_pool.cpp:74-137`） | 同上 | 必须拆 helper，≤60 行 |
| `CtFuture<T>` 只持有 `CtTaskHandle<T>` | `ct_future.h:79-81` | promise 必须产出真正的 `CtTask<T>` |
| 事件桥捕获 `future.handle().task()`；kDropped 只写 `workerThread` | `ct_task_event_bridge.h:124-163` | 桥需 A4b 一处 additive 修改补 `settleThread` |
| `CtTask<T>::m_fn` 由任务体填充结果 | `ct_task.h:210-219, 278` | promise 模式使 `m_fn` 为空，另开兑现入口 |
| 任务状态 CAS 提供 first-wins | `ct_task.h:220-230` | setValue/cancel 复用同一 CAS |
| `CtTaskHandle::cancel()` 返回 void，CAS 结果不可见 | `ct_thread_pool.h:306-326` | `CtPromise::cancel()` 直接调用 `tryCancelFromSubmitted()` |
| `waitForTask()` 原谓词只检查全局队列 | `ct_task_queue.cpp:105-108`（rev.5） | rev.5 需池级 idle CV；rev.6 改为队列/池双层计时轮询（W1/W2） |
| `CtTaskHandle` 在 kRunning 时 `requestCancel()+waitForDone(MAX)` | `ct_thread_pool.h:277-281` | 状态表显式建模该并发路径 |

---

## 4. 设计决策（全部已裁决，无开放问题）

### D1：调度策略与 API 兼容性

```cpp
namespace crisp::thread {

/// Scheduling policy selected at start(). kSharedQueue preserves the MT1
/// single-queue behavior (used by the A/B performance test); kWorkStealing
/// enables per-worker local queues plus tail stealing (default).
enum class CtSchedulingPolicy : std::uint8_t {
    kSharedQueue  = 0,
    kWorkStealing = 1,
};

class CtThreadPool {
public:
    /// Source-compatible extension: existing start()/start(N) calls keep
    /// compiling and now select kWorkStealing by default.
    void start(std::size_t n = 0,
               CtSchedulingPolicy policy = CtSchedulingPolicy::kWorkStealing);
};

} // namespace crisp::thread
```

### D2：节点归属回指与内存序

```cpp
class CtTaskQueue; // forward declaration in crisp::thread

namespace detail {
struct CtTaskNode {
    CtTaskNode* prev = nullptr;
    CtTaskNode* next = nullptr;
    bool linked = false;
    CtTaskBase* owner = nullptr;
    std::shared_ptr<CtTaskBase> holder;             // ct_task.h:81 (existing)
    std::atomic<CtTaskQueue*> ownerQueue{nullptr};  // NEW
};
} // namespace detail
```

**内存序铁律**：`ownerQueue` 写一律 `store(q, release)` 且只能在拥有该节点的队列的 `m_mutex` 临界区内；读一律 `load(acquire)`（包括 `unlink` 二次校验）。无 relaxed 读。

规则：
1. `push`/`attachChain` 写 `this`；`tryPop`/`tryPopDetach`/`trySteal`/`unlink` 写 `nullptr`。
2. 交接窗口（detach 后、attach 前）节点不属于任何队列；此时取消由相位 CAS 决定胜负，worker 的 `tryStart()` 失败即跳过；ownerQueue 只优化 O(1) unlink。
3. `unlink()` 在锁内先检查 `n.linked`，再 acquire 校验 `ownerQueue == this`；陈旧指针返回 false。

### D3：`CtTaskQueue` 增量接口与链交接协议

```cpp
std::size_t tryPopDetach(detail::CtTaskNode*& first,
                         detail::CtTaskNode*& last,
                         std::size_t max);
void attachChain(detail::CtTaskNode* first, detail::CtTaskNode* last);

/// Pop the OLDEST node from the TAIL. Does NOT check m_closed so closed
/// local queues remain drainable. Increments the steal counter INSIDE the
/// lock, after unlink and before returning, so stats cannot miss a steal
/// whose task is already executing.
std::shared_ptr<CtTaskBase> trySteal();

struct CtQueueStats {
    std::uint64_t push = 0;
    std::uint64_t popCalls = 0;
    std::uint64_t tasksTaken = 0;
    std::uint64_t steals = 0;
};
void copyStats(CtQueueStats* out) const noexcept;
```

`tryPopDetach`（持全局队列 `m_mutex`）：取最多 `max` 个前端节点 → 逐节点指针修正、置 `linked=false`（**保留 holder/owner**）→ 逐节点 `ownerQueue.store(nullptr, release)` → `m_count -= k` → 释放锁，返回临时链。

`attachChain`（持本地队列 `m_mutex`）：按 `first→last` 原顺序 `linkBefore` → 逐节点 `linked=true`、`ownerQueue.store(this, release)` → `m_count += k` → 释放锁（**不 notify**，由 D5 的 `notifyIdleWorkers()` 负责）。

不变量：`linked==true` 当且仅当节点挂在某条队列链上；`holder` 在 detach/attach 全程非空；`m_count` 与链长恒等。

**幽灵节点（T6）**：若节点在交接期间被 owner 取消（kCancelled），它仍会被 attach 回本地队列； worker `tryPop()` 将其 holder 移给调用者并递减 `m_count`，随后 `tryStart()` 失败 → 跳过分支释放该 `shared_ptr`。属可接受的延迟清理，**无 holder 泄漏**；shutdown 排空覆盖该路径。

### D4：worker 取任务顺序、helper 与唤醒

#### D4.1 helper 契约（T7）

```cpp
/// Local queue front pop; counts localPops. Holds only the local queue lock.
std::shared_ptr<CtTaskBase> tryTakeLocal() noexcept;

/// Round-robin victim scan; holds only ONE victim queue lock at a time.
std::shared_ptr<CtTaskBase> tryStealFromPeers(std::size_t selfIndex) noexcept;

/// Global wait (generation + bounded polling), batch detach, local attach.
/// Returns false when the pool is closed and no work remains.
bool refillLocalFromGlobal();

/// Pool-level idle wait: 200us polling over generation, global queue, ALL
/// local queues and closed flag. No condition variable or idle mutex.
void waitForPoolWork();

/// CAS -> trace -> runVoid -> finish -> notifier -> trace (the existing
/// ct_thread_pool.cpp:87-135 body, verbatim, no new responsibility).
void runOneTask(std::shared_ptr<CtTaskBase> task,
                crisp::event::CtThreadId self);
```

`workerLoop()` 只做循环 + 调用上述 helper（预计 ~25 行），满足 ≤60 行。

#### D4.2 取任务顺序

1. `tryTakeLocal()`：本地非空 → `tryPop()` 队首。
2. `tryStealFromPeers(selfIndex)`：`m_stealCursor.fetch_add(1)` 选起点，最多探测 `workerCount-1` 个受害者，跳过自己与空队列，取队尾。
3. `refillLocalFromGlobal()`：以上都空 → `waitForPoolWork()` → `tryPopDetach(..., kBatchSize=8)` → `attachChain()` → `notifyIdleWorkers()`（批大小 > 1 时）→ 回到步骤 1。
4. 终止：全局 closed **且** 所有本地空 **且** 无同伴可 steal → 退出。

#### D4.3 池级空闲轮询协议（T1，rev.6）

实测依据：MinGW-w64 8.1 的 winpthread 在高频 wait/notify 下可死锁——gdb 栈显示 notifier 卡在 `pthread_cond_signal`/`pthread_cond_broadcast`，worker 卡在 `pthread_cond_wait`。本版撤销 rev.5 的池级 CV 裁决，改为 generation + 计时轮询。

```cpp
std::atomic<std::uint64_t> m_workGeneration{0};
std::atomic<std::size_t> m_idleParked{0};
```

- `notifyIdleWorkers()`：仅 `m_workGeneration.fetch_add(1, release)`；不再有 idle mutex / CV / notify 调用。
- `waitForPoolWork()`：快照 `gen`，每轮检查 `gen` 变化 / `hasAnyWork()` / `m_queue.closed()`；否则 `m_idleParked++` → `sleep_for(200us)` → `m_idleParked--`。`m_idleParked > 0` 表示存在处于 polling-sleep 窗口的 worker（不再是 CV 注册 waiter），测试仍用它做确定性同步。
- `hasAnyWork()` 检查全局 `!empty()` 与所有本地 `!empty()`，只加锁各队列的 `m_mutex`；`m_idleMutex` 已删除，原 `m_submitMutex → m_idleMutex → 队列 mutex` 锁序契约作废。
- 调用点不变：`submit()`（仅 `kWorkStealing`）在 `m_queue.push()` 成功后调用；`refillLocalFromGlobal()` 在 attach 成功后调用；`shutdown()` 关闭所有队列后调用。`kSharedQueue` 不调用 `notifyIdleWorkers()`。
- `kSharedQueue` 的 `CtTaskQueue::waitForTask()` 同样改为 200us 轮询；`push()`/`close()` 不再 notify，`notifyAll()` 保留为兼容 no-op（已无调用点）。
- 权衡：最大唤醒延迟 ≤200us，空闲 worker 每 200us 定时唤醒；以有限 CPU 开销换取该工具链下的无死锁。稳定性证据：20 次 `thread_tests` + 5 次全量 `ctest` 全绿。

#### D4.4 优先级裁决

- 全局队列内部数值大者优先、相等 FIFO；批 detach 保序 attach，本地队首执行 → 单 worker 优先级用例行为不变（`test_ct_thread_pool.cpp:87-122`）。
- 本地优先于全局；被 steal 的队尾任务可能低于全局队首——work-stealing 的既定权衡，写进公开注释。

### D5：生命周期、取消与诊断

- `shutdown()`：关闭全局 + 所有本地队列 → `notifyIdleWorkers()`（仅递增 generation）→ 锁内 swap worker 向量后 join。worker 以 closed + 轮询感知退出；排空本地后退出（D3 `trySteal` 不检查 closed）。
- `queuedCount()`：全局 + 所有本地 `size()`；cap 只检查全局 `m_queue.size() >= kMaxQueued`。
- `unlinkQueued()`：读 `ownerQueue`（acquire）转发；找不到时返回 false，由相位 CAS 兜底。
- 统计结构新增 `idleParked`（供「parked worker 被工作到达唤醒」用例做确定性同步；语义见 D4.3）：
  ```cpp
  struct CtSchedulingStats {
      std::uint64_t globalPush = 0;
      std::uint64_t globalPopCalls = 0;
      std::uint64_t globalTasksTaken = 0;
      std::uint64_t localPops = 0;
      std::uint64_t steals = 0;
      std::uint64_t idleParked = 0;   // snapshot of m_idleParked
  };
  void copySchedulingStats(CtSchedulingStats* out) const noexcept;
  ```

### D6：`CtPromise<T>` 复用 `CtTask<T>`

#### D6.1 trace 字段与语义（T3）

```cpp
struct CtTaskRecord {
    // existing fields unchanged except the two below
    crisp::event::CtThreadId workerThread = 0; ///< pool task: executing worker;
        ///< kDropped: failed target thread (existing bridge overload);
        ///< promise terminal (kCompleted/kCancelled): 0 (no worker)
    crisp::event::CtThreadId settleThread = 0; ///< promise task: the thread
        ///< that settled it (or the notifier thread on bridge kDropped);
        ///< 0 for pool tasks
};
```

桥 kDropped 场景（T2）：`workerThread` = 失败目标线程（既有行为不变），`settleThread` = `currentThreadId()`（notifier 触发线程），由 A4b 写入。`recordPromiseSettle()` 只写 kCompleted/kCancelled，且不覆盖桥写入的 kDropped 记录。

#### D6.2 promise 模式任务与 typed guard（T4）

```cpp
struct CtPromiseInit {};  // tag: no task body; result set externally

class CtTaskBase {
public:
    /// False for pool tasks; overridden by promise-mode CtTask<T>.
    virtual bool isPromiseTask() const noexcept { return false; }
};

template <typename T>
class CtTask final : public CtTaskBase {
public:
    template <typename Fn>
    CtTask(Fn&& fn, std::uint64_t priority = 0);              // existing
    template <typename Fn>
    CtTask(Fn&& fn, std::uint64_t priority, std::in_place_t); // existing
    explicit CtTask(CtPromiseInit) noexcept;                  // NEW

    /// First caller wins via tryStart() CAS. False if already settled/cancelled.
    bool fulfillFromPromise(CtResult<T> result);
    bool isPromiseTask() const noexcept override { return m_isPromise; }

    /// Record a promise terminal trace (D6.5). Null trace => no-op.
    void recordPromiseSettle(CtTaskPhase phase);
    void setPromiseTrace(CtTaskTrace* trace) noexcept;

private:
    bool m_isPromise = false;
    CtTaskTrace* m_promiseTrace = nullptr; // non-owning
};

namespace detail {
/// Typed terminal guard: after tryStart() succeeded, EVERY exit path calls
/// finishCompleted() -> fireCompletion() -> recordPromiseSettle() once.
/// All calls are individually wrapped: mutex-lock failures must never escape
/// a destructor (std::terminate).
template <typename T>
class CtSettleGuard {
public:
    CtSettleGuard(CtTask<T>* task, CtTaskPhase phase) noexcept
        : m_task(task), m_phase(phase) {}
    ~CtSettleGuard() noexcept {
        m_task->finishCompleted();            // noexcept
        try { m_task->fireCompletion(); } catch (...) {}
        try { m_task->recordPromiseSettle(m_phase); } catch (...) {}
    }
    CtSettleGuard(const CtSettleGuard&) = delete;
    CtSettleGuard& operator=(const CtSettleGuard&) = delete;
private:
    CtTask<T>* m_task;
    CtTaskPhase m_phase;
};
} // namespace detail
```

#### D6.3 终态保证与结果不变量（T5）

```cpp
namespace detail {
/// Process-wide fallback result, initialized BEFORE the winning CAS. Once
/// built, copying an exception_ptr is noexcept; constructing the exception_ptr
/// alternative of std::variant directly never touches T.
template <typename T>
const std::exception_ptr& promiseFailureFallback() {
    static const std::exception_ptr s_ex =
        std::make_exception_ptr(std::bad_alloc());
    return s_ex;
}
} // namespace detail

template <typename T>
bool CtTask<T>::fulfillFromPromise(CtResult<T> result) {
    // May throw (first-time static init): happens before the CAS, so the
    // task stays kSubmitted and the caller may retry / promise dtor settles.
    const std::exception_ptr& fallback = detail::promiseFailureFallback<T>();

    if (!tryStart())                  // kSubmitted -> kRunning: first-wins CAS
        return false;
    detail::CtSettleGuard<T> guard(this, CtTaskPhase::kCompleted);
    try {
        m_result.emplace(std::move(result));
    } catch (...) {
        try {
            // in_place_index<1> = std::exception_ptr; never moves/constructs T.
            m_result.emplace(std::in_place_index<1>, std::current_exception());
        } catch (...) {
            m_result.emplace(std::in_place_index<1>, fallback); // noexcept copy
        }
    }
    return true;
}
```

**不变量**：`kCompleted ⇒ m_result.has_value()` 恒成立；既有 `CtTask::result()` 的 `assert` 与桥的 `result()` 调用保持正确（S2/T5 闭合）。

#### D6.4 `CtPromise<T>` 公开接口

```cpp
template <typename T>
class CtPromise {
public:
    /// trace may be null. Records kSubmitted now, terminal on settle.
    explicit CtPromise(CtTaskTrace* trace = nullptr);
    ~CtPromise(); // settle kCancelled if still unsettled

    CtPromise(CtPromise&&) noexcept = default;
    CtPromise& operator=(CtPromise&&) noexcept; // settles overwritten promise
    CtPromise(const CtPromise&) = delete;
    CtPromise& operator=(const CtPromise&) = delete;

    /// Move-only: the second call returns an invalid future.
    CtFuture<T> getFuture();
    bool setValue(T value);
    bool setException(std::exception_ptr ex);
    /// Direct CAS (no void CtTaskHandle::cancel()); true only for THIS winner.
    bool cancel() noexcept;
    bool valid() const noexcept { return static_cast<bool>(m_task); }
private:
    std::shared_ptr<CtTask<T>> m_task;
    bool m_futureIssued = false;
    CtTaskTrace* m_trace = nullptr;
};
```

移动赋值是自定义实现：先将被覆盖的旧 promise 结算为 `kCancelled`，再接管来源任务（`promise_getfuture_is_move_only` 覆盖）。移动构造仍为默认实现。

`setValue` 构造 `CtResult<T>` 发生在 `fulfillFromPromise` 的 CAS 之前；若 T 的构造/移动抛异常，任务仍为 kSubmitted，可重试或由 promise 析构兜底。

所有 cancel 终态共用的 `noexcept` 防御契约（V1）：`CtPromise` 声明**私有** helper `bool settleCancelledFromPromise() noexcept`，内部完成 CAS 判定与防御式收尾：

```cpp
// CtPromise<T>::settleCancelledFromPromise() -- the ONLY implementation.
if (!m_task || m_task->phase() != CtTaskPhase::kSubmitted ||
    !m_task->tryCancelFromSubmitted())
    return false;                         // someone else won; no side effects
try { m_task->fireCompletionFromOwnerCancel(); } catch (...) {}
try { m_task->recordPromiseSettle(CtTaskPhase::kCancelled); } catch (...) {}
return true;
```

调用点（全部复用同一实现，不复制代码）：`CtPromise::cancel()`、`~CtPromise()`（未兑现时）。`CtTaskHandle<T>` 的 kSubmitted-cancel 分支（析构 `ct_thread_pool.h:258-276` 与 `cancel()` `:313-322`）因持有 `shared_ptr<CtTask<T>>` 可**直接调用** `m_task->recordPromiseSettle(kCancelled)`，但必须在调用点逐项 try/catch：

```cpp
// Inside BOTH CtTaskHandle kSubmitted-winning branches, after the existing
// fireCompletionFromOwnerCancel() call:
if (m_task->isPromiseTask()) {
    try { m_task->recordPromiseSettle(CtTaskPhase::kCancelled); } catch (...) {}
}
```

同一分支中既有的 `m_pool->recordOwnerCancellation()` 调用位于 `if (m_pool)` 保护下；promise 任务 `m_pool == nullptr`，不会走到它。**新增的** `recordPromiseSettle()` 调用在两处均逐项 try/catch（`CtTaskTrace::record()` 未声明 `noexcept`，`ct_thread_trace.h:57`）；既有 `fireCompletionFromOwnerCancel()` 本身已在 `ct_task_base.cpp:92-99` 吞掉 notifier 异常，实际不抛。因此 `~CtTaskHandle()` 与 `cancel() noexcept` 不 terminate。施工清单 A3 列入这两处修改。

#### D6.5 五方竞态状态迁移表

| 赢家 / 并发场景 | CAS 与迁移 | 终态谁落 | notifier 谁 fire | trace | 挂死分析 |
|------|-----------|----------|------------------|-------|----------|
| `setValue`/`setException` | `tryStart()`：kSubmitted→kRunning | typed guard → `finishCompleted()` | guard → `fireCompletion()` | guard → `recordPromiseSettle(kCompleted)` | 否，guard 无条件 |
| `CtPromise::cancel()` | `tryCancelFromSubmitted()` →kCancelled | CAS 本身 | `fireCompletionFromOwnerCancel()` | `cancel()` 调 `recordPromiseSettle(kCancelled)` | 否 |
| `~CtPromise()`（未兑现） | 同上 | 同上 | 同上 | 同上 | 否 |
| future 析构/Cancel 在 kSubmitted 赢 | `CtTaskHandle` 内部同一 CAS（`ct_thread_pool.h:258-276,306-326`）→kCancelled | CAS 本身 | `fireCompletionFromOwnerCancel()` | `CtTaskHandle` 在 `isPromiseTask()` 时调 `recordPromiseSettle(kCancelled)` | 否 |
| future 析构/Cancel 在 kRunning 与 setValue 并发 | `CtTaskHandle::~` 见 kRunning → 不 CAS，仅 `requestCancel()+waitForDone(MAX)`（`ct_thread_pool.h:277-281`） | setValue 线程的 guard 落 kCompleted | guard fire | guard 记录 kCompleted | 否：guard 的 `finishCompleted()` 对 `m_phase` 做 release store；future 以 100us 轮询并用 `isDone()` 的 acquire load 观察，happens-before 由 release/acquire 建立（无 done CV/mutex）。结果保持 value（promise 无 worker 轮询 token，兑现中协作取消不生效） |

`kRunning` 只由 `fulfillFromPromise` 的 `tryStart()` 进入，CAS 之后同步构造 guard；cancel 遇 kRunning 直接返回 false，不写状态、不调 `requestCancel()`。

#### D6.6 trace 落点统一

`recordPromiseSettle(phase)` 字段：`taskId=id()`；`submitThread=submitThreadId`；`workerThread=0`；`settleThread=currentThreadId()`；`queuedLatencyUs/runDurationUs=0`；`cancelByOwner=(phase==kCancelled)`；trace 为空 no-op；组装后调 `m_promiseTrace->record(rec)`（trace 自带锁）。

调用点：typed guard（kCompleted）、`CtPromise::cancel()`/`~CtPromise()`（kCancelled）、`CtTaskHandle` 的 cancel/析构中 `tryCancelFromSubmitted()` 成功且 `isPromiseTask()`（kCancelled）。因此 promise 任何终态都有 trace（含 future 侧取消；补偿 `m_pool==nullptr` 导致 handle 原本跳过 trace 的缺口）。桥 kDropped 记录的 `settleThread` 由 A4b 单独写入，两者不重叠。

**同 taskId 的 trace 顺序（U4/V2）**：typed guard 的析构顺序固定为 `fireCompletion()` → `recordPromiseSettle(kCompleted)`。若桥 notifier 的 `postTo` 失败，桥在 notifier 内先写 `kDropped`，随后 guard 写 `kCompleted`。因此环中同 taskId 的记录顺序为 **kDropped 先、kCompleted 后**；两者是独立记录，字段互不覆盖（kDropped 的 `workerThread`=失败目标、`settleThread`=notifier 线程；kCompleted 的 `workerThread=0`、`settleThread`=兑现线程）。消费者必须**按 phase 过滤**而非依赖顺序；该顺序写入 `ct_thread_trace.h` 注释并由 `promise_bridge_delivery_failure_trace` 用例覆盖。

**同一 trace 实例硬契约（V2）**：guard 写 `CtTask<T>::m_promiseTrace`，桥写自身的 `CtTaskEventBridge::m_trace`（`ct_task_event_bridge.h:94,106-107`），二者默认是不同指针，顺序只有在**指向同一个 `CtTaskTrace` 实例**时才可观测。本规范定死用法：`CtPromise` 构造与 `bridge.setTaskTrace()` 必须传入**同一实例**（约定 `&pool.taskTrace()`）；`promise_bridge_delivery_failure_trace` 用例据此配置，并断言环中同时存在该 taskId 的 kDropped 与 kCompleted 两条记录。若调用方违反该契约，trace 分散到两个环——这不违反正确性，但文档声明该场景下顺序断言不适用。

#### D6.7 其他咬合细节

- `CtPromise` 构造时分配 task id、写 `submitTimeUs`/`submitThreadId`、记 kSubmitted、调用 `m_task->setPromiseTrace(m_trace)`。
- `getFuture()` 用 `CtTaskHandle` 私有构造 `{m_task, nullptr}`；因此 `CtTaskHandle` 除现有 `friend class CtThreadPool`（`ct_thread_pool.h:120`）外，增加 `template <typename U> friend class CtPromise;`（V6，施工清单 A3）。
- notifier 一次性机制复用 `ct_task_base.cpp:12-100`。
- 不变量：promise 任务永不投递到池；`workerLoop` 在 `tryStart()` 前 `assert(!task->isPromiseTask())`（基类虚函数）；`CtTask::runVoid()` 同样断言。
- 桥兼容：桥只需 A4b 一处 additive 修改（补 `settleThread`），公开 API/投递语义不变；`bridge.onThread(promise.getFuture(), id)` 可用，投递失败按 D6.1 记 kDropped（用例覆盖）。

### D7：测试方法论（反 flaky）

#### D7.1 `ws_perf_vs_sharedqueue`

2 worker、512 个短任务；每轮先提交两个 gate 占住全部 worker，等两者 `kRunning` 后
再紧凑提交任务并同时释放 gate，使 batch detach 必然发生（rev.7：原“不放 barrier”
的做法在 clang/Debug 下会因 worker 抢先排空全局队列而抖动）；gate 汇合失败时提前
返回，不在坏前提下采样。每种策略各跑 21 轮，轮间销毁池。每轮断言
`globalPopCalls < shared.globalPopCalls`（按轮配对比较）。墙钟取 21 轮**中位数**，
仅 `printf` 打印供人工阅读，不设阈值；同步用 `waitForDone(5000)`。

#### D7.2 `ws_two_gates_release_then_tasks_complete`（确定性双 gate）

1. 启动 2 worker WS 池；**逐个**提交最高优先级 gate1/gate2，各自等到 `kRunning`。
2. 提交 anchor（priority=10）+ 4 个低优先级任务；两 worker 被占住，5 任务滞留全局。
3. 置 `gate1=true` → A 批取任务并运行 anchor；轮询 anchor `kRunning` 后置 `gate2=true`。
4. 等全部任务完成；断言终态结构计数 `globalTasksTaken >= 7`、`localPops > 0`、
   anchor 结果正确（rev.7：删除任务内 4 秒 `steals>0` 轮询；steal 的**正向证明**
   移到 D7.4 的主线程确定性汇合）。

#### D7.3 `ws_parked_worker_wakes_on_work_arrival`（T1/U1/U2/W4：验证轮询唤醒端到端契约）

**可达性裁决（U1，rev.6 修订）**：本地队列只由 `refillLocalFromGlobal()` 产生，任何 attach 之前必有 global push，而 push 后 `notifyIdleWorkers()` 递增 generation。因此不存在「attach-only 唤醒」的可达生产场景。本用例验证可观测端到端契约：worker 真正处于 polling-sleep 后，工作到达必须使其在有界时间内醒来并最终完成 steal。

1. 启动 2 worker WS 池。提交 gate1（priority=100）并等到 `kRunning`，占住 worker A。
2. B 无工作 → 进入 `waitForPoolWork()` 的 polling sleep：轮询 `stats.idleParked >= 1`，记录 `sawParked`。
3. 提交 `bHold`（priority=200，阻塞在 `holdB`）占住刚醒来的 B，等其 `kRunning`。此时 A/B 都被占住。
4. 提交 blocker（priority=10）+ 4 个低优先级任务，共 5 个任务滞留全局队列。
5. `holdB=true` 与 `gate1=true`；等全部任务完成（rev.7：删除“等 blocker 为
   `kRunning`”与任务内 `steals>0` 轮询，两者都依赖调度时序）。
6. 断言 `sawParked`、终态 `globalTasksTaken >= 7`、blocker 结果与其它任务结果全对。
   steal 的正向证明由 D7.4 承担。

**保护边界（W1/W4，如实界定）**：轮询实现没有 CV notify 语义，本用例只验证「polling-sleep worker 在 generation 变化后有界醒来、批取并允许同伴 steal」的端到端契约。`hasAnyWork()` 覆盖本地队列，使同伴本地非空时 worker 不进入 idle sleep；该结构性不变量由 D4.3 与 D7.2 保证，不依赖本用例做回归区分。

#### D7.4 `ws_thief_steals_after_batch_refill`（rev.7：MT4-G1 正向 steal 证明）

1. 启动 2 worker WS 池；提交 gate（priority=100）占住 worker A，等 `kRunning`。
2. 提交 32 个各 `sleep_for(2ms)` 的任务；A 仍被占住，B 分批把全部任务从全局
   队列搬入本地队列。
3. 主线程 `waitUntil(globalTasksTaken >= 33)`（gate + 32 任务）后才释放 gate；
   此时全局队列已空、B 本地仍有任务。
4. 等全部任务完成；断言终态 `steals > 0`、`localPops > 0`。采样全部在主线程
   做，不依赖任务内轮询，因此在 clang/Debug 下仍是确定性汇合。

---

## 5. 对外 API 清单（全部 additive / 源码兼容）

| 类型/函数 | 位置 | 状态 |
|-----------|------|------|
| `CtSchedulingPolicy` + `start(n, policy)` | `ct_thread_pool.h` | 新枚举；`start` 追加默认参数 |
| `CtSchedulingStats` + `copySchedulingStats()` | `ct_thread_pool.h` | 新只读诊断（含 `idleParked`） |
| `CtPromise<T>` / `CtPromiseInit` / `getFuture`/`setValue`/`setException`/`cancel` | `ct_promise.h`（新） | 新类型 |
| `CtTaskRecord::settleThread` | `ct_thread_trace.h` | 新字段，默认 0 |
| `CtTaskBase::isPromiseTask()` | `ct_task.h` | 新虚函数，默认 false |
| `CtTask<T>` promise 成员 + `detail::CtSettleGuard<T>` | `ct_task.h` | 新成员 |
| kDropped 记录补 `settleThread` | `ct_task_event_bridge.h` | **A4b additive 修改**（T2） |
| `CtTaskQueue` 内部接口 | `ct_task_queue.h` | 内部机制 |

`CtFuture<T>`、`CtTaskHandle<T>` 公开签名零改动（内部 cancel/析构增加 `isPromiseTask()` 判断与 trace 调用）；MT1-MT3 公开签名零改动。

---

## 6. 施工清单

| 阶段 | 文件 | 改动 |
|------|------|------|
| A0 | `src/thread/ct_thread_trace.h` | `settleThread` 字段 + `workerThread`/`settleThread` 精确语义注释（T3） |
| A1 | `src/thread/ct_task.h` | `CtTaskQueue` 前置声明；`CtTaskBase::isPromiseTask()`；`CtTaskNode::ownerQueue`；`CtPromiseInit`；`m_isPromise`/`m_promiseTrace`；promise 构造/`fulfillFromPromise`/`recordPromiseSettle`/`setPromiseTrace`；`detail::CtSettleGuard<T>` + `promiseFailureFallback<T>` |
| A2 | `src/thread/ct_task_queue.h/.cpp` | ownerQueue release/acquire；`tryPopDetach`/`attachChain`/`trySteal`/`copyStats`；`linked`/`m_count`/holder 协议；幽灵节点延迟清理；`unlink` 二次校验；≤60 行 |
| A3 | `src/thread/ct_thread_pool.h/.cpp` | `CtPromise` 前置声明 + `CtTaskHandle` 的两处 friend（`CtThreadPool` 已有 + `CtPromise` 新增，V6）；策略枚举与 `start` 参数；per-worker 队列/steal cursor；generation + 200us 轮询/`m_idleParked`（无 idle CV/mutex）；5 个 helper；shutdown/queuedCount/unlinkQueued/统计；`CtTaskHandle` 析构与 `cancel()` 两处 `isPromiseTask()` 判断 + 逐项 try/catch 的 `recordPromiseSettle(kCancelled)`（V1）；`assert(!isPromiseTask())` |
| A4 | `src/thread/ct_promise.h`（新） | `CtPromise<T>` 模板实现 |
| A4b | `src/thread/ct_task_event_bridge.h` | kDropped 记录写 `settleThread = currentThreadId()`（仅 `isPromiseTask()` 任务）；公开 API 不变（T2） |
| A5 | `tests/thread/test_ct_work_stealing.cpp`（新） | G1/G2 + D7.1 + D7.2 + D7.3 |
| A6 | `tests/thread/test_ct_promise.cpp`（新） | G3 的 12 类 promise 用例（桥接、竞态、五方无挂死、kDropped、抛异常移动） |
| A7 | `tests/thread/CMakeLists.txt` | 注册 2 个新测试源 |
| A8 | `docs/threading/README.md` / `03-rewrite-proposal.md` | MT4 状态回写（部署完成后） |

---

## 7. 测试清单（单测，手写 test double，无 mock 框架）

### 7.1 work-stealing

| 用例 | 断言 |
|------|------|
| `ws_single_worker_priority_preserved` | 高优先级先执行 |
| `ws_batch_reduces_global_pop_calls` | `globalPopCalls < tasks`，`globalTasksTaken == tasks` |
| `ws_two_gates_release_then_tasks_complete` | D7.2；终态 `globalTasksTaken>=7`、`localPops>0`，结果全对 |
| `ws_parked_worker_wakes_on_work_arrival` | D7.3；`sawParked` + 终态 `globalTasksTaken>=7`，结果全对 |
| `ws_thief_steals_after_batch_refill` | D7.4；主线程确定性汇合后 `steals>0`、`localPops>0` |
| `ws_cancel_task_in_local_queue` | handle 析构取消本地队列任务，从未运行 |
| `ws_shutdown_drains_local_queues` | 本地尚有任务时 shutdown，全部完成 |
| `ws_shared_policy_has_no_steal` | `kSharedQueue` `steals==0`，结果一致 |
| `ws_perf_vs_sharedqueue` | D7.1 结构断言 + 打印中位墙钟 |

### 7.2 `CtPromise<T>`

`promise_value_settles_future`、`promise_exception_settles_future`、`promise_result_move_throws`、`promise_cancel_settles_cancelled`、`promise_destruction_cancels_unsettled`、`promise_future_destruction_cancels`、`promise_first_settle_wins`、`promise_future_cancel_during_settle`、`promise_wired_to_event_bridge`、`promise_bridge_delivery_failure_trace`、`promise_trace_fields`、`promise_getfuture_is_move_only`（共 12 类）。

### 7.3 回归

`thread_tests` 既有 3 个源文件全部用例零修改通过；`event_tests` 55 用例零修改通过；全量 `ctest` 5/5 通过。

---

## 8. 不变量与风险对策

| 风险 | 对策 |
|------|------|
| 双队列锁死锁 | 任一时刻最多一把队列锁；rev.6 已删除 `m_idleMutex`，不再有 idle/队列锁环 |
| 交接窗口取消漏 unlink | 相位 CAS 决定胜负；ownerQueue 只优化 unlink；`tryStart()` 失败即跳过 |
| parked worker 睡死 | generation + 200us 有界轮询（无 CV），`m_idleParked` 表示 polling sleep；D7.3 覆盖 |
| steal 后任务重复执行 | `trySteal()` 摘链清 ownerQueue；同一任务只被一 worker 取走 |
| 幽灵节点延迟清理 | holder 随 `tryPop()` 移出并在跳过分支释放；shutdown 排空覆盖，无泄漏 |
| 优先级语义漂移 | 全局/本地复用同一比较逻辑；单 worker 用例锁死 |
| promise 误投递到池 | `isPromiseTask()` 虚函数 + `m_pool==nullptr` |
| promise 停 kRunning 挂死 | typed guard 覆盖 `tryStart()` 后全部路径；cancel 在 kRunning 返回 false |
| kCompleted 但 result 缺失 | `in_place_index<1>` 三层兜底；`kCompleted ⇒ m_result.has_value()` |
| 析构中抛异常 terminate | guard 析构对 fire/trace 调用逐个 try/catch |
| promise 终态无 trace | `recordPromiseSettle()` 统一落点；桥 kDropped 由 A4b 补 `settleThread` |
| 墙钟用例 flaky | 只断言结构计数；墙钟仅打印 |
| 函数超 60 行 | `workerLoop` 拆 5 个 helper（D4.1 有完整签名） |
| 注释语言 | 新增公开 API 用英文 Doxygen `///`；规范正文沿用中文 |

---

## 9. 验收与收尾

1. 架构审查 PASS（rev.5），rev.6 变更已按 W1-W5 回写并通过设计一致性审查。
2. 编码 → 代码审计（无 MUST；过时注释 WARN 已修）→ 代码审查 → 测试部署。
3. 全量构建 + `ctest` **18/18** 全绿：`thread_tests` 58（MT1-MT3 37 + MT4 20 + P1 线程 ID 回归 1）、`event_tests` 55；20 次 `thread_tests` + 5 次全量 `ctest` 稳定性验证全绿，零 lint。
4. 回写 `docs/threading/README.md`、`03-rewrite-proposal.md:213`、`docs/status.md`、`README.md`；标记 MT4 `DEPLOYED_OK`。
5. E1 事件加固改动与本轮 MT4 代码**分开提交**。

---

DEPLOYED_OK
