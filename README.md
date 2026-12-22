# MoveRelay 搬搭子 · 校园搬运互助与推车调度平台

在 Qt Creator 打开 [MoveRelay.pro](MoveRelay.pro)，选择 Qt 5.14.2 MSVC 2017 x64 和 Release，按 Ctrl+R。直接进入登录注册页，等待校园服务连接成功。首次安装先按 [部署说明](DEPLOY.md) 初始化本地 Docker 环境。

登录后可在用车时刻表选择车辆和时段，确认路线、时长和助搬人数后提交。账户和订单保存在 PostgreSQL，退出后保留。

![路线与预约](preview.png)

## 源码导航

从 [桌面入口](src/desktop/main.cpp) 开始。调界面看 [校园窗口](include/desktop/desk.h)，改助手看 [对话与工具调用](include/assistant/companion.h)，改预约规则先看 [调度逻辑](src/domain/dispatch.cpp)。部分 Qt 控件和算法直接在头文件里实现。

跟踪一次校园预约，可顺着 `desk.h → HttpServer.cpp → BookingExecutor.cpp → PgBookingRepository.cpp → PgConnection.cpp` 阅读。

Qt Creator 按文件类型分组。展开 Headers 查找 include，展开 Sources 查找桌面实现与调度算法。校园服务实现及测试由 CMake 编译，在 qmake 工程中归入 Other files。要看和磁盘一致的层级，可将左侧「项目」切换为「文件系统」并定位到工程目录。

<details>
<summary>展开 58 个工程文件与逐行说明</summary>

