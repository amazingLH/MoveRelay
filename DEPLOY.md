# MoveRelay 搬搭子 · 校园搬运互助与调度平台

## 登录和运行

在 Qt Creator 打开 MoveRelay.pro，选择 Qt 5.14.2 MSVC 2017 x64 和 Release，按 Ctrl+R。源码运行需要 Python 3、CMake、VS 2019 的 v141 工具集和 Qt。发布包包含服务端和 libpq，仍需 Python 3 和已初始化的 Docker 服务。

启动后可直接填写账号密码。等待下方显示「校园服务已连接」，新用户选择身份、注册成功后点击登录。登录时须选择注册时的学生、志愿者、教师或校内其他人员身份。注册及登录接口均需 role，依次为 student、volunteer、teacher、staff。若连接失败，检查 Docker Desktop 和服务状态后点击「重新连接」。「用车时刻表」仅查看时段状态。请到「路线与预约」选择起终点、车辆和时间。地图标注所选时段的预计取车地，右上角分别列出搬运和取车距离，最终分配以提交结果为准。点击通知可查看对应预约的最新详情。

「我的预约」默认显示全部日期的个人订单和已加入的助搬，标题旁可按日期筛选。左侧日期仅控制预约表单、广场、时刻表和当日统计。通知按钮显示未读总数，列表每页 50 条。新通知保留事件发生时的用车信息，旧通知显示可恢复的订单记录，点开可看最新详情。

桃桃会将 13:10 预选到 13:00 起始的时段。补充信息发送后重新核对库存和个人安排，仍需确认才会提交。点击回答中的 E 编号查看当次查询、指南条目或提交回执。指南各项得分用于排序，不代表结论的准确率。

## 取还码和改期

同一订单在同一取还阶段的码有效期为两分钟，重复查看沿用首次到期时间。改期成功后需重新取码。桌面启动脚本自动派生服务密钥。独立部署 relayd_pg 时，各实例应通过环境变量 MOVERELAY_PASS_KEY 注入相同的高强度随机密钥，避免把密钥写入仓库。未设置时独立服务使用进程临时密钥，重启或切换实例后需重新生成取还码。

在「我的预约」中选择本人预约并点击「改期」，核对日期、起终点、车型、车号、时间、人数和备注。点击确定后由服务端在同一事务中更新占用。已预约车辆无法改到目标时段时，原预约仍然有效。

## 首次配置与桃桃助手

1. 在固定目录中运行 TRAE_Agent_BG/start.cmd。需要 Docker Desktop、Python 3、curl 和网络。安装程序准备本机 .env、BGE 模型、容器依赖和 PostgreSQL 业务表。源码版通过固定版本的 psycopg-binary 包提取 Windows x64 的 libpq 和依赖。

在 Docker Desktop 展开 trae_agent_bg，共有三个服务。

- knowledge-db 使用 PostgreSQL 16 和 pgvector，同时托管业务库 moverelay_dev 和知识库 relay，映射 127.0.0.1:18766。两库共用 knowledge 卷，备份请分别执行 pg_dump。
- redis 提供库存与检索缓存，映射 127.0.0.1:18765。库存键以 mr:pg:v1: 开头。最终分配在业务库事务内执行。
- search-api 负责语义检索。访问 http://127.0.0.1:18763/health 验证状态。

请保管 TRAE_Agent_BG/.env，勿从不同目录重复初始化同一数据卷。日常在 TRAE_Agent_BG 目录执行 docker compose stop 停服，保留数据卷。

