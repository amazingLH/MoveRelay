# MoveRelay 搬搭子 · 校园搬运互助与推车调度平台

## 登录和运行

在 Qt Creator 中打开 MoveRelay.pro，选 Qt 5.14.2 MSVC 2017 x64 和 Release，按 Ctrl+R。源码运行需配置 Python 3、CMake、VS 2019 的 v141 工具集、Qt 和 MySQL 开发库。发布包解压后直接打开 MoveRelay.exe，仍需 Python 3 和已初始化的 Docker 服务。

启动后可直接填写账号密码。等待下方显示「校园服务已连接」，新用户选择身份、注册成功后点击登录。若连接失败，检查 Docker Desktop 和服务状态后点击「重新连接」。登录后从「用车时刻表」选时段，回到「路线与预约」核对车辆、起终点和用车时长。已预约的格子可带入时间并自动选车，提交时由服务端核验库存。

## 首次配置与桃桃助手

1. 初次运行在一个固定目录中双击 TRAE_Agent_BG/start.cmd。需要 Docker Desktop、Python 3、curl 和网络。启动器会生成本机 .env，将三份建库脚本复制到 init，准备 Linux 依赖，下载并校验 Xenova/bge-small-zh-v1.5 的量化 ONNX 和分词器。不要公开 .env，保留原文件以便重启后访问原数据卷。源码和压缩包不要各自初始化同名 Compose 分组。
2. 在 Docker Desktop 展开 trae_agent_bg。mysql 用 orders 卷保存业务数据，redis 缓存库存和检索结果，knowledge-db 用 knowledge 卷保存知识文本和向量，search-api 在 CPU 上编码并检索。浏览 http://127.0.0.1:18763/health 应见 21 条知识和模型名。MySQL、Redis 只映射本机 18764、18765。停止用 docker compose stop，恢复用 docker compose start。删除卷会丢失账户与订单。已有库的结构升级须单独备份和迁移，初始化 SQL 只在空卷运行。
3. 打开桌面端注册并登录，账号与订单会保留。管理员需另行授权。
4. 左下角打开桃桃。问「明天下午有哪些空车」「明天下午两点有车吗」「明天可预约一小时的时段」。客户端读取 /slots 实时库存接口，可命中 Redis。时间按半小时划分，库存不代表个人一定能预约，最终按提交时的冲突检查。复杂时间范围请拆成单个日期和起始时刻。
5. 问「候补怎么转正」走中文 BGE 编码和 pgvector 余弦检索，按标题与正文词组重排，返回最多三条出处。基础规则位于 search.py，补充知识放在 guide.md，每条以二级标题开头。修改后重跑 start.cmd 更新索引。缓存按知识版本和问题摘要隔离。
6. 「我的预约」「谁需要帮忙」「查接力」「详情 #3」「加入助搬 #3」「撤销助搬 #3」「确认补位 #3」按当前账户执行。编号换成真实订单号。「分配车辆」使用当前表单，需在确认框里核对路线和时间。若模型提议执行操作，C++ 先检查工具名和参数白名单，写入仍要确认和服务端鉴权。模型不能自行改表单或直接写数据库。
7. 登录后发送「记住我常从南门出发」「我的偏好」「历史对话」。本机按 Windows 用户和校园账号用 DPAPI 加密保存最近四轮模型问答和最多十二条偏好，不跨电脑同步。清空按钮删除本机对应记录。偏好供模型参考，不自动改预约。
8. 桃桃默认仅使用本地功能。使用阿里云百炼时，请先在 Windows 设置系统或用户环境变量 DASHSCOPE_API_KEY，重启 Qt Creator 后打开「桃桃 → 配置」。选择密钥所属地域并填写环境变量名和精确模型 ID，切勿填写密钥值。界面仅检查变量是否存在，实际调用时才读取密钥。旧版 Windows 凭据不再读取。如需清理可在 Windows 凭据管理器删除旧的 MoveRelay.Assistant.Chat.v1 项。
9. 仅使用免费额度时，先在百炼控制台「免费额度」为对应模型开启「免费额度用完即停」。本地无法核实开关或区分模型是否免费，未开启可能扣费。确认后在配置里选「仅免费」并勾选确认。若收到 AllocationQuota.FreeTierOnly 会提示并退回本地。没有免费保护的模型请保持本地模式，或明确同意按量付费。付费模式按阿里云结算，欠费拒绝后暂停，不能保证余额刚好为零时停止。不会自动换模型或付费重试。详见[百炼免费额度说明](https://help.aliyun.com/zh/model-studio/new-free-quota/)。
10. 每次启动和切换账号需重新确认云端调用。云端咨询会发送问题、近期对话、偏好和规则片段。不要在项目、配置、聊天或截图中放入凭据。发布时只分发打包文件，不要上传 .env、用户配置或构建缓存。

## 独立部署


1. 用专用 MySQL 8.0.31+ 实例。先备份，确保没有同名业务库。用有建库和迁移权限的账号依次执行 db/mysql/001_init.sql、002_seed.sql、003_waitlist_expiry.sql。002 仅用于新库，已有运营车辆勿重置种子。003 需要建存储过程及触发器权限，迁移期间暂停写入。运行账号仅授予 moverelay_dev 的 SELECT、INSERT、UPDATE、DELETE。
2. 在进程环境配置 MOVERELAY_DB_HOST、MOVERELAY_DB_PORT、MOVERELAY_DB_NAME、MOVERELAY_DB_USER、MOVERELAY_DB_PASSWORD。Redis 使用 MOVERELAY_REDIS_HOST、MOVERELAY_REDIS_PORT、MOVERELAY_REDIS_PASSWORD。源码附带 Docker Compose 可单独启动 Redis。不要把真实配置加入版本管理。
3. 启动 relayd_mysql.exe 37842。MOVERELAY_HTTP_PORT、MOVERELAY_WS_PORT 设置独立端口。MOVERELAY_REQUIRE_CODE=1 时取还车必须先生成并提交两分钟有效的单次码，客户端提供凭码按钮。此功能模拟核验，不代替实体车锁。
4. 通过 Qt Creator 打开 CMakeLists.txt，选择匹配的 MSVC 2019 x64 和 Qt 5.14.2，包含 Widgets、Network、Sql、WebSockets。在 CMake 中指定 MOVERELAY_MYSQL_ROOT 指向含 include 和 lib 的 MySQL 安装目录。生成后检查 relayd_mysql 目标；依赖下载失败时核对 FetchContent 缓存。连接独立服务时请配置 MOVERELAY_API 和 MOVERELAY_EVENTS。缺少插件时确认 platforms/qwindows.dll、Qt5WebSockets.dll、libmysql.dll 及其 SSL 运行库。默认 8080 冲突时同时更改服务和客户端地址。
5. 本地联调仅绑定回环。外部部署须自行准备域名、有效证书、反向代理和防火墙，限制上传体积和登录速率，禁止记录查询令牌，浏览器同源访问。仅暴露 HTTPS/WSS，不暴露数据库和内部 TCP。先验证 Qt TLS 运行库和证书链；本次没有发布公网服务。

## 一条可验证的路径

注册两个账号，在同一服务开两个客户端。先约明天的连续时段，设置两名助搬和楼栋备注。第二人进入订单与互助选择可加入请求，加入后切回我的订单，查看成员、给对方留言。正式时间按北京时间，取车窗口为开始前 10 分钟至开始后 15 分钟。过期订单由每 5 秒扫描器处理，每次最多 32 单。评分限完成后的发起人和助搬成员，归还 +2、助搬 +5、预约逾期未取 −2。报修与申诉可提交车辆工单或逾期扣分异议。管理员可按编号处理，已冲正的流水不能再次冲正。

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

本机 Windows Release 版，MySQL 双服务实例、16 路并发共 100 次请求，两端看到 3 单成功、97 单候补。一次采样 84.9 请求/秒，P50、P95、P99 分别为 172.7、253.4、276.0 ms，包含建立连接和获取快照。仅说明本机样本，不外推生产吞吐。Redis 独立进程验证读写、锁持有者校验、进程停止后四次库存查询和重启回填。正式 Qt 客户端自动登录并读取三辆车，REST、NDJSON、WebSocket、取还码、消息、申诉及权限等另由集成用例验证。

边界包括固定五站点和三车复盘、单校区、地图为模拟距离、列表最多 1500 条近期记录、状态推送仍有全量快照。近期与历史记录不能替代归档系统。设备状态调整对在途订单采取拒绝并提示处理，管理工具尚不等同于完整运营后台。未经公网安全、跨地区、多分辨率全矩阵和长期运行验收。