```text
MoveRelay/
├── MoveRelay.pro                            // qmake 工程定义，指定 Qt 模块、源码和编译选项
├── CMakeLists.txt                           // 定义完整服务端、客户端和测试构建目标
├── local_service.py                         // 启动并监控本机 C++ 服务
├── openapi.json                             // 描述 HTTP 接口、请求参数和返回格式
├── README.md                                // 项目介绍与快速使用方法
├── DEPLOY.md                                // 环境部署、编译、运行及验证说明
├── src/
│   ├── desktop/
│   │   └── main.cpp                         // 程序入口、登录窗口与服务启动
│   ├── demo/
│   │   └── server.cpp                       // 仅供历史协议测试，默认不构建
│   ├── domain/
│   │   └── dispatch.cpp                     // 分配车辆，校验冲突，处理候补和助搬状态
│   ├── transport/
│   │   ├── relayd_pg.cpp                 // 正式服务主入口，启动监听器与执行线程
│   │   ├── HttpServer.cpp                   // 解析 REST 请求，分发业务并返回 JSON
│   │   └── WsServer.cpp                     // 管理在线连接并推送状态变更
│   ├── application/
│   │   ├── BookingExecutor.cpp              // 调度后台线程，执行订单请求并返回结果
│   │   └── InventoryCache.cpp               // 读写 Redis 缓存，控制并发回源和缓存失效
│   ├── repository/
│   │   └── PgBookingRepository.cpp       // 用事务处理账号、订单、库存、候补及互助
│   └── infrastructure/
│       ├── PgConnection.cpp              // 连接数据库，绑定参数并执行 SQL
│       ├── RedisClient.cpp                  // 封装 hiredis 连接、命令执行及异常处理
│       └── PasswordHasher.cpp               // 使用 Argon2id 存储与校验密码
├── include/
│   ├── desktop/
│   │   ├── desk.h                           // 校园服务界面，管理账号、订单、通知和网络请求
│   │   ├── campus.h                         // 绘制校园地图，计算站点之间的可选路线
│   │   ├── theme.h                          // 统一界面配色、控件样式及选中状态
│   │   └── ux.h                             // 处理键盘焦点、操作提示与过渡动画
│   ├── assistant/
│   │   ├── booking.h                        // 多轮预约草稿、时间与路线复核
│   │   ├── companion.h                      // 桃桃聊天窗口、模型配置、记忆及工具调用
│   │   ├── stream.h                         // SSE 增量解析与模型只读命令白名单
│   │   └── availability.h                   // 解析日期与时长，筛选连续空闲的推车
│   ├── domain/
│   │   ├── dispatch.h                       // 定义订单数据、时间格、站点及调度接口
│   │   └── planner.h                        // 计算车辆匹配方案，比较调度结果
│   ├── transport/
│   │   ├── HttpServer.h                     // 声明 HTTP 服务和请求处理接口
│   │   └── WsServer.h                       // 声明 WebSocket 连接与推送接口
│   ├── application/
│   │   ├── BookingExecutor.h                // 声明业务任务及异步执行接口
│   │   └── InventoryCache.h                 // 声明库存读取与失效接口
│   ├── repository/
│   │   └── BookingRepository.h              // 定义业务存储接口、请求对象与结果
│   └── infrastructure/
│       ├── PgConnection.h                // 声明 PostgreSQL 连接、参数及查询结果类型
│       ├── RedisClient.h                    // 声明 Redis 连接配置与命令接口
│       └── PasswordHasher.h                 // 声明密码散列与校验接口
├── db/
│   └── postgres/
│       ├── 001_init.sql                     // 创建业务表、索引和数据约束
│       ├── 002_seed.sql                     // 初始化角色、站点与示例车辆
│       └── healthcheck.sql                  // 检查数据库结构和运行状态
├── TRAE_Agent_BG/
│   ├── compose.yaml                         // 编排 PostgreSQL、Redis 和检索服务
│   ├── Dockerfile                           // 构建含中文模型与推理依赖的检索镜像
│   ├── start.cmd                            // 一键启动 Docker 环境，供首次部署使用
│   ├── business.py                          // 创建业务库和应用角色，执行 SQL
│   ├── pgclient.py                          // 准备 Windows 的 libpq 运行库
│   ├── setup.py                             // 生成本地配置，校验模型并等待服务就绪
│   ├── search.py                            // 提供检索和健康检查接口，加载基础规则
│   ├── semantic.py                          // BGE 语义编码、向量召回、重排与缓存
│   └── guide.md                             // 可扩展的校园业务知识条目
├── tests/
│   ├── unit/
│   │   └── dispatch_tests.cpp               // 验证调度、候补、撤销助搬和交接逻辑
│   ├── smoke/
│   │   ├── pg_smoke.cpp                  // 验证 PostgreSQL 连接与基本读写
│   │   ├── pg_booking_smoke.cpp          // 验证真实数据库中的预约业务
│   │   ├── password_smoke.cpp               // 验证密码散列与校验流程
│   │   └── redis_smoke.cpp                  // 验证 Redis 连接与基本命令
│   └── integration/
│       ├── integration.py                   // 验证演示服务并发预约、候补与重启
│       ├── integration_http.py              // 验证 HTTP 接口和 WebSocket 推送
│       └── integration_pg.py             // 验证 PostgreSQL 业务服务与并发请求
└── scripts/
    └── verification/
        ├── probe.py                         // 建立隔离测试库并顺序运行验证脚本
        ├── check.py                         // 扩展接口、权限与客户端回归检查
        ├── dual.py                          // 双实例竞争同一批库存的并发验证
        └── fault.py                         // 验证 Redis 异常情况下的服务行为
```

</details>

## PostgreSQL 与 Redis

在固定目录中运行 TRAE_Agent_BG/start.cmd。需要 Docker Desktop、Python 3、curl 和网络。安装程序准备本机 .env、BGE 模型、容器依赖和 PostgreSQL 业务表。源码版通过固定版本的 psycopg-binary 包提取 Windows x64 的 libpq 和依赖。

在 Docker Desktop 展开 trae_agent_bg，共有三个服务。