2. 本机安装完成后，打开桌面程序。
3. 打开桌面端注册并登录，账号与订单会保留。管理员需另行授权。
4. 按第 8 项配置模型后，左下角打开桃桃。问「明天下午有哪些空车」「明天下午两点有车吗」「明天可预约一小时的时段」。客户端读取 /slots 实时库存接口，可命中 Redis。时间按半小时划分，库存不代表个人一定能预约，最终按提交时的冲突检查。复杂时间范围请拆成单个日期和起始时刻。
5. 问「候补怎么转正」走中文 BGE 编码和 pgvector 余弦检索，合并独立 BM25 候选并重排，返回最多三条出处。基础规则位于 search.py，补充知识放在 guide.md，每条以二级标题开头。修改后重跑 start.cmd 更新索引。缓存按知识版本和问题摘要隔离。
6. 「我的预约」「谁需要帮忙」「查接力」「详情 #3」「加入助搬 #3」「撤销助搬 #3」「确认补位 #3」按当前账户执行。编号换成真实订单号。在对话中输入「帮我预约明天十点半南门到北门，需要一人助搬」，填写补充表单并手动发送，核对后回复「确认预约」。草稿五分钟过期，切换对话时清空。发送「查询助搬进度」或点击「我的预约」查看。若模型提议执行操作，C++ 先检查工具名和参数白名单，拒绝模型发起的写入，直接输入的业务写入仍要确认和服务端鉴权。模型不能自行改表单或直接写数据库。
7. 登录后发送「记住我常从南门出发」「我的偏好」「历史对话」。本机按 Windows 用户和校园账号用 DPAPI 加密保存多会话历史和最多十二条偏好，模型上下文只取最近四轮问答。输入「搜索历史 关键词」可检索本机记录，不跨电脑同步。清空按钮删除本机对应记录。偏好供模型参考，不自动改预约。
8. 桃桃需要可用的模型配置，未配置或调用失败会停止本次请求，普通预约页面仍可使用。使用阿里云百炼时，请先在 Windows 设置系统或用户环境变量 DASHSCOPE_API_KEY，重启 Qt Creator 后打开「桃桃 → 配置」。选择密钥所属地域并填写环境变量名和精确模型 ID，切勿填写密钥值。界面仅检查变量是否存在，实际调用时才读取密钥。旧版 Windows 凭据不再读取。如需清理可在 Windows 凭据管理器删除旧的 MoveRelay.Assistant.Chat.v1 项。
9. 仅使用免费额度时，先在百炼控制台「免费额度」为对应模型开启「免费额度用完即停」。本地无法核实开关或区分模型是否免费，未开启可能扣费。地域自动匹配官方接口。每次发送均可能按量付费。清空模型 ID 保存即可关闭云端调用。若收到 AllocationQuota.FreeTierOnly 会提示并停止本次请求。付费模式按阿里云结算，欠费拒绝后暂停，不能保证余额刚好为零时停止。不会自动换模型或付费重试。详见[百炼免费额度说明](https://help.aliyun.com/zh/model-studio/new-free-quota/)。
10. 配置保存在本机。云端咨询会发送问题、近期对话、偏好和规则片段。附件在发送时交给模型分析，支持 UTF-8 文本、Markdown、CSV、JSON（最多 16000 字）和 PNG、JPEG（需视觉模型），单文件不超过 5 MB。不要上传包含凭据或个人隐私的材料。明确输入「联网查询」时会使用对应地域百炼原生搜索接口，需要支持搜索的模型。点击 E 编号查看来源，未返回来源时不展示联网结论。发布时只分发打包文件，不要上传 .env、用户配置或构建缓存。

## 独立部署


1. 使用 PostgreSQL 16，创建独立业务库 moverelay_dev。先备份，再依次执行 db/postgres/001_init.sql、002_seed.sql、hunnan.sql。以管理角色运行建库脚本，给应用账号授予业务表读写和序列使用权限。TRAE_Agent_BG/business.py 为本地 Docker 环境执行这些步骤。
2. 在进程环境配置 MOVERELAY_DB_HOST、MOVERELAY_DB_PORT、MOVERELAY_DB_NAME、MOVERELAY_DB_USER、MOVERELAY_DB_PASSWORD。Redis 使用 MOVERELAY_REDIS_HOST、MOVERELAY_REDIS_PORT、MOVERELAY_REDIS_PASSWORD。不要把真实配置加入版本管理。
3. 启动 relayd_pg.exe 37842。MOVERELAY_HTTP_PORT、MOVERELAY_WS_PORT 设置独立端口。MOVERELAY_REQUIRE_CODE=1 时取还车必须先生成并提交两分钟有效的单次码，客户端提供凭码按钮。此功能模拟核验，不代替实体车锁。
4. Windows 源码首次配置时先运行 python TRAE_Agent_BG/pgclient.py，再配置 CMake 的 Qt 前缀，生成 Release 版 relayd_pg。确保同目录含 libpq.dll 和对应的 OpenSSL 库。连接外部服务需设置 MOVERELAY_API 和 MOVERELAY_EVENTS。
5. 本地联调仅绑定回环。外部部署须自行准备域名、有效证书、反向代理和防火墙，限制上传体积和登录速率，禁止记录查询令牌，浏览器同源访问。仅暴露 HTTPS/WSS，不暴露数据库和内部 TCP。先验证 Qt TLS 运行库和证书链；本次没有发布公网服务。

## 一条可验证的路径

注册两个账号，在同一服务开两个客户端。先约明天的连续时段，设置两名助搬和楼栋备注。第二人进入订单与互助选择可加入请求，加入后切回我的订单，查看成员、给对方留言。正式时间按北京时间，取车窗口为开始前 10 分钟至开始后 15 分钟。过期订单由每 5 秒扫描器处理，每次最多 32 单。评分限完成后的发起人和助搬成员，归还 +2、助搬 +5、预约逾期未取 −2。报修与申诉可提交车辆工单或逾期扣分异议。管理员可按编号处理，已冲正的流水不能再次冲正。

## 架构与数据

~~~mermaid
flowchart LR
 Qt -->|HTTP + WS| Hub[relayd_pg]
 TCP[NDJSON] --> Hub
 Hub --> Pool[有界执行队列]
 Pool --> Repo[PgBookingRepository]
 Pool --> Cache[InventoryCache]
 Cache --> Redis
 Cache --> Repo
 Repo --> DB[(PostgreSQL)]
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
 participant D as PostgreSQL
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

Windows Release 验证中，两个服务实例以 16 路并发提交 100 次同一时段预约，均看到 3 单分配、97 单候补。隔离测试另覆盖注册登录、幂等、改期、取还车、助搬、过期、申诉、事件回放、Redis 不可用时的库存回源及恢复后回填。结果限于本机测试环境。

边界包括浑南校区 21 个选点、10 种车型、40 辆示例车、路网距离按平面图估算、列表最多 1500 条近期记录、状态推送仍有全量快照。近期与历史记录不能替代归档系统。设备状态调整对在途订单采取拒绝并提示处理，管理工具尚不等同于完整运营后台。未经公网安全、跨地区、多分辨率全矩阵和长期运行验收。

## 演示前自检与故障定位

- 双击 Check-Local.cmd，先检查业务库、Redis 和检索服务，再查看过去 24 小时现存日志的请求量、P95 耗时和最近十条异常。P95 反映约 95% 请求在这一时间内完成，统计范围从 HTTP 首字节到准备回包，不含云模型耗时。首次运行无记录属于正常情况。
- 客户端通过本地启动脚本运行时，日志位于 `%LOCALAPPDATA%\MoveRelay\logs`，仅记录 UTC 时间、请求 UUID、接口类别、HTTP 状态和毫秒耗时。每端口文件约 2 MiB 后轮转一次，启动时清理超过七天未更新的日志。运行 `python local_service.py --report 12345678` 时将示例替换为实际请求号前八位，按最近一天检索。没有回执时先核对订单状态。
- 本机业务 HTTP 端口提供 GET /metrics，可供 Prometheus 抓取。包含当前连接量和累计完成、服务端错误、慢响应、拒绝、超时次数。端口随本地进程分配，可从当前日志文件名确定。未安装 Prometheus 服务或 Grafana。

## 数据备份与恢复演练

双击 Backup-Local.cmd 或执行 `python backup.py`。先用 pg_dump 生成业务库快照和 SHA-256 文件，再通过无网络的一次性 PostgreSQL 容器执行事务恢复，检查核心业务表、车辆以及临时凭证排除结果。完成后关闭演练容器。需要本机 Docker 和 pgvector/pgvector:pg16 镜像。只出现备份文件不代表演练通过。

备份位于 `%LOCALAPPDATA%\MoveRelay\backups`，包含账号密码哈希、订单、手机号和留言等私人数据，未加密，请仅保存在受保护的位置。保留同名 .sha256 文件，勿打包或上传。排除 sessions 和 passes 表数据，不含外部配置、模型及本地会话历史。只复验本机可信快照可执行 `python backup.py --verify "备份文件完整路径.dump"`。校验和用于发现意外损坏。此工具不会覆盖现用库，正式切换库时需单独配置业务角色权限。

## 检索质量

源码环境运行 `python scripts/verification/retrieval.py`，检查 16 个中文问题的首条命中、前三命中、平均倒数排名、证据顺序、缓存回放及空输入拦截。逐条记录在 build/retrieval-report.json。样例覆盖有限，不能替代云模型验收。已有部署更新知识库请执行 `docker compose -f TRAE_Agent_BG/compose.yaml up -d --no-deps --build --wait search-api`。
