# MoveRelay 搬搭子 · 校园搬运互助与调度平台

MoveRelay 是一款面向校园搬运的 Windows 桌面应用。预约人可以在地图上选择路线、查看车辆库存并招募帮手。助搬人加入同一张订单，双方通过留言和实时通知协调集合、取车与还车。

**C++17 · Qt Widgets · REST / WebSocket · PostgreSQL 16 · Redis · pgvector**

[部署与构建](DEPLOY.md) · [接口定义](openapi.json) · [预约事务](src/repository/PgBookingRepository.cpp) · [集成测试](tests/integration)

![路线与预约，显示校区路网、搬运距离和预计取车点](preview.png)

## 从选车到还车

| 我的预约 | 互助广场 |
| --- | --- |
| ![本人预约和参与助搬按颜色区分](docs/screenshots/orders.png) | ![选择求助订单并加入助搬](docs/screenshots/help.png) |
| **通知中心** | **车辆与统计** |
| ![未读数和订单时段](docs/screenshots/notifications.png) | ![按车辆查看使用时长](docs/screenshots/stats.png) |
| **报修与申诉** | **用车时刻表** |
| ![工单提交人、时间及处理进度](docs/screenshots/tickets.png) | ![按车型、车号和半小时时段查库存](docs/screenshots/schedule.png) |

截图来自 Qt 客户端的隔离测试环境，使用测试账号和示例车队。

- **预约与调度**　支持指定车辆、自动分配、改期、候补和限时确认。改期时在事务中校验新时段，避免失败后丢失原预约。
- **多人协作**　按日期筛选订单，区分预约人和助搬人。成员可留言，通知详情展示只读记录。取还码在有效期内可重复查看和复制。
- **智能助手**　桃桃结合百炼模型、车辆库存、个人日程与指南检索生成预约草稿。例如输入“下午一点十分搬书”，优先预选 13:00 开始的时段，用户核对后再提交。
- **数据可靠性**　PostgreSQL 负责库存事务和幂等，Redis 加速查询。通过 [本地检查](Check-Local.cmd) 和 [备份工具](Backup-Local.cmd) 维护运行环境。

## 快速开始

在 Qt Creator 打开 [MoveRelay.pro](MoveRelay.pro)，选择 Qt 5.14.2 MSVC 2017 x64 和 Release，按 Ctrl+R。直接进入登录注册页，等待校园服务连接成功。首次安装先按 [部署说明](DEPLOY.md) 初始化本地 Docker 环境。

在「路线与预约」选择起终点、车型、车号和助搬人数后提交。「用车时刻表」可按车型、车号查看 08:00–22:00 的库存。加入助搬须填写 11 位手机号，预约人及助搬人本人可在该单预约及搬运期间查看。账户和订单保存在 PostgreSQL，退出后保留。

浑南校区示意路网参考[新生指南平面图](https://www.sohu.com/a/417830042_656664)，按图中道路和路口计算路径。图标与道路的点线表示接入位置，长度按示意比例估算。未核实道路变更、通行权限或实时路况，不能用作机动车导航。

[校区初始化脚本](db/postgres/hunnan.sql)补充站点与示例车队。车号全局唯一，轻便推车 1、4、5 号，平板推车 2、6、7 号，围栏推车 3、8、9 号，电动三轮车 10–13 号，面包车 14–20 号，折叠推车 21–24 号，爬楼推车 25–28 号，电动平板车 29–32 号，小型货车 33–36 号，厢式货车 37–40 号。自动选车只分配人力车辆。指定车型或车号时，库存冲突会提示重新选择。上线前应核实车辆、驾驶资格及校内许可。

## 源码导航

从 [桌面入口](src/desktop/main.cpp) 开始。调界面看 [校园窗口](include/desktop/desk.h)，改助手看 [对话与工具调用](include/assistant/companion.h)，改预约规则先看 [调度逻辑](src/domain/dispatch.cpp)。部分 Qt 控件和算法直接在头文件里实现。

跟踪一次校园预约，可顺着 `desk.h → HttpServer.cpp → BookingExecutor.cpp → PgBookingRepository.cpp → PgConnection.cpp` 阅读。

Qt Creator 按文件类型分组。展开 Headers 查找 include，展开 Sources 查找桌面实现与调度算法。校园服务实现及测试由 CMake 编译，在 qmake 工程中归入 Other files。要看和磁盘一致的层级，可将左侧「项目」切换为「文件系统」并定位到工程目录。

## PostgreSQL 与 Redis

在固定目录中运行 TRAE_Agent_BG/start.cmd。需要 Docker Desktop、Python 3、curl 和网络。安装程序准备本机 .env、BGE 模型、容器依赖和 PostgreSQL 业务表。源码版通过固定版本的 psycopg-binary 包提取 Windows x64 的 libpq 和依赖。

在 Docker Desktop 展开 trae_agent_bg，共有三个服务。

- knowledge-db 使用 PostgreSQL 16 和 pgvector，同时托管业务库 moverelay_dev 和知识库 relay，映射 127.0.0.1:18766。两库共用 knowledge 卷，备份请分别执行 pg_dump。
- redis 提供库存与检索缓存，映射 127.0.0.1:18765。库存键以 mr:pg:v1: 开头。最终分配在业务库事务内执行。
- search-api 负责语义检索。访问 http://127.0.0.1:18763/health 验证状态。

请保管 TRAE_Agent_BG/.env，勿从不同目录重复初始化同一数据卷。日常在 TRAE_Agent_BG 目录执行 docker compose stop 停服，保留数据卷。

## 从一个用车请求读懂系统

桃桃需要先配置百炼地域、环境变量名和模型 ID。每次发送都会调用模型，模型不可用时停止请求。输入「明天下午规划用车一小时，平板推车」可查询车辆。桌面端把自然语言解析为日期、半小时格数和车型，异步请求库存与个人日程，等两者都返回后再筛选同一辆车连续空闲且不与本人预约或助搬冲突的区间。最多展示三个可选起点，候选之间可以重叠。此步骤不锁车，点击提交时以 PostgreSQL 事务结果为准。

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
