# MoveRelay 本地部署与验证

## 选择运行方式

|入口|数据与依赖|
|---|---|
|MoveRelay.exe --demo|内置九笔模拟订单，切换身份展示候补、接力、取还和复盘。窗口关闭即清空。|
|MoveRelay.exe|原有本机 SQLite 模式，演示身份，支持多窗口。|
|Start-Local.cmd|Windows 已安装 Python 3、MySQL 8.0，PATH 包含 mysqld、mysql、mysqladmin 时双击。独立临时库，首次初始化需等待。窗口打开后注册账号再登录。正常关闭后丢弃数据。|
|MoveRelay.exe --online|连接已启动的长期服务。无需客户端数据库密码。默认 REST 127.0.0.1:8080/api/v1，WebSocket 127.0.0.1:37843/events。环境变量 MOVERELAY_API、MOVERELAY_EVENTS 可分别覆盖。|
|demo.html|离线交互模拟，可直接双击，不使用后端。|
|MoveRelay-tour.mp4|Qt 实机演示流程的 14 张自动采集画面合成，约 70 秒，无音轨。|

临时模式只在本机回环运行。打开后第一次注册请选择学生或志愿者。管理员需由数据库负责人显式授予。临时模式退出后不保留用户数据，不适合长期使用。正式账号不能与 SQLite 演示身份互换。

## 持久模式

1. 用专用 MySQL 8.0.31+ 实例。先备份，确保没有同名业务库。用有建库和迁移权限的账号依次执行 db/mysql/001_init.sql、002_seed.sql、003_waitlist_expiry.sql。002 仅用于新库，已有运营车辆勿重置种子。003 需要建存储过程及触发器权限，迁移期间暂停写入。运行账号仅授予 moverelay_dev 的 SELECT、INSERT、UPDATE、DELETE。
2. 在进程环境配置 MOVERELAY_DB_HOST、MOVERELAY_DB_PORT、MOVERELAY_DB_NAME、MOVERELAY_DB_USER、MOVERELAY_DB_PASSWORD。Redis 使用 MOVERELAY_REDIS_HOST、MOVERELAY_REDIS_PORT、MOVERELAY_REDIS_PASSWORD。源码附带 Docker Compose 可单独启动 Redis。不要把真实配置加入版本管理。
3. 启动 relayd_mysql.exe 37842。MOVERELAY_HTTP_PORT、MOVERELAY_WS_PORT 设置独立端口。MOVERELAY_REQUIRE_CODE=1 时取还车必须先生成并提交两分钟有效的单次码，客户端提供凭码按钮。此功能模拟核验，不代替实体车锁。
4. 通过 Qt Creator 打开 CMakeLists.txt，选择匹配的 MSVC 2019 x64 和 Qt 5.14.2，包含 Widgets、Network、Sql、WebSockets。在 CMake 中指定 MOVERELAY_MYSQL_ROOT 指向含 include 和 lib 的 MySQL 安装目录。生成后检查 relayd_mysql 目标；依赖下载失败时核对 FetchContent 缓存。Qt 客户端运行参数为 --online 或 --demo。缺少插件时确认 platforms/qwindows.dll、sqldrivers/qsqlite.dll、Qt5WebSockets.dll、libmysql.dll 及其 SSL 运行库。默认 8080 冲突时同时更改服务和客户端地址。
5. 本地联调仅绑定回环。外部部署须自行准备域名、有效证书、反向代理和防火墙，限制上传体积和登录速率，禁止记录查询令牌，浏览器同源访问。仅暴露 HTTPS/WSS，不暴露数据库和内部 TCP。先验证 Qt TLS 运行库和证书链；本次没有发布公网服务。

## 一条可验证的路径

注册两个账号，在同一服务开两个客户端。先约明天的连续时段，设置两名助搬和楼栋备注。第二人进入订单与互助选择可加入请求，加入后切回我的订单，查看成员、给对方留言。正式时间按北京时间，取车窗口为开始前 10 分钟至开始后 15 分钟。过期订单由每 5 秒扫描器处理，每次最多 32 单。演示早取请用 --demo。评分限完成后的发起人和助搬成员，归还 +2、助搬 +5、预约逾期未取 −2。报修与申诉可提交车辆工单或逾期扣分异议。管理员可按编号处理，已冲正的流水不能再次冲正。