- knowledge-db 使用 PostgreSQL 16 和 pgvector，同时托管业务库 moverelay_dev 和知识库 relay，映射 127.0.0.1:18766。两库共用 knowledge 卷，备份请分别执行 pg_dump。
- redis 提供库存与检索缓存，映射 127.0.0.1:18765。库存键以 mr:pg:v1: 开头。最终分配在业务库事务内执行。
- search-api 负责语义检索。访问 http://127.0.0.1:18763/health 验证状态。

请保管 TRAE_Agent_BG/.env，勿从不同目录重复初始化同一数据卷。日常在 TRAE_Agent_BG 目录执行 docker compose stop 停服，保留数据卷。

## 从一个用车请求读懂系统

在桃桃中输入「明天下午规划用车一小时，平板推车」。桌面端把自然语言解析为日期、半小时格数和车型，异步请求库存与个人日程，等两者都返回后再筛选同一辆车连续空闲且不与本人预约或助搬冲突的区间。最多展示三个可选起点，候选之间可以重叠。此步骤不锁车，点击提交时以 PostgreSQL 事务结果为准。

| 要验证的问题 | 代码入口 | 取舍与边界 |
|---|---|---|
| 两台服务同时收到同一时段的预约怎么办 | src/repository/PgBookingRepository.cpp、db/postgres | 库存真值在 PostgreSQL。Redis 提供查询加速，不能单独保证不超卖。用 dual.py 同时读两个实例的最终快照。 |
| 服务提交后响应丢失怎么办 | include/desktop/desk.h 的 api、仓储 book | 创建预约在无有效响应时最多重试一次，复用同一请求号和幂等键。不同载荷复用键返回冲突。若仍未知，先核对订单，不承诺跨重启自动恢复。 |
| 如何发现阻塞 | src/transport/HttpServer.cpp、src/infrastructure/PgConnection.cpp | 本地 HTTP 端口 GET /health/live 返回进程级连接、完成、拒绝、错误、慢响应和超时计数。慢响应从首次收到字节到准备回包达到 1 秒计数。存活不代表数据库可用。单条 SQL 最长 7 秒，锁等待 5 秒，多条语句总耗时仍可能超过客户端等待时间。 |
| 为什么知识查询与查车分开 | include/assistant/availability.h、TRAE_Agent_BG/semantic.py | 库存走业务 API。校园指南用 BGE 向量和中文二元词 BM25 各召回最多 8 条，再按语义、关键词覆盖与标题命中选出最多 3 条。小语料常驻内存，不额外部署搜索集群。 |
| 为什么不让模型直接改订单 | include/assistant/stream.h、companion.h | 只接受完整响应中的单个只读工具请求。模型提出写操作时拒绝执行。用户直接输入操作后还要复核，权限由服务端验证。 |
| 如何控制上下文和成本 | Companion::post、ask、cancelPending | 一次问题至多一次云模型请求。SSE 预览不落库，完整回复才保存。若供应商返回用量则显示 token 数。停止等待不能撤销供应商已产生的费用。搜索历史只查本机，不向量化私人对话。 |

当前仅支持有限中文时间表达和单校区数据。个人日程来自业务快照，查询与写入之间可能发生变化。多步查车采用有界并行查询和确定性过滤，未部署外部工具服务、多智能体或自主循环。

## 验证

在 Release 构建完成后，从仓库根目录运行。集成测试使用独立的临时容器，结束后清理。

~~~powershell
ctest --test-dir build -C Release --output-on-failure
python scripts/verification/retrieval.py  # 需要本机检索容器及 Redis
$env:MR_LAYOUT_CHECK="1"
python scripts/verification/probe.py
python scripts/verification/probe.py test_pg_connection test_pg_booking scripts/verification/dual.py scripts/verification/fault.py
~~~

服务端支持 REST、WebSocket 和 NDJSON。桌面端启动时自动选择本地端口，外部服务地址通过 MOVERELAY_API 和 MOVERELAY_EVENTS 配置。详见 [部署与回归验证](DEPLOY.md)。
