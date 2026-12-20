# MoveRelay 搬搭子 · 校园搬运互助与推车调度平台

在 Qt Creator 打开 [MoveRelay.pro](MoveRelay.pro)，选择 Qt 5.14.2 MSVC 2017 x64 和 Release，按 Ctrl+R。直接进入登录注册页，等待校园服务连接成功。首次安装先按 [部署说明](DEPLOY.md) 初始化本地 Docker 环境。

登录后可在用车时刻表选择车辆和时段，确认路线、时长和助搬人数后提交。账户和订单保存在 MySQL，退出后保留。

![路线与预约](preview.png)

## 源码导航

从 [桌面入口](src/desktop/main.cpp) 开始。调界面看 [校园窗口](include/desktop/desk.h)，改助手看 [对话与工具调用](include/assistant/companion.h)，改预约规则先看 [调度逻辑](src/domain/dispatch.cpp)。部分 Qt 控件和算法直接在头文件里实现。

跟踪一次校园预约，可顺着 `desk.h → HttpServer.cpp → BookingExecutor.cpp → MySqlBookingRepository.cpp → MySqlConnection.cpp` 阅读。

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
│   │   ├── relayd_mysql.cpp                 // 正式服务主入口，启动监听器与执行线程
│   │   ├── HttpServer.cpp                   // 解析 REST 请求，分发业务并返回 JSON
│   │   └── WsServer.cpp                     // 管理在线连接并推送状态变更
│   ├── application/
│   │   ├── BookingExecutor.cpp              // 调度后台线程，执行订单请求并返回结果
│   │   └── InventoryCache.cpp               // 读写 Redis 缓存，控制并发回源和缓存失效
│   ├── repository/
│   │   └── MySqlBookingRepository.cpp       // 用事务处理账号、订单、库存、候补及互助
│   └── infrastructure/
│       ├── MySqlConnection.cpp              // 连接数据库，绑定参数并执行 SQL
│       ├── RedisClient.cpp                  // 封装 hiredis 连接、命令执行及异常处理
│       └── PasswordHasher.cpp               // 使用 Argon2id 存储与校验密码
├── include/
│   ├── desktop/
│   │   ├── desk.h                           // 校园服务界面，管理账号、订单、通知和网络请求
│   │   ├── campus.h                         // 绘制校园地图，计算站点之间的可选路线
│   │   ├── theme.h                          // 统一界面配色、控件样式及选中状态
│   │   └── ux.h                             // 处理键盘焦点、操作提示与过渡动画
│   ├── assistant/
│   │   ├── companion.h                      // 桃桃聊天窗口、模型配置、记忆及工具调用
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
│       ├── MySqlConnection.h                // 声明 MySQL 连接、参数及查询结果类型
│       ├── RedisClient.h                    // 声明 Redis 连接配置与命令接口
│       └── PasswordHasher.h                 // 声明密码散列与校验接口
├── db/
│   └── mysql/
│       ├── 001_init.sql                     // 创建业务表、索引和数据约束
│       ├── 002_seed.sql                     // 初始化角色、站点与示例车辆
│       ├── 003_waitlist_expiry.sql          // 升级候补确认与过期处理所需的表结构
│       ├── healthcheck.sql                  // 检查数据库结构和运行状态
│       └── rollback.sql                     // 删除整个开发库，仅供明确授权的重置操作
├── TRAE_Agent_BG/
│   ├── compose.yaml                         // 编排 MySQL、Redis、向量库及检索服务
│   ├── Dockerfile                           // 构建含中文模型与推理依赖的检索镜像
│   ├── start.cmd                            // 一键启动 Docker 环境，供首次部署使用
│   ├── setup.py                             // 生成本地配置，校验模型并等待服务就绪
│   ├── search.py                            // 提供检索和健康检查接口，加载基础规则
│   ├── semantic.py                          // BGE 语义编码、向量召回、重排与缓存
│   └── guide.md                             // 可扩展的校园业务知识条目
├── tests/
│   ├── unit/
│   │   └── dispatch_tests.cpp               // 验证调度、候补、撤销助搬和交接逻辑
│   ├── smoke/
│   │   ├── mysql_smoke.cpp                  // 验证 MySQL 连接与基本读写
│   │   ├── mysql_booking_smoke.cpp          // 验证真实数据库中的预约业务
│   │   ├── password_smoke.cpp               // 验证密码散列与校验流程
│   │   └── redis_smoke.cpp                  // 验证 Redis 连接与基本命令
│   └── integration/
│       ├── integration.py                   // 验证演示服务并发预约、候补与重启
│       ├── integration_http.py              // 验证 HTTP 接口和 WebSocket 推送
│       └── integration_mysql.py             // 验证 MySQL 业务服务与并发请求
└── scripts/
    └── verification/
        ├── probe.py                         // 建立隔离测试库并顺序运行验证脚本
        ├── check.py                         // 扩展接口、权限与客户端回归检查
        ├── dual.py                          // 双实例竞争同一批库存的并发验证
        └── fault.py                         // 验证 Redis 异常情况下的服务行为