## 架构与数据

~~~mermaid
flowchart LR
 Qt -->|HTTP + WS| Hub[relayd_mysql]
 TCP[NDJSON] --> Hub
 Hub --> Pool[有界执行队列]
 Pool --> Repo[MySqlBookingRepository]
 Pool --> Cache[InventoryCache]
 Cache --> Redis
 Cache --> Repo
 Repo --> DB[(MySQL)]
 DB --> Outbox --> Hub
 Demo[本机演示] --> relayd --> SQLite
~~~

~~~mermaid
erDiagram
 users ||--o{ orders : creates
 users ||--o{ sessions : signs
 users ||--o{ user_roles : has
 orders ||--o| waitlist : queued
 orders ||--o{ helpers : joins
 orders ||--o{ messages : chat
 orders ||--o{ cart_slots : occupies
 orders ||--o{ user_slots : claims
 carts ||--o{ cart_slots : uses
 orders ||--o{ notifications : notifies
 orders ||--o{ credit_ledger : awards
 orders ||--o{ ratings : reviews
 orders ||--o| passes : verifies
 users ||--o{ tickets : reports
~~~

完整字段类型、约束和索引见同包 SQL。订单日期 service_day 以北京时间划分，slot 0–19，每格 30 分钟。duration_slots 表示连续格数。cart_slots 和 user_slots 存车和人占用，waitlist.sequence 是持久化顺序，alternative_slots 为备选数组，confirm_deadline 和 pickup_deadline 均按 UTC 存储。idempotency 记录用户、请求键、载荷摘要和结果，audit_log 记操作，outbox 保存可回放事件，notifications 为个人已读状态。credit_ledger 用唯一业务键避免重复记分，tickets.ref_id 按种类关联车或订单。

~~~mermaid
stateDiagram-v2
 [*] --> booked
 [*] --> waitlisted
 waitlisted --> booked: 自动补位
 waitlisted --> confirming: 需确认
 confirming --> booked: 在截止前确认
 booked --> picked_up
 picked_up --> completed
 booked --> expired
 waitlisted --> expired
 confirming --> expired
 waitlisted --> cancelled
 booked --> cancelled
 confirming --> cancelled
~~~

~~~mermaid
sequenceDiagram
 participant C as Qt
 participant S as 服务
 participant D as MySQL
 participant R as Redis
 C->>S: 预约或改期
 S->>D: 锁车辆和用户，校验版本与幂等键
 alt 完整区间可用
 D->>D: 占用全部时段，写事件与通知
 else 资源不足
 D->>D: 新单候补，原已分配订单改期失败回滚
 end
 S->>D: 取消或超时，锁定后复核
 D->>D: 同一事务释放并检查候补和备选
 D-->>S: 提交成功
 S->>R: 递增代际，删除受影响日期缓存
 S-->>C: 返回结果，事件异步推送
 C->>S: 查询库存
 S->>R: 查询缓存
 R-->>S: 未命中或不可用
 S->>D: 读取库存
 S->>R: 代际一致才回填
~~~

## 实测范围与边界

本机 Windows Release 版，SQLite 100 个请求分到 3 辆车，97 单候补。MySQL 双服务实例、16 路并发共 100 次请求，两端看到 3 单成功、97 单候补。一次采样 84.9 请求/秒，P50、P95、P99 分别为 172.7、253.4、276.0 ms，包含建立连接和获取快照。仅说明本机样本，不外推生产吞吐。Redis 独立进程验证读写、锁持有者校验、进程停止后四次库存查询和重启回填。正式 Qt 客户端自动登录并读取三辆车，REST、NDJSON、WebSocket、取还码、消息、申诉及权限等另由集成用例验证。

边界包括固定五站点和三车复盘、单校区、地图为模拟距离、列表最多 1500 条近期记录、状态推送仍有全量快照。近期与历史记录不能替代归档系统。设备状态调整对在途订单采取拒绝并提示处理，管理工具尚不等同于完整运营后台。未经公网安全、跨地区、多分辨率全矩阵和长期运行验收。