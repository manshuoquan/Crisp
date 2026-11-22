# CRISP 事件系统加固架构规范：E1 flat-map 分发表

> 版本：**rev.1**（rev.0 架构审查 REJECT 共 9 项 blocking，本版逐条闭合；
> 范围收敛为 **E1 only**）。
> 基线：`04-event-system-redesign.md` Rev13（M1-M4 已落地，49 用例全绿）。
> 状态：**E1 `DEPLOYED_OK`**（rev.1 架构审查 PASS → 代码审计 PASS → 代码审查
> CONDITIONAL→闭合 → 全量 ctest 5/5 全绿；event_tests 55 用例 = 49 原有零修改
> + 5 flat-map + 1 G3 COW 用例）。E2 降级为未来方向（§6）。

---

## 0. rev.0 → rev.1 变更摘要（B1-B9 闭合）

| ID | rev.0 问题 | rev.1 裁决 |
|----|-----------|-----------|
| B1/B2 | E2 opaque 类型校验与跨 DLL key 自相矛盾、误用 fnv1a | **E2 整体降级为"未来方向"**，本轮不实现（见 §6） |
| B3 | sendOpaque 错误表达冲突 | 随 E2 降级移除 |
| B4 | opaque handler 接口缺失 | 随 E2 降级移除 |
| B5 | CtOpaqueEvent 声明不可实现 | 随 E2 降级移除 |
| B6 | opaque trace 无落点 | 随 E2 降级移除 |
| B7 | E1 遗漏 .cpp 4 处全表遍历 + iterator/`operator[]` 语义未定义 | §2.3 补齐施工清单与完整接口（含 iterator） |
| B8 | O4 引用不存在的跨 DLL 需求 | §6 更正事实：05-qt-bridge 只涉跨线程投递，无跨 DLL |
| B9 | 开放问题未拍板 | §3 把全部决策改为"已裁决"，删除未拍板判据 |

> 范围收敛决定（对应 B8）：04 §14 #5 明列对象池"剖析驱动，暂不承诺"；E2
> 与之同档且经审查发现需求论证不实、设计未闭合。本轮只做 **E1**（有明确
> 的微架构收益、对外零改动、49 用例回归保护）。E2 保留为未来方向（§6），
> 待真实跨模块需求 + 正式修订 04 §6.1（fnv1a 铁律）后另立规范。

---

## 1. 目标与非目标

### 1.1 目标

| 编号 | 目标 | 验收判据 |
|------|------|----------|
| E1-G1 | `CtDispatchTables` 的 3 张 `unordered_map<uint64_t, vector<Entry>>` 换为自研排序平表 `CtFlatTable` | 对外 API 零改动；49 个 event 用例**零修改**全绿 |
| E1-G2 | 读路径查找改为二分查找、缓存局部性改善（**假设**，见 §3 D8） | 查找无 `operator new`；分配计数器断言 send 框架侧零分配 |
| E1-G3 | COW 快照语义不变 | 分发中注册/注销，本次分发视图不变（04 §6.5 契约 #1-#4）；用例 `m1_cow_mutation_during_dispatch_keeps_current_view` |

### 1.2 非目标

- 不改 M1-M4 对外 API（`send/broadcast/post/addHandler/...` 签名零改动）。
- 不引入第三方 flat-map 库；`CtFlatTable` 为 `detail` 内部最小实现。
- 不实现对象池 / 反向索引 / 平台等待 / rebind / **CtOpaqueEvent**（见 §6）。
- 不新增 trace 相位或字段（本轮纯内部数据结构替换，可观测性完全不变）。

---

## 2. E1：flat-map 分发表

### 2.1 现状与可行性核查（审查 WARN 的证据固化）

`src/event/ct_dispatcher.h:72-74` 当前是 3 张 `unordered_map<uint64_t, vector<Entry>>`：
- key = `CtTypeKey<T>::value()`（地址派生，进程内稳定，04 §6.1）。
- 写路径（`.inl:69/104/136`）：`CtDispatcherBase::addXxx` 用
  `make_shared<CtDispatchTables>(*snapshot())`（`.inl:62`）得到**非 const 私有副本**，
  再 `tables->handlers[key].push_back()` → `publish()` COW 发布。写路径允许分配
  （注册非热路径，`.h:39`）。
- 读路径（`.inl:383/389/411/441/469` 共 5 处）：仅用 `it->second` 与
  `it == end()`；替换为 `const V*` 后逐点语义等价。