```

</details>

## MySQL 8 开发库脚本

[初始化](db/mysql/001_init.sql)、[脱敏种子](db/mysql/002_seed.sql)、[只读健康检查](db/mysql/healthcheck.sql) 和 [回滚](db/mysql/rollback.sql) 仅针对独立的 `moverelay_dev`。初始化包含 17 张 InnoDB 表、车辆与人员占用唯一键、FIFO 等待队列索引、幂等结果、outbox 和审计表。脚本已在隔离的 MySQL 8.0.31 实例上验证重复执行、索引命中、占用冲突和回滚。

```powershell
mysql --host=127.0.0.1 --port=3306 --user=root --password --default-character-set=utf8mb4 -e "source db/mysql/001_init.sql; source db/mysql/002_seed.sql; source db/mysql/healthcheck.sql;"
```

`.env.example` 列出本地服务配置样例，真实 `.env` 已被 Git 排除。**`relayd_mysql` 已接通Argon2id 注册/登录/退出、会话快照、预约、原子改期、取消、FIFO 递补、取还车、加入/退出助搬、幂等、审计和 outbox。SQL 在有界线程队列中执行，网络事件循环不直接访问数据库。其余订单状态和业务模块仍在接入，不能视为完整功能清单已经完成。** `rollback.sql` 会永久删除 `moverelay_dev`，执行前必须核对主机并备份，不能替换为其他数据库名。

原生 C API 不需要 Qt MySQL 插件。配置时指定本机 MySQL 安装前缀，再运行独立检查：

```powershell
cmake -S . -B build -A x64 "-DCMAKE_PREFIX_PATH=$(qmake -query QT_INSTALL_PREFIX)" -DMOVERELAY_MYSQL_ROOT="C:/path/to/MySQL"
cmake --build build --config Release --parallel 4
powershell -NoProfile -File scripts/run-with-env.ps1 -Command ./build/Release/test_password_hash.exe
powershell -NoProfile -File scripts/run-with-env.ps1 -Command ./build/Release/test_mysql_connection.exe
powershell -NoProfile -File scripts/run-with-env.ps1 -Command ./build/Release/test_mysql_booking.exe
powershell -NoProfile -File scripts/run-with-env.ps1 -Command python tests/integration/integration_mysql.py build/Release/relayd_mysql.exe
```

预约测试只允许在 `moverelay_dev` 中使用专用夹具 ID，并在结束后清理。密码哈希使用固定提交和 SHA-256 校验的 [Argon2 参考实现](https://github.com/P-H-C/phc-winner-argon2)，当前参数为 Argon2id、64 MiB、1 次迭代。自注册仅开放学生/志愿者，管理员需由授权初始化流程创建。会话有效期 12 小时，数据库仅保存 token 的 SHA-256，退出会撤销会话。

Redis 使用独立 Compose 服务，端口只绑定回环；复制 `.env.example` 为 `.env` 并填写密码后执行：

```powershell
powershell -NoProfile -File scripts/dev-up.ps1
powershell -NoProfile -File scripts/dev-down.ps1
```

`dev-up.ps1` 同时检查 MySQL 应用账号和 `orders` 表；`dev-down.ps1` 只停止并移除本项目容器，不删除 Redis 数据卷，也不操作本机 MySQL 服务。

Redis 客户端使用固定版本和 SHA-256 校验的 [hiredis 1.5.1](https://github.com/redis/hiredis)。库存查询实现 Cache Aside、进程内回源合并、跨实例重建锁、15–30 秒随机 TTL、代际键与 revision 防旧值回填、熔断及指标。Redis 未启动时回源 MySQL 的完整服务测试已通过；真实 AUTH、缓存命中和锁释放需要本地服务启动后执行：

```powershell
powershell -NoProfile -File scripts/run-with-env.ps1 -Command ./build/Release/test_redis_connection.exe
```

## REST 与 WebSocket

`relayd_mysql` 同时监听三个回环入口：NDJSON `37842`、REST `8080`、WebSocket `37843`。REST 已覆盖 `/api/v1/users`、`/sessions`、`/slots`、`/orders/{id}` 及改期/取消/取还/助搬、`/notifications` 和 `/events`。WebSocket 使用 token 鉴权，支持 `lastEventId` 回放、按订单/日期订阅过滤和 outbox 实时事件。公网部署仍应由反向代理终止 HTTPS/WSS，不能把裸回环服务直接暴露出去。

```powershell
powershell -NoProfile -File scripts/run-with-env.ps1 -Command python tests/integration/integration_http.py build/Release/relayd_mysql.exe
```

该进程测试覆盖 REST 注册登录、资源权限、幂等、改期、取还车、助搬、事件回放、实时推送和退出失效。

## 验证与边界

[领域测试](tests/unit/dispatch_tests.cpp) 覆盖越权、重叠时段冲突、状态跳转、多时段原子分配、改期失败保留原单、候补跳过原因和连续订单复盘。仅使用 Python 标准库的 [集成测试](tests/integration/integration.py) 启动真实子进程，用 16 个并发客户端争用 3 辆车，检查 13 人候补、请求重放、同键不同载荷 409、多时段改期、取消补位与进程重启；随后以 16 个并发线程执行 100 个独立请求，检查 3 单分配、97 单候补和无超卖，并输出错误数、吞吐及 P50/P95/P99 延迟。运行 MoveRelay.exe --shot 可执行隐藏窗口流程测试并将示例截图写到当前目录的 preview.png。

MySQL 另有原生连接/事务检查、16 线程 Repository 竞争及异步回调测试，以及真实 `relayd_mysql` 进程测试。进程测试覆盖会话鉴权、3 单分配、13 单候补、FIFO 递补、取还车、本人/重复/冲突助搬校验、退出助搬、同键重放、冲突载荷和重启恢复，并使用独立夹具会话与清理语句。

这是可信本机的小规模原型。五个可切换身份没有实名认证，身份标识保存在 QSettings 中。服务只应在可信本机使用，不能直接暴露到公网。三个车位、五个示意地点，客户端每单可选连续 30–120 分钟，允许提前取还车。未接入车锁、定位或到场核验。跨地点调车需人工协调。全天复盘为只读推演。

单进程独占数据库，内存读模型避免反复查询。全量快照便于重连，写入与广播开销随历史增长。当前上限为累计 1500 单，动态保留 80 条，未自动归档。多校部署前需拆分订单表、增加按日索引和归档、增量广播、可靠身份体系以及跨进程资源约束。
