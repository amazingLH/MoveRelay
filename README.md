# MoveRelay 搬搭子

[部署、架构与验证](DEPLOY.md) · [OpenAPI](openapi.json) · [交互模拟](demo.html)

使用 Start-Local.cmd 启动隔离 MySQL 和新版客户端，需 Python 3 与 MySQL 8 命令行。已有持久服务可用 MoveRelay.exe --online。下文介绍原有离线演示。

回归测试在仓库根执行 python scripts/verification/probe.py；双实例压测使用 python scripts/verification/probe.py scripts/verification/dual.py。请勿对业务库直接运行清理测试数据的集成脚本。

用 C++17 和 Qt Widgets 实现的校园搬运互助桌面应用。学生可以预约推车、找人搭把手，也可以接过上一位同学送到楼下的车。调度复盘用当天的真实输入回答一个问题：如果提前知道所有路线，还能多安排几次原地交车？

![桌面端示例，绿色代表可原地交接](preview.png)

## 快速体验

需要 Qt 5.14 或 5.15、Qt Network / Widgets / SQL、QSQLITE、CMake 3.16+ 与支持 C++17 的编译器。Windows 请使用与 Qt 匹配的 MSVC x64 环境，确保 Qt bin 在 PATH 内。

~~~powershell
cmake -S . -B build -A x64 "-DCMAKE_PREFIX_PATH=$(qmake -query QT_INSTALL_PREFIX)"
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
python integration.py build/Release/relayd.exe
build/Release/MoveRelay.exe --demo
~~~

双击 MoveRelay.exe 自动连接或启动本机服务。可同时打开两个普通窗口切换不同身份。普通模式使用本地应用数据目录下的 relay.sqlite，服务在最后一个客户端离开约 60 秒后退出。点击“体验示例”会启动独立的内存数据库和临时端口。每个示例窗口互相隔离。

1. 在示例中以小林预约明天 09:00，三辆车均已约满，进入候补。
2. 切到阿禾，在“我的预约”取消 09:00 那一单。切回小林，可看到自动转正，接下来可以取车和归还。
3. 在互助广场加入 08:30 的助搬请求。尝试同时段再预约，验证冲突检查。
4. 在调度复盘观察实际排班与理论上限。动态记录可另存文本。
5. 在用车时刻表选择 30–120 分钟连续时长；在我的预约选择订单，可将其改期为表单中的新日期、路线和时段。目标时段冲突或无效时保留原单，改期后进入候补也属于已受理。

## 从客户端到存储

~~~mermaid
flowchart LR
  A[Qt 桌面窗口] <-->|TCP / NDJSON| B[relayd 事件循环]
  B --> C[校验身份与状态]
  C --> D[派车与候补]
  D --> E[(SQLite WAL)]
  E -->|提交成功| F[按身份裁剪快照]
  F --> B
  A --> G[全天动态规划复盘]
~~~

- [client.cpp](client.cpp) 处理日期、路线、状态反馈、断线重连、助搬和记录导出。占用提示来自本地快照，服务端重新判断库存。
- [server.cpp](server.cpp) 在回环地址 37841 上接受最多 32 个连接。每行一个 JSON 对象，首帧传 token，后续每条命令带 UUID key。单连接读缓冲 4096 字节，未握手连接 5 秒后断开，积压超过 2 MB 时断开慢读端。
- 每条命令在事件循环内串行执行。修改副本后，SQLite 在同一事务中写入请求去重键、请求载荷摘要、订单和动态记录。提交后才替换内存快照并推送。相同身份以相同载荷重发已提交的 key 获得最新状态；同键不同载荷返回 409，旧数据库启动时原位补充摘要列。失败请求不占用 key，客户端断线后只拉取状态，不自动重发写请求。
- [dispatch.cpp](dispatch.cpp) 约束同一身份的重叠时段只能参与一次，候补也占用个人时间。连续多时段必须由同一辆车完整覆盖，否则整单候补，不进行部分分配。预约可改期、取消或取车；改期先校验副本，失败保留原单，取车后只能归还。助搬接受者不能是本人。释放车辆后按服务端顺序检查候补，完整区间仍不可用时记录跳过原因并继续检查。撤销或归还不删除历史订单。
- [planner.h](planner.h) 在线分配优先使前后时段的路线首尾相接，平分按车号。离线复盘逐时段保留每个订单的同一车辆，枚举新开始订单在空闲车辆上的排列，转移收益为同车相邻路线的匹配数；连续订单自身的跨时段占用不计为交接。候补与取消订单不进入计算。固定车次、允许改车号、准时到达条件下求得最优值。没有估算实际距离或节省时间。