- 全表遍历（`.cpp:37/47/57/89` 共 4 处，`unregisterHandler` ×3 +
  `unregisterReceiver` ×1）：`for (auto& kv : tables->xxx)` 实际只用 `kv.second`；
  `CtFlatTable` 的迭代器 value_type = `pair<uint64_t,V>`，向下兼容该用法（见 §2.2）。
- 测试耦合核查：`tests/event/` 对 `CtDispatchTables`/`detail` 字段直接访问
  **0 命中**；49 个 `TEST_CASE`。字段类型改变不触碰任何测试源码。
- 并发核查：`snapshot()/publish()` 用 `atomic_load/store(shared_ptr<const ...>)`，
  整表替换；`CtFlatTable` 是值成员，随快照原子切换，无并发可见性问题。

结论：替换影响面封闭在 `ct_dispatcher.h/.inl/.cpp` + 新增 `ct_flat_table.h`，
对外 API 与测试源码零改动。

### 2.2 `CtFlatTable<V>` 完整接口（detail 内部类型）

```cpp
namespace crisp::event::detail {

/// Sorted flat map: a key-ordered vector of (key, value) slots. Optimized for
/// small key sets (event types <= 32) and read-heavy dispatch. Values are
/// deep-copied with the table (COW snapshots). NOT a public API.
template <typename V>
class CtFlatTable {
public:
    using Slot = std::pair<uint64_t, V>;             // first=key, second=value
    using iterator = typename std::vector<Slot>::iterator;
    using const_iterator = typename std::vector<Slot>::const_iterator;

    /// Read path: binary search by key; nullptr when absent. No allocation.
    const V* find(uint64_t key) const noexcept;

    /// Write path (non-const COW copy ONLY): return the value for `key`,
    /// inserting a default-constructed value in sorted position if absent.
    /// Repeating an existing key returns its EXISTING value (never duplicates).
    V& operator[](uint64_t key);

    std::size_t size() const noexcept { return m_slots.size(); }
    iterator begin() noexcept;        iterator end() noexcept;
    const_iterator begin() const noexcept; const_iterator end() const noexcept;

private:
    std::vector<Slot> m_slots;  // sorted ascending by key, no duplicates
};

} // namespace crisp::event::detail
```

迭代器 value_type = `Slot = pair<uint64_t, V>`，因此 `.cpp` 的 `kv.second`
用法向下兼容、逐字不变（实际代码只用 `kv.second`）。`operator[]` 命中既有 key 返回既有 `V&`（append 到既有 vector），
保证重复注册不丢条目。

### 2.3 施工清单（B7 闭合：4 处 `.cpp` + 5 处 `.inl` 读 + 3 处写）

| 阶段 | 文件 | 改动 |
|------|------|------|
| E1a | 新增 `src/event/ct_flat_table.h` | 实现 `CtFlatTable`（header-only 模板，含 find/[]/迭代器）；需自包含 `<utility>/<vector>/<cstddef>/<cstdint>/<algorithm>` |
| E1b | `ct_dispatcher.h:18` | `<unordered_map>` 换 `<algorithm>` + include `ct_flat_table.h` |
| E1c | `ct_dispatcher.h:72-74` | 3 字段类型 `unordered_map<...>` → `CtFlatTable<vector<...>>` |
| E1d | `ct_dispatcher.inl:69/104/136` | 写路径 `tables->xxx[key].push_back` **不变**（`operator[]` 提供等价语义） |
| E1e | `ct_dispatcher.inl:383/389/411/441/469` | `find` 返回 `const V*`；`it == end()` → `it == nullptr`；`it->second` → `*it` |
| E1f | `ct_dispatcher.cpp:37/47/57/89` | 全表遍历 `kv.second` **不变**（pair 迭代器向下兼容） |
| E1g | 新增 `tests/event/test_flat_table.cpp` | T1/T2 单测；CMake 注册 |

每步可独立编译 + 测试；`ct_dispatcher.inl:62` 的非 const 私有副本是 `operator[]`
合法调用的前提，已在 §2.1 确认。

---

## 3. 设计决策（全部已裁决，B9 闭合）

| ID | 决策 | 理由 |
|----|------|------|
| D1 | 排序 vector + 二分查找，不用哈希 | key 是地址（高质量分散），但平表缓存局部性更佳；key 有序使插入点由 lower_bound 确定 |
| D2 | `V = std::vector<Entry>`，COW 拷贝深拷贝 | 与 unordered_map 拷贝语义一致；`vector<Entry>` 含 `weak_ptr`/`std::function` 可拷贝 |
| D3 | `find` const / `operator[]` 仅写路径 | 职责分离；写路径持 `m_writeMutex` 且在私有副本上操作 |
| D4 | `find` 返回 `const V*` | COW 保证快照生命周期内指针有效；等价既有迭代器语义 |
| D5 | `CtFlatTable` 仅出现在 `detail` 命名空间 | 字段类型虽在公开头 `ct_dispatcher.h` 可见，但不构成公开 API（内部实现细节） |
| D6 | `operator[]` 命中既有 key 返回既有 `V&` | 与 `unordered_map::[]` 语义一致，保证重复注册不丢条目 |
| D7 | 不缓存迭代器跨 COW 发布 | 快照替换后旧指针失效；调用方每次从新 snapshot 取（与现状一致） |
| D8 | 性能主张标注为**假设** | 无 benchmark 数据；收益来自缓存局部性假设，n≤32 时 O(log n) 比较 + O(n) 搬移可接受；T4 只验证"零分配"这一硬指标，不验证"更快" |

---

## 4. 测试计划（手写 test double，禁止 mock 框架）

| 用例 | 判据 | 目标 |
|------|------|------|
| T1 flat-map 查找正确性 | 插入 N 个 key，逐个 find 返回正确值；未找到 nullptr | G1 |
| T2 有序 + COW 拷贝 + 重复 key | 乱序插入后有序；拷贝后改副本不影响原表；同 key 重复 `[]` 返回同一 V | G1/G3 |
| T3 49 用例零修改回归 | `ctest` event 目标全绿，测试源码零改动 | G1/G3 |
| T4 热路径零分配 | 分配计数器：一次 send 框架侧零 `operator new`（find 不分配） | G2 |

T4 沿用现有 04 §13.1 #12 的分配计数设施（若项目已有 `tests/event/` 计数器，
复用；否则用 harness 的分配钩子），不改被测 API。

---

## 5. 质量门禁

按 AGENTS.md：编码 → 审计子agent（CONDITIONAL 必须修复）→ 审查子agent
（核对本文档一致性）→ 测试 → 回写状态至 DEPLOYED_OK。函数体 ≤60 行、
公开 API 英文 Doxygen（`CtFlatTable` 是 detail 内部，仍需清晰注释）、
无裸 new/delete、无 C 风格 cast、UTF-8 无 BOM、C++17。

---

## 6. 未来方向（本轮不实现，B8 事实更正）

### 6.1 CtOpaqueEvent（降级）

rev.0 曾声称"跨 DLL 需求已在 05-qt-bridge 中真实存在"。架构审查核实：
`docs/event-system/05-qt-bridge.md` 全文对 `DLL`/`插件`/`动态类型`/`opaque`
**0 命中**，其实际范围是"跨线程投递进主线程"（05:428/500/697），与跨 DLL
类型键无关。04 §14 #5 把跨 DLL 键稳定性与对象池同档（"剖析驱动；不承诺排期"）。
故 E2 **无真实需求支撑**，且 rev.0 设计存在 B1-B6 架构级矛盾（地址 key vs
跨 DLL 稳定 key、误用 04 明令禁止的 fnv1a、错误/trace 契约缺失）。

启动前置条件（全部满足才另立规范）：
1. 出现可核查的跨模块事件需求（具体模块/接口/调用点）。
2. 正式修订 04 §6.1 契约 #3（fnv1a 铁律）或设计独立的 opaque 键空间。
3. 闭合 opaque 的载荷所有权、payloadAs 类型校验、错误表达、trace 字段。

### 6.2 其它 04 §14 加固项

对象池（#5 剖析驱动）、反向索引（#6 不做）、平台等待（#8 与跨平台耦合）、
`rebindToCurrentThread`（#4 语义保留但未实现）——均维持 04 原裁决，本轮不动。

---

## 7. 关联文档

- 基线：`04-event-system-redesign.md`（§6.5 COW 表、§11.1 热路径、§13.1 #12 分配计数）
- 实现：`src/event/ct_dispatcher.h/.inl/.cpp`、`src/event/ct_type_key.h`
- 测试：`tests/event/`（含跨 TU `tu_a.cpp/tu_b.cpp`）