## MySQL 8 开发库脚本

[初始化](db/mysql/001_init.sql)、[脱敏种子](db/mysql/002_seed.sql)、[只读健康检查](db/mysql/healthcheck.sql) 和 [回滚](db/mysql/rollback.sql) 仅针对独立的 `moverelay_dev`。初始化包含 17 张 InnoDB 表、车辆与人员占用唯一键、FIFO 等待队列索引、幂等结果、outbox 和审计表。脚本已在隔离的 MySQL 8.0.31 实例上验证重复执行、索引命中、占用冲突和回滚。

```powershell
mysql --host=127.0.0.1 --port=3306 --user=root --password --default-character-set=utf8mb4 -e "source db/mysql/001_init.sql; source db/mysql/002_seed.sql; source db/mysql/healthcheck.sql;"
```

`.env.example` 列出本地服务配置样例，真实 `.env` 已被 Git 排除。**当前 `relayd` 保留为 SQLite 演示入口；独立的 `relayd_mysql` 已接通Argon2id 注册/登录/退出、会话快照、预约、原子改期、取消、FIFO 递补、取还车、加入/退出助搬、幂等、审计和 outbox。SQL 在有界线程队列中执行，网络事件循环不直接访问数据库。其余订单状态和业务模块仍在接入，不能视为完整功能清单已经完成。** `rollback.sql` 会永久删除 `moverelay_dev`，执行前必须核对主机并备份，不能替换为其他数据库名。

原生 C API 不需要 Qt MySQL 插件。配置时指定本机 MySQL 安装前缀，再运行独立检查：

```powershell
cmake -S . -B build -A x64 "-DCMAKE_PREFIX_PATH=$(qmake -query QT_INSTALL_PREFIX)" -DMOVERELAY_MYSQL_ROOT="C:/path/to/MySQL"
cmake --build build --config Release --parallel 4
powershell -NoProfile -File scripts/run-with-env.ps1 -Command ./build/Release/test_password_hash.exe
powershell -NoProfile -File scripts/run-with-env.ps1 -Command ./build/Release/test_mysql_connection.exe
powershell -NoProfile -File scripts/run-with-env.ps1 -Command ./build/Release/test_mysql_booking.exe
powershell -NoProfile -File scripts/run-with-env.ps1 -Command python integration_mysql.py build/Release/relayd_mysql.exe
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
powershell -NoProfile -File scripts/run-with-env.ps1 -Command python integration_http.py build/Release/relayd_mysql.exe
```

该进程测试覆盖 REST 注册登录、资源权限、幂等、改期、取还车、助搬、事件回放、实时推送和退出失效。

## 验证与边界

[领域测试](tests.cpp) 覆盖越权、重叠时段冲突、状态跳转、多时段原子分配、改期失败保留原单、候补跳过原因和连续订单复盘。仅使用 Python 标准库的 [集成测试](integration.py) 启动真实子进程，用 16 个并发客户端争用 3 辆车，检查 13 人候补、请求重放、同键不同载荷 409、多时段改期、取消补位与进程重启；随后以 16 个并发线程执行 100 个独立请求，检查 3 单分配、97 单候补和无超卖，并输出错误数、吞吐及 P50/P95/P99 延迟。运行 MoveRelay.exe --shot 可执行隐藏窗口流程测试并将示例截图写到当前目录的 preview.png。

MySQL 另有原生连接/事务检查、16 线程 Repository 竞争及异步回调测试，以及真实 `relayd_mysql` 进程测试。进程测试覆盖会话鉴权、3 单分配、13 单候补、FIFO 递补、取还车、本人/重复/冲突助搬校验、退出助搬、同键重放、冲突载荷和重启恢复，并使用独立夹具会话与清理语句。

这是可信本机的小规模原型。五个可切换身份没有实名认证，身份标识保存在 QSettings 中。服务只应在可信本机使用，不能直接暴露到公网。三个车位、五个示意地点，客户端每单可选连续 30–120 分钟，允许提前取还车。未接入车锁、定位或到场核验。跨地点调车需人工协调。全天复盘为只读推演。

单进程独占数据库，内存读模型避免反复查询。全量快照便于重连，写入与广播开销随历史增长。当前上限为累计 1500 单，动态保留 80 条，未自动归档。多校部署前需拆分订单表、增加按日索引和归档、增量广播、可靠身份体系以及跨进程资源约束。
