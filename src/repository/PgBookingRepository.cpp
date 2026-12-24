#include "repository/BookingRepository.h"
#ifdef MOVERELAY_WITH_AUTH
#include "domain/registration.h"
#include "infrastructure/PasswordHasher.h"
#endif
#include <utility>
#include <QMessageAuthenticationCode>

namespace repository {
namespace {
using infrastructure::PgResult;
using infrastructure::PgTransaction;
#ifdef MOVERELAY_WITH_AUTH
using infrastructure::PasswordHasher;
#endif

QByteArray compact(const O &value) {
  return QJsonDocument(value).toJson(QJsonDocument::Compact);
}
BookingResult failure(int status, const QString &message) {
  return {false, status, message, {}};
}
BookingResult databaseFailure(const PgResult &result) {
  return failure(
      503,
      QString("PostgreSQL %1: %2").arg(result.errorCode).arg(result.error));
}
QString stateName(const QString &state) {
  static const QHash<QString, QString> names{
      {"booked", "预约"},      {"waitlisted", "候补"}, {"confirming", "待确认"},
      {"picked_up", "搬运中"}, {"completed", "完成"},  {"cancelled", "取消"},
      {"expired", "过期"}};
  return names.value(state, state);
}
PgResult loadJobs(infrastructure::PgConnection &connection, const QString &date,
                  A *jobs) {
  const auto stored = connection.execute(
      "SELECT "
      "id,cart_id,from_station_id,to_station_id,slot,duration_slots,state FROM "
      "orders WHERE service_day=? AND state IN "
      "('booked','confirming','picked_up' ) ORDER BY "
      "cart_id,slot,id FOR UPDATE",
      {date});
  if (!stored.ok)
    return stored;
  for (const auto &row : stored.rows) {
    jobs->append(O{{"id", row[0].toInt()},
                   {"cart", row[1].toInt()},
                   {"from", row[2].toInt() - 1},
                   {"to", row[3].toInt() - 1},
                   {"slot", row[4].toInt()},
                   {"durationSlots", row[5].toInt()},
                   {"date", date},
                   {"state", stateName(row[6].toString())}});
  }
  return stored;
}
PgResult promoteWaiting(infrastructure::PgConnection &connection,
                        const QString &date, int releasedStart, int releasedEnd,
                        const QVector<int> &availableCarts, A *promoted) {
  const auto candidates = connection.execute(
      "SELECT "
      "w.order_id,w.user_id,w.slot,w.duration_slots,o.from_station_id,o.to_"
      "station_id,o.revision,o.confirm_required,w.alternative_slots FROM "
      "waitlist w JOIN orders o ON o.id=w.order_id WHERE w.service_day=? AND "
      "w.status='waiting' AND o.pickup_deadline>LOCALTIMESTAMP AND ((w.slot<? "
      "AND w.slot+w.duration_slots>?) OR "
      "jsonb_array_length(w.alternative_slots)>0) ORDER BY w.sequence FOR "
      "UPDATE",
      {date, releasedEnd, releasedStart});
  if (!candidates.ok)
    return candidates;
  A jobs;
  const auto stored = loadJobs(connection, date, &jobs);
  if (!stored.ok)
    return stored;
  for (const auto &candidate : candidates.rows) {
    const auto candidateId = candidate[0].toULongLong();
    const auto candidateUser = candidate[1].toULongLong();
    const auto conflict = connection.execute(
        "SELECT order_id FROM user_slots WHERE user_id=? AND service_day=? AND "
        "slot>=? AND slot<? AND order_id<>? LIMIT 1 FOR UPDATE",
        {QVariant(candidateUser), date, candidate[2].toInt(),
         candidate[2].toInt() + candidate[3].toInt(), QVariant(candidateId)});
    if (!conflict.ok)
      return conflict;
    O candidateJson{{"id", int(candidateId)},
                    {"date", date},
                    {"from", candidate[4].toInt() - 1},
                    {"to", candidate[5].toInt() - 1},
                    {"slot", candidate[2].toInt()},
                    {"durationSlots", candidate[3].toInt()}};
    int cart =
        conflict.rows.isEmpty()
            ? choose(jobs, candidateJson, int(candidateId), availableCarts)
            : -1;
    int start = candidate[2].toInt();
    if (cart < 0)
      for (auto alt :
           QJsonDocument::fromJson(candidate[8].toByteArray()).array()) {
        int s = alt.toInt();
        if (s >= releasedEnd || s + candidate[3].toInt() <= releasedStart)
          continue;
        auto busy = connection.execute(
            "SELECT 1 FROM user_slots WHERE user_id=? AND service_day=? AND "
            "slot>=? AND slot<? AND order_id<>? FOR UPDATE",
            {candidateUser, date, s, s + candidate[3].toInt(), candidateId});
        if (!busy.ok)
          return busy;
        if (!busy.rows.empty())
          continue;
        candidateJson["slot"] = s;
        cart = choose(jobs, candidateJson, int(candidateId), availableCarts);
        if (cart < 0)
          continue;
        auto d = connection.execute("DELETE FROM user_slots WHERE order_id=?",
                                    {candidateId});
        if (!d.ok)
          return d;
        for (int k = 0; k < candidate[3].toInt(); k++) {
          d = connection.execute("INSERT INTO "
                                 "user_slots(user_id,service_day,slot,order_id,"
                                 "participation) VALUES(?,?,?,?,'owner')",
                                 {candidateUser, date, s + k, candidateId});
          if (!d.ok)
            return d;
        }
        start = s;
        break;
      }
    bool confirm = candidate[7].toInt() != 0;
    if (cart < 0) {
      const auto skipped = connection.execute(
          "UPDATE waitlist SET skip_reason=? WHERE order_id=? AND "
          "status='waiting'",
          {conflict.rows.isEmpty() ? QString("完整区间仍无同一车辆")
                                   : QString("个人时间发生冲突"),
           QVariant(candidateId)});
      if (!skipped.ok)
        return skipped;
      continue;
    }
    const auto assign = connection.execute(
        "UPDATE orders SET state=CASE WHEN confirm_required=1 THEN "
        "'confirming' ELSE 'booked' END,slot=?,pickup_deadline=service_day + "
        "(?::int*30+15)*interval '1 minute',cart_id=?,revision=revision+1 "
        "WHERE id=? AND revision=? AND state='waitlisted'",
        {start, start, cart, QVariant(candidateId), candidate[6].toInt()});
    if (!assign.ok)
      return assign;
    if (assign.affectedRows != 1) {
      PgResult error;
      error.errorCode = 409;
      error.error = "候补订单已被其他请求修改";
      return error;
    }
    for (int offset = 0; offset < candidate[3].toInt(); ++offset) {
      const auto occupied = connection.execute(
          "INSERT INTO cart_slots(cart_id,service_day,slot,order_id) "
          "VALUES(?,?,?,?)",
          {cart, date, start + offset, QVariant(candidateId)});
      if (!occupied.ok)
        return occupied;
    }
    const auto waiting = connection.execute(
        "UPDATE waitlist SET status=CASE WHEN ?::boolean THEN 'confirming' "
        "ELSE 'promoted' END,confirm_deadline=CASE WHEN ?::boolean THEN "
        "LEAST(LOCALTIMESTAMP+interval '5 "
        "minutes',service_day+(?::int*30+15)*interval '1 minute') "
        "END,resolved_at=CASE WHEN NOT ?::boolean THEN LOCALTIMESTAMP "
        "END,skip_reason=NULL WHERE order_id=?",
        {confirm, confirm, start, confirm, QVariant(candidateId)});
    if (!waiting.ok)
      return waiting;
    candidateJson["cart"] = cart;
    candidateJson["state"] = "预约";
    jobs.append(candidateJson);
    O promotion{{"orderId", QString::number(candidateId)},
                {"slot", start},
                {"state", confirm ? "confirming" : "booked"},
                {"cartId", cart},
                {"revision", candidate[6].toInt() + 1}};
    promoted->append(promotion);
    const auto event = connection.execute(
        "INSERT INTO "
        "outbox(event_id,event_type,aggregate_type,aggregate_id,payload) "
        "VALUES(?, 'queue.promoted', 'order', ?, ?)",
        {QUuid::createUuid().toString(QUuid::WithoutBraces),
         QString::number(candidateId),
         QString::fromUtf8(
             compact({{"order", promotion},
                      {"userId", QString::number(candidateUser)}}))});
    if (!event.ok)
      return event;
  }
  PgResult result;
  result.ok = true;
  return result;
}
QDateTime serverTime(const QVariant &value, bool *ok) {
  auto text = value.toString();
  if (text.size() == 26)
    text.chop(3);
  auto time = QDateTime::fromString(
      text, text.size() == 19 ? QString("yyyy-MM-dd HH:mm:ss")
                              : QString("yyyy-MM-dd HH:mm:ss.zzz"));
  time.setTimeSpec(Qt::UTC);
  *ok = time.isValid();
  return time.addSecs(8 * 3600);
}
} // namespace

O BookingRequest::json() const {
  O obj{{"op", "book"},
        {"date", date},
        {"from", from},
        {"to", to},
        {"slot", slot},
        {"durationSlots", durationSlots},
        {"need", needHelper},
        {"preferredCart", extras["preferredCart"].toInt()},
        {"helperLimit", extras["helperLimit"].toInt(1)},
        {"note", extras["note"].toString()},
        {"confirm", extras["confirm"].toBool()},
        {"alternatives", extras["alternatives"].toArray()}};
  for (auto key : {"requiredCart", "requiredType"})
    if (extras[key].toInt())
      obj[key] = extras[key].toInt();
  return obj;
}

O OrderMutation::json() const {
  return {{"op", operation},
          {"id", QString::number(orderId)},
          {"phone", extras["phone"]},
          {"message", extras["message"]},
          {"stars", extras["stars"]},
          {"target", extras["target"]},
          {"status", extras["status"]},
          {"code", extras["code"]},
          {"revision", extras["revision"]}};
}

PgBookingRepository::PgBookingRepository(infrastructure::PgConfig config)
    : connection_(std::move(config)) {}

bool PgBookingRepository::open() {
  if (!connection_.open()) {
    error_ = connection_.lastError();
    return false;
  }
  error_.clear();
  return true;
}

QString PgBookingRepository::lastError() const {
  return error_.isEmpty() ? connection_.lastError() : error_;
}

BookingResult PgBookingRepository::authenticate(const AuthRequest &request) {
#ifndef MOVERELAY_WITH_AUTH
  Q_UNUSED(request)
  return failure(503, "认证支持未编译");
#else
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  const auto login = request.loginName.trimmed();
  const QStringList publicRoles{"student","volunteer","teacher","staff"};
  if (request.operation == "register") {
    const auto accountError = registration::accountError(login);
    if (!accountError.isEmpty())
      return failure(400, accountError);
    const auto passwordError = registration::passwordError(request.password);
    if (!passwordError.isEmpty())
      return failure(400, passwordError);
    if (!publicRoles.contains(request.role))
      return failure(400, "请选择学生、志愿者、教师或校内其他人员");
    auto display = request.displayName.trimmed();
    if (display.isEmpty())
      display = login;
    if (display.size() > 64)
      return failure(400, "显示名不能超过 64 个字符");
    for (const auto character : display)
      if (character.category() == QChar::Other_Control)
        return failure(400, "显示名包含无效控制字符");
    const auto hash = PasswordHasher::hash(request.password);
    if (hash.isEmpty())
      return failure(500, "无法生成密码哈希");
    PgTransaction transaction(connection_);
    if (!transaction.begin())
      return failure(503, transaction.lastError());
    const auto existing = connection_.execute(
        "SELECT id FROM users WHERE lower(login_name)=lower(?) FOR UPDATE",
        {login});
    if (!existing.ok)
      return databaseFailure(existing);
    if (!existing.rows.isEmpty())
      return failure(409, "该账号已注册，请直接登录");
    const auto inserted = connection_.execute(
        "INSERT INTO users(login_name,display_name,password_hash) "
        "VALUES(?,?,?) RETURNING id",
        {login, display, hash});
    if (!inserted.ok)
      return inserted.errorCode == 23505
                 ? failure(409, "该账号已注册，请直接登录")
                 : databaseFailure(inserted);
    const auto userId = inserted.insertId;
    const auto role = connection_.execute(
        "INSERT INTO user_roles(user_id,role_code) VALUES(?,?)",
        {QVariant(userId), request.role});
    if (!role.ok)
      return databaseFailure(role);
    const auto audit = connection_.execute(
        "INSERT INTO "
        "audit_log(actor_user_id,action,resource_type,resource_id,detail) "
        "VALUES(?, 'user.register', 'user', ?, ?)",
        {QVariant(userId), QString::number(userId),
         QString::fromUtf8(compact({{"role", request.role}}))});
    if (!audit.ok)
      return databaseFailure(audit);
    if (!transaction.commit())
      return failure(503, transaction.lastError());
    O response{{"userId", QString::number(userId)},
               {"displayName", display},
               {"roles", A{request.role}}};
    return {true, 201, {}, response};
  }
  if (request.operation == "login") {
    if (login.isEmpty() || !PasswordHasher::acceptable(request.password))
      return failure(401, "账号或密码错误");
    const auto user = connection_.execute(
        "SELECT id,display_name,password_hash,login_name FROM users WHERE "
        "lower(login_name)=lower(?) AND status='active'",
        {login});
    if (!user.ok)
      return databaseFailure(user);
    if (user.rows.isEmpty() ||
        !PasswordHasher::verify(request.password,
                                user.rows.first()[2].toString()))
      return failure(401, "账号或密码错误");
    const auto userId = user.rows.first()[0].toULongLong();
    const auto token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto tokenHash =
        QCryptographicHash::hash(token.toUtf8(), QCryptographicHash::Sha256)
            .toHex();
    PgTransaction transaction(connection_);
    if (!transaction.begin())
      return failure(503, transaction.lastError());
    const auto rolesResult = connection_.execute(
        "SELECT role_code FROM user_roles WHERE user_id=? ORDER BY role_code",
        {QVariant(userId)});
    if (!rolesResult.ok)
      return databaseFailure(rolesResult);
    A roles;
    for (const auto &row : rolesResult.rows)
      roles.append(row[0].toString());
    if (!publicRoles.contains(request.role) || !roles.contains(request.role))
      return failure(403, "登录身份与注册身份不一致，请选择注册时的身份");
    const auto sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto session = connection_.execute(
        "INSERT INTO sessions(id,user_id,token_hash,expires_at) "
        "VALUES(?,?,?,LOCALTIMESTAMP + INTERVAL '12 hours')",
        {sessionId, QVariant(userId), QString::fromLatin1(tokenHash)});
    if (!session.ok)
      return databaseFailure(session);
    const auto audit = connection_.execute(
        "INSERT INTO "
        "audit_log(actor_user_id,action,resource_type,resource_id,request_id) "
        "VALUES(?, 'session.login', 'session', ?, ?)",
        {QVariant(userId), sessionId, sessionId});
    if (!audit.ok)
      return databaseFailure(audit);
    const auto expiry = connection_.execute(
        "SELECT expires_at FROM sessions WHERE id=?", {sessionId});
    if (!expiry.ok || expiry.rows.size() != 1)
      return databaseFailure(expiry);
    if (!transaction.commit())
      return failure(503, transaction.lastError());
    return {true,
            201,
            {},
            {{"token", token},
             {"userId", QString::number(userId)},
             {"loginName",user.rows.first()[3].toString()},{"displayName", user.rows.first()[1].toString()},
             {"roles", roles},
             {"expiresAt", expiry.rows.first().first().toString()}}};
  }
  if (request.operation == "logout") {
    if (QUuid(request.token).isNull())
      return {true, 200, {}, {{"loggedOut", true}}};
    const auto tokenHash = QCryptographicHash::hash(request.token.toUtf8(),
                                                    QCryptographicHash::Sha256)
                               .toHex();
    PgTransaction transaction(connection_);
    if (!transaction.begin())
      return failure(503, transaction.lastError());
    const auto revoked =
        connection_.execute("UPDATE sessions SET revoked_at=LOCALTIMESTAMP "
                            "WHERE token_hash=? AND revoked_at IS NULL",
                            {QString::fromLatin1(tokenHash)});
    if (!revoked.ok)
      return databaseFailure(revoked);
    const auto owner =
        connection_.execute("SELECT user_id FROM sessions WHERE token_hash=?",
                            {QString::fromLatin1(tokenHash)});
    if (!owner.ok)
      return databaseFailure(owner);
    if (!owner.rows.isEmpty()) {
      const auto userId = owner.rows.first().first().toULongLong();
      const auto audit = connection_.execute(
          "INSERT INTO "
          "audit_log(actor_user_id,action,resource_type,resource_id) VALUES(?, "
          "'session.logout', 'session', ?)",
          {QVariant(userId),
           QUuid::createUuid().toString(QUuid::WithoutBraces)});
      if (!audit.ok)
        return databaseFailure(audit);
    }
    if (!transaction.commit())
      return failure(503, transaction.lastError());
    return {true, 200, {}, {{"loggedOut", true}}};
  }
  return failure(400, "不支持的认证操作");
#endif
}

BookingResult PgBookingRepository::book(const BookingRequest &request) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (!request.userId || request.idempotencyKey.isEmpty() ||
      request.idempotencyKey.size() > 80 || QUuid(request.requestId).isNull())
    return failure(400, "缺少有效的用户、requestId 或 Idempotency-Key");

  const auto payload = request.json();
  const auto payloadHash =
      QCryptographicHash::hash(compact(payload), QCryptographicHash::Sha256)
          .toHex();
  PgTransaction transaction(connection_);
  if (!transaction.begin())
    return failure(503, transaction.lastError());

  const auto carts = connection_.execute(
      "SELECT id FROM carts WHERE status='available' ORDER BY id FOR UPDATE");
  if (!carts.ok)
    return databaseFailure(carts);
  if (carts.rows.isEmpty())
    return failure(503, "当前没有可用车辆");
  QVector<int> availableCarts;
  for (const auto &row : carts.rows)
    availableCarts << row[0].toInt();

  const auto user = connection_.execute(
      "SELECT id FROM users WHERE id=? AND status='active' FOR UPDATE",
      {request.userId});
  if (!user.ok)
    return databaseFailure(user);
  if (user.rows.isEmpty())
    return failure(404, "用户不存在或已停用");

  const auto previous = connection_.execute(
      "SELECT payload_hash,response,status_code FROM idempotency WHERE "
      "actor_user_id=? AND idempotency_key=? FOR UPDATE",
      {request.userId, request.idempotencyKey});
  if (!previous.ok)
    return databaseFailure(previous);
  if (!previous.rows.isEmpty()) {
    const auto &row = previous.rows.first();
    if (row[0].toString() != QString::fromLatin1(payloadHash))
      return failure(409, "同一 Idempotency-Key 已用于其他载荷");
    const auto response =
        QJsonDocument::fromJson(row[1].toString().toUtf8()).object();
    if (response.isEmpty())
      return failure(500, "已保存的幂等结果无法读取");
    return {true, row[2].toInt(), {}, response};
  }

  const auto nowResult = connection_.execute(
      "SELECT to_char(LOCALTIMESTAMP,'YYYY-MM-DD HH24:MI:SS.MS')");
  if (!nowResult.ok || nowResult.rows.size() != 1)
    return databaseFailure(nowResult);
  bool timeOk = false;
  const auto now = serverTime(nowResult.rows.first().first(), &timeOk);
  if (!timeOk)
    return failure(500, "无法解析数据库时间");
  const auto validation = validateBooking(payload, now);
  if (!validation.isEmpty())
    return failure(400, validation);

  const auto conflict = connection_.execute(
      "SELECT order_id FROM user_slots WHERE user_id=? AND service_day=? AND "
      "slot>=? AND slot<? LIMIT 1 FOR UPDATE",
      {request.userId, request.date, request.slot,
       request.slot + request.durationSlots});
  if (!conflict.ok)
    return databaseFailure(conflict);
  if (!conflict.rows.isEmpty())
    return failure(409, "你在目标时段已有预约、候补或助搬安排");

  A jobs;
  const auto stored = loadJobs(connection_, request.date, &jobs);
  if (!stored.ok)
    return databaseFailure(stored);
  const int cart = choose(jobs, payload, -1, availableCarts);
  if (cart <= 0 && (request.extras["requiredCart"].toInt() ||
                    request.extras["requiredType"].toInt()))
    return failure(409, "所选车辆或车型在该时段已不可用，请更换车号或时间");
  const bool booked = cart > 0;
  const QString state = booked ? "booked" : "waitlisted";
  const auto inserted = connection_.execute(
      "INSERT INTO "
      "orders(user_id,cart_id,from_station_id,to_station_id,service_day,slot,"
      "duration_slots,state,need_helper) VALUES(?,?,?,?,?,?,?,?,?) RETURNING "
      "id",
      {request.userId, booked ? QVariant(cart) : QVariant(), request.from + 1,
       request.to + 1, request.date, request.slot, request.durationSlots, state,
       request.needHelper});
  if (!inserted.ok)
    return inserted.errorCode == 23505
               ? failure(409, "目标时段刚刚被其他请求占用")
               : databaseFailure(inserted);
  const auto orderId = inserted.insertId;
  int count = request.extras["helperLimit"].toInt(1);
  if (count < 1 || count > 8 || request.extras["note"].toString().size() > 160)
    return failure(400, "检查人数与备注");
  auto meta = connection_.execute(
      "UPDATE orders SET pickup_deadline=service_day + (slot*30+15)*interval "
      "'1 minute', helper_limit=?,meeting_note=?,confirm_required=? WHERE id=?",
      {count, request.extras["note"].toString(),
       request.extras["confirm"].toBool(), orderId});
  if (!meta.ok)
    return databaseFailure(meta);

  for (int offset = 0; offset < request.durationSlots; ++offset) {
    if (booked) {
      const auto occupied = connection_.execute(
          "INSERT INTO cart_slots(cart_id,service_day,slot,order_id) "
          "VALUES(?,?,?,?)",
          {cart, request.date, request.slot + offset, QVariant(orderId)});
      if (!occupied.ok)
        return occupied.errorCode == 23505
                   ? failure(409, "车辆占用冲突，预约已整体回滚")
                   : databaseFailure(occupied);
    }
    const auto personal =
        connection_.execute("INSERT INTO "
                            "user_slots(user_id,service_day,slot,order_id,"
                            "participation) VALUES(?,?,?,?, 'owner')",
                            {request.userId, request.date,
                             request.slot + offset, QVariant(orderId)});
    if (!personal.ok)
      return personal.errorCode == 23505
                 ? failure(409, "个人时间占用冲突，预约已整体回滚")
                 : databaseFailure(personal);
  }
  if (!booked) {
    const auto waiting = connection_.execute(
        "INSERT INTO "
        "waitlist(order_id,user_id,service_day,slot,duration_slots,status) "
        "VALUES(?,?,?,?,?,'waiting')",
        {QVariant(orderId), request.userId, request.date, request.slot,
         request.durationSlots});
    if (!waiting.ok)
      return databaseFailure(waiting);
  }

  if (!booked) {
    A slotsList = request.extras["alternatives"].toArray();
    for (auto n : slotsList)
      if (n.toInt(-1) <= request.slot || n.toInt() + request.durationSlots > daySlots)
        return failure(400, "替代时段须在原时段之后且不跨日");
    auto saved = connection_.execute(
        "UPDATE waitlist SET alternative_slots=? WHERE order_id=?",
        {QString::fromUtf8(
             QJsonDocument(slotsList).toJson(QJsonDocument::Compact)),
         orderId});
    if (!saved.ok)
      return databaseFailure(saved);
  }
  O response{{"orderId", QString::number(orderId)},
             {"state", state},
             {"date", request.date},
             {"cartId", booked ? cart : 0},
             {"revision", 1}};
  const auto eventId = QUuid::createUuid().toString(QUuid::WithoutBraces);
  const auto outbox = connection_.execute(
      "INSERT INTO "
      "outbox(event_id,event_type,aggregate_type,aggregate_id,payload) "
      "VALUES(?, 'order.updated', 'order', ?, ?)",
      {eventId, QString::number(orderId),
       QString::fromUtf8(
           compact({{"order", response},
                    {"userId", QString::number(request.userId)}}))});
  if (!outbox.ok)
    return databaseFailure(outbox);
  const auto audit = connection_.execute(
      "INSERT INTO "
      "audit_log(actor_user_id,action,resource_type,resource_id,request_id,"
      "detail) VALUES(?, 'order.create', 'order', ?, ?, ?)",
      {request.userId, QString::number(orderId), request.requestId,
       QString::fromUtf8(compact(response))});
  if (!audit.ok)
    return databaseFailure(audit);
  const auto idempotency = connection_.execute(
      "INSERT INTO "
      "idempotency(actor_user_id,idempotency_key,payload_hash,response,status_"
      "code) VALUES(?,?,?,?,201)",
      {request.userId, request.idempotencyKey, QString::fromLatin1(payloadHash),
       QString::fromUtf8(compact(response))});
  if (!idempotency.ok)
    return databaseFailure(idempotency);
  if (!transaction.commit())
    return failure(503, transaction.lastError());
  return {true, 201, {}, response};
}

BookingResult PgBookingRepository::reschedule(quint64 orderId,
                                              const BookingRequest &request) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (!orderId || !request.userId || request.idempotencyKey.isEmpty() ||
      request.idempotencyKey.size() > 80 || QUuid(request.requestId).isNull())
    return failure(400, "缺少有效的订单、用户、requestId 或 Idempotency-Key");
  auto payload = request.json();
  payload["op"] = "reschedule";
  payload["id"] = QString::number(orderId);
  const auto payloadHash =
      QCryptographicHash::hash(compact(payload), QCryptographicHash::Sha256)
          .toHex();
  PgTransaction transaction(connection_);
  if (!transaction.begin())
    return failure(503, transaction.lastError());
  const auto carts = connection_.execute(
      "SELECT id FROM carts WHERE status='available' ORDER BY id FOR UPDATE");
  if (!carts.ok)
    return databaseFailure(carts);
  QVector<int> availableCarts;
  for (const auto &row : carts.rows)
    availableCarts << row[0].toInt();
  const auto user = connection_.execute(
      "SELECT id FROM users WHERE id=? FOR UPDATE", {request.userId});
  if (!user.ok)
    return databaseFailure(user);
  if (user.rows.isEmpty())
    return failure(404, "用户不存在");
  const auto previous = connection_.execute(
      "SELECT payload_hash,response,status_code FROM idempotency WHERE "
      "actor_user_id=? AND idempotency_key=? FOR UPDATE",
      {request.userId, request.idempotencyKey});
  if (!previous.ok)
    return databaseFailure(previous);
  if (!previous.rows.isEmpty()) {
    const auto &row = previous.rows.first();
    if (row[0].toString() != QString::fromLatin1(payloadHash))
      return failure(409, "同一 Idempotency-Key 已用于其他载荷");
    const auto response =
        QJsonDocument::fromJson(row[1].toString().toUtf8()).object();
    if (response.isEmpty())
      return failure(500, "已保存的幂等结果无法读取");
    return {true, row[2].toInt(), {}, response};
  }
  const auto current =
      connection_.execute("SELECT "
                          "id,user_id,COALESCE(cart_id,0),from_station_id,to_"
                          "station_id,service_day,slot,duration_slots,state,"
                          "revision FROM orders WHERE id=? FOR UPDATE",
                          {QVariant(orderId)});
  if (!current.ok)
    return databaseFailure(current);
  if (current.rows.isEmpty())
    return failure(404, "订单不存在");
  const auto original = current.rows.first();
  if (original[1].toULongLong() != request.userId)
    return failure(403, "不能修改其他用户的订单");
  const auto oldState = original[8].toString();
  if (oldState != "booked" && oldState != "waitlisted")
    return failure(409, "当前订单状态不能改期");
  const auto nowResult = connection_.execute(
      "SELECT to_char(LOCALTIMESTAMP,'YYYY-MM-DD HH24:MI:SS.MS')");
  if (!nowResult.ok || nowResult.rows.size() != 1)
    return databaseFailure(nowResult);
  bool timeOk = false;
  const auto now = serverTime(nowResult.rows.first().first(), &timeOk);
  if (!timeOk)
    return failure(500, "无法解析数据库时间");
  const auto validation = validateBooking(request.json(), now);
  if (!validation.isEmpty())
    return failure(400, validation + "，原预约未修改");
  const auto conflict = connection_.execute(
      "SELECT order_id FROM user_slots WHERE user_id=? AND service_day=? AND "
      "slot>=? AND slot<? AND order_id<>? LIMIT 1 FOR UPDATE",
      {request.userId, request.date, request.slot,
       request.slot + request.durationSlots, QVariant(orderId)});
  if (!conflict.ok)
    return databaseFailure(conflict);
  if (!conflict.rows.isEmpty())
    return failure(409, "你在目标时段已有安排，原预约未修改");
  const auto helpers =
      connection_.execute("SELECT user_id FROM helpers WHERE order_id=? AND "
                          "state='joined' FOR UPDATE",
                          {QVariant(orderId)});
  if (!helpers.ok)
    return databaseFailure(helpers);
  for (const auto &helper : helpers.rows) {
    const auto helperConflict = connection_.execute(
        "SELECT order_id FROM user_slots WHERE user_id=? AND service_day=? AND "
        "slot>=? AND slot<? AND order_id<>? LIMIT 1 FOR UPDATE",
        {helper[0].toULongLong(), request.date, request.slot,
         request.slot + request.durationSlots, QVariant(orderId)});
    if (!helperConflict.ok)
      return databaseFailure(helperConflict);
    if (!helperConflict.rows.isEmpty())
      return failure(409, "助搬成员在目标时段已有安排，原预约未修改");
  }
  A jobs;
  const auto stored = loadJobs(connection_, request.date, &jobs);
  if (!stored.ok)
    return databaseFailure(stored);
  const int cart = choose(jobs, request.json(), int(orderId), availableCarts);
  if (cart <= 0 && (request.extras["requiredCart"].toInt() ||
                    request.extras["requiredType"].toInt()))
    return failure(409, "所选车辆或车型在该时段已不可用，请更换车号或时间");
  const bool booked = cart > 0;
  const QString newState = booked ? "booked" : "waitlisted";
  if (!booked && oldState == "booked")
    return failure(409, "改期无车，已保留原单");
  const int oldRevision = original[9].toInt();
  if (request.extras["revision"].toInt(oldRevision) != oldRevision)
    return failure(409, "请刷新订单");
  if(request.extras.contains("helperLimit")) {
    int limit=request.extras["helperLimit"].toInt();
    auto note=request.extras["note"].toString();
    if(limit<1 || limit>8 || note.size()>160) return failure(400,"请核对助搬人数和备注长度");
    if(helpers.rows.size()>(request.needHelper?limit:0))
      return failure(409,"已有成员加入，请先协调退出再减少人数。原预约已保留");
    auto options=connection_.execute("UPDATE orders SET need_helper=?,helper_limit=?,meeting_note=?,confirm_required=? WHERE id=?",
        {int(request.needHelper),limit,note,int(request.extras["confirm"].toBool()),orderId});
    if(!options.ok) return databaseFailure(options);
  }
  auto revoked=connection_.execute("DELETE FROM passes WHERE order_id=?",{orderId});
  if(!revoked.ok) return databaseFailure(revoked);
  auto refreshDeadline =
      connection_.execute("UPDATE orders SET pickup_deadline=?::date + "
                          "(?::int*30+15)*interval '1 minute' WHERE id=?",
                          {request.date, request.slot, orderId});
  if (!refreshDeadline.ok)
    return databaseFailure(refreshDeadline);
  if (oldState == "waitlisted") {
    A alt = request.extras["alternatives"].toArray();
    for (auto x : alt)
      if (x.toInt(-1) <= request.slot || x.toInt() + request.durationSlots > daySlots)
        return failure(400, "备选时段无效");
    auto saved = connection_.execute(
        "UPDATE waitlist SET alternative_slots=? WHERE order_id=?",
        {QString::fromUtf8(QJsonDocument(alt).toJson(QJsonDocument::Compact)),
         orderId});
    if (!saved.ok)
      return databaseFailure(saved);
  }
  const auto deletedCart = connection_.execute(
      "DELETE FROM cart_slots WHERE order_id=?", {QVariant(orderId)});
  if (!deletedCart.ok)
    return databaseFailure(deletedCart);
  const auto deletedPersonal = connection_.execute(
      "DELETE FROM user_slots WHERE order_id=?", {QVariant(orderId)});
  if (!deletedPersonal.ok)
    return databaseFailure(deletedPersonal);
  const auto updated = connection_.execute(
      "UPDATE orders SET "
      "cart_id=?,from_station_id=?,to_station_id=?,service_day=?,slot=?,"
      "duration_slots=?,state=?,revision=revision+1 WHERE id=? AND revision=? "
      "AND state=?",
      {booked ? QVariant(cart) : QVariant(), request.from + 1, request.to + 1,
       request.date, request.slot, request.durationSlots, newState,
       QVariant(orderId), oldRevision, oldState});
  if (!updated.ok)
    return databaseFailure(updated);
  if (updated.affectedRows != 1)
    return failure(409, "订单已被其他请求修改，原预约未修改");
  for (int offset = 0; offset < request.durationSlots; ++offset) {
    if (booked) {
      const auto occupied = connection_.execute(
          "INSERT INTO cart_slots(cart_id,service_day,slot,order_id) "
          "VALUES(?,?,?,?)",
          {cart, request.date, request.slot + offset, QVariant(orderId)});
      if (!occupied.ok)
        return occupied.errorCode == 23505
                   ? failure(409, "目标车辆占用冲突，改期已整体回滚")
                   : databaseFailure(occupied);
    }
    const auto personal =
        connection_.execute("INSERT INTO "
                            "user_slots(user_id,service_day,slot,order_id,"
                            "participation) VALUES(?,?,?,?, 'owner')",
                            {request.userId, request.date,
                             request.slot + offset, QVariant(orderId)});
    if (!personal.ok)
      return personal.errorCode == 23505
                 ? failure(409, "个人时间冲突，改期已整体回滚")
                 : databaseFailure(personal);
    for (const auto &helper : helpers.rows) {
      const auto assisted =
          connection_.execute("INSERT INTO "
                              "user_slots(user_id,service_day,slot,order_id,"
                              "participation) VALUES(?,?,?,?, 'helper')",
                              {helper[0].toULongLong(), request.date,
                               request.slot + offset, QVariant(orderId)});
      if (!assisted.ok)
        return assisted.errorCode == 23505
                   ? failure(409, "助搬时间冲突，改期已整体回滚")
                   : databaseFailure(assisted);
    }
  }
  if (oldState == "waitlisted") {
    const auto waiting = connection_.execute(
        booked ? "UPDATE waitlist SET "
                 "status='promoted',resolved_at=LOCALTIMESTAMP,skip_reason="
                 "NULL WHERE order_id=?"
               : "UPDATE waitlist SET "
                 "service_day=?,slot=?,duration_slots=?,status='waiting',"
                 "resolved_at=NULL,skip_reason=NULL WHERE order_id=?",
        booked ? QVariantList{QVariant(orderId)}
               : QVariantList{request.date, request.slot, request.durationSlots,
                              QVariant(orderId)});
    if (!waiting.ok)
      return databaseFailure(waiting);
  } else if (!booked) {
    const auto waiting = connection_.execute(
        "INSERT INTO "
        "waitlist(order_id,user_id,service_day,slot,duration_slots,status) "
        "VALUES(?,?,?,?,?,'waiting')",
        {QVariant(orderId), request.userId, request.date, request.slot,
         request.durationSlots});
    if (!waiting.ok)
      return databaseFailure(waiting);
  }
  A promoted;
  const bool released = oldState == "booked" && original[2].toInt() > 0 &&
                        (original[5].toString() != request.date ||
                         original[6].toInt() != request.slot ||
                         original[7].toInt() != request.durationSlots ||
                         original[2].toInt() != cart);
  if (released) {
    const auto promotion = promoteWaiting(
        connection_, original[5].toString(), original[6].toInt(),
        original[6].toInt() + original[7].toInt(), availableCarts, &promoted);
    if (!promotion.ok)
      return promotion.errorCode == 409 ? failure(409, promotion.error)
                                        : databaseFailure(promotion);
  }
  O response{{"orderId", QString::number(orderId)},
             {"state", newState},
             {"date", request.date},
             {"previousDate", original[5].toString()},
             {"cartId", booked ? cart : 0},
             {"revision", oldRevision + 1},
             {"promoted", promoted}};
  const auto event = connection_.execute(
      "INSERT INTO "
      "outbox(event_id,event_type,aggregate_type,aggregate_id,payload) "
      "VALUES(?, 'order.updated', 'order', ?, ?)",
      {QUuid::createUuid().toString(QUuid::WithoutBraces),
       QString::number(orderId),
       QString::fromUtf8(
           compact({{"order", response},
                    {"userId", QString::number(request.userId)}}))});
  if (!event.ok)
    return databaseFailure(event);
  const auto audit = connection_.execute(
      "INSERT INTO "
      "audit_log(actor_user_id,action,resource_type,resource_id,request_id,"
      "detail) VALUES(?, 'order.reschedule', 'order', ?, ?, ?)",
      {request.userId, QString::number(orderId), request.requestId,
       QString::fromUtf8(compact(response))});
  if (!audit.ok)
    return databaseFailure(audit);
  const auto idempotency = connection_.execute(
      "INSERT INTO "
      "idempotency(actor_user_id,idempotency_key,payload_hash,response,status_"
      "code) VALUES(?,?,?,?,200)",
      {request.userId, request.idempotencyKey, QString::fromLatin1(payloadHash),
       QString::fromUtf8(compact(response))});
  if (!idempotency.ok)
    return databaseFailure(idempotency);
  if (!transaction.commit())
    return failure(503, transaction.lastError());
  return {true, 200, {}, response};
}

BookingResult PgBookingRepository::cancel(const OrderMutation &request) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (!request.userId || !request.orderId || request.idempotencyKey.isEmpty() ||
      request.idempotencyKey.size() > 80 || QUuid(request.requestId).isNull())
    return failure(400, "缺少有效的用户、订单、requestId 或 Idempotency-Key");
  const auto payload = request.json();
  const auto payloadHash =
      QCryptographicHash::hash(compact(payload), QCryptographicHash::Sha256)
          .toHex();
  PgTransaction transaction(connection_);
  if (!transaction.begin())
    return failure(503, transaction.lastError());
  const auto carts = connection_.execute(
      "SELECT id FROM carts WHERE status='available' ORDER BY id FOR UPDATE");
  if (!carts.ok)
    return databaseFailure(carts);
  QVector<int> availableCarts;
  for (const auto &row : carts.rows)
    availableCarts << row[0].toInt();
  const auto user = connection_.execute(
      "SELECT id FROM users WHERE id=? FOR UPDATE", {request.userId});
  if (!user.ok)
    return databaseFailure(user);
  if (user.rows.isEmpty())
    return failure(404, "用户不存在");
  const auto previous = connection_.execute(
      "SELECT payload_hash,response,status_code FROM idempotency WHERE "
      "actor_user_id=? AND idempotency_key=? FOR UPDATE",
      {request.userId, request.idempotencyKey});
  if (!previous.ok)
    return databaseFailure(previous);
  if (!previous.rows.isEmpty()) {
    const auto &row = previous.rows.first();
    if (row[0].toString() != QString::fromLatin1(payloadHash))
      return failure(409, "同一 Idempotency-Key 已用于其他载荷");
    const auto response =
        QJsonDocument::fromJson(row[1].toString().toUtf8()).object();
    if (response.isEmpty())
      return failure(500, "已保存的幂等结果无法读取");
    return {true, row[2].toInt(), {}, response};
  }

  const auto current = connection_.execute(
      "SELECT "
      "id,user_id,COALESCE(cart_id,0),service_day,slot,duration_slots,state,"
      "revision FROM orders WHERE id=? FOR UPDATE",
      {QVariant(request.orderId)});
  if (!current.ok)
    return databaseFailure(current);
  if (current.rows.isEmpty())
    return failure(404, "订单不存在");
  const auto order = current.rows.first();
  if (order[1].toULongLong() != request.userId)
    return failure(403, "不能取消其他用户的订单");
  const QString oldState = order[6].toString();
  if (oldState != "booked" && oldState != "waitlisted" &&
      oldState != "confirming")
    return failure(409, "当前订单状态不能取消");
  const int oldRevision = order[7].toInt();
  if (request.extras["revision"].toInt(oldRevision) != oldRevision)
    return failure(409, "订单已更新");
  if (request.expiry && oldState == "booked") {
    auto debit = connection_.execute(
        "INSERT INTO "
        "credit_ledger(user_id,order_id,biz_type,biz_key,delta,rule_code,"
        "reason) VALUES(?,?,'miss',?,-2,'M1','逾期未取')",
        {request.userId, request.orderId, QString::number(request.orderId)});
    if (!debit.ok)
      return databaseFailure(debit);
  }
  if (request.expiry) {
    auto due = connection_.execute(
        "SELECT 1 FROM orders o LEFT JOIN waitlist w ON w.order_id=o.id WHERE "
        "o.id=? AND (CASE WHEN o.state='confirming' THEN w.confirm_deadline "
        "ELSE o.pickup_deadline END)<=LOCALTIMESTAMP FOR UPDATE OF o",
        {request.orderId});
    if (!due.ok || due.rows.empty())
      return failure(409, "未到截止时间");
  }
  const auto deletedCart = connection_.execute(
      "DELETE FROM cart_slots WHERE order_id=?", {QVariant(request.orderId)});
  if (!deletedCart.ok)
    return databaseFailure(deletedCart);
  const auto deletedPersonal = connection_.execute(
      "DELETE FROM user_slots WHERE order_id=?", {QVariant(request.orderId)});
  if (!deletedPersonal.ok)
    return databaseFailure(deletedPersonal);
  const auto updated = connection_.execute(
      "UPDATE orders SET state=CASE WHEN ?::boolean THEN 'expired' ELSE "
      "'cancelled' "
      "END,cart_id=NULL,revision=revision+1,cancelled_at=LOCALTIMESTAMP WHERE "
      "id=? AND revision=? AND state=?",
      {request.expiry, QVariant(request.orderId), oldRevision, oldState});
  if (!updated.ok)
    return databaseFailure(updated);
  if (updated.affectedRows != 1)
    return failure(409, "订单已被其他请求修改");
  const auto helpers = connection_.execute(
      "UPDATE helpers SET state='left',phone=NULL,left_at=LOCALTIMESTAMP WHERE order_id=? "
      "AND state='joined'",
      {QVariant(request.orderId)});
  if (!helpers.ok)
    return databaseFailure(helpers);
  if (oldState == "waitlisted" || oldState == "confirming") {
    const auto waiting = connection_.execute(
        "UPDATE waitlist SET status=CASE WHEN ?::boolean THEN 'expired' ELSE "
        "'cancelled' END,resolved_at=LOCALTIMESTAMP WHERE order_id=?",
        {request.expiry, QVariant(request.orderId)});
    if (!waiting.ok)
      return databaseFailure(waiting);
  }

  A promoted;
  auto writeEvent = [&](const QString &type, quint64 aggregateId,
                        const O &eventPayload) {
    return connection_.execute(
        "INSERT INTO "
        "outbox(event_id,event_type,aggregate_type,aggregate_id,payload) "
        "VALUES(?, ?, 'order', ?, ?)",
        {QUuid::createUuid().toString(QUuid::WithoutBraces), type,
         QString::number(aggregateId),
         QString::fromUtf8(compact(eventPayload))});
  };
  if (oldState == "booked" || oldState == "confirming") {
    const auto promotion = promoteWaiting(
        connection_, order[3].toString(), order[4].toInt(),
        order[4].toInt() + order[5].toInt(), availableCarts, &promoted);
    if (!promotion.ok)
      return promotion.errorCode == 409 ? failure(409, promotion.error)
                                        : databaseFailure(promotion);
  }

  O response{{"orderId", QString::number(request.orderId)},
             {"state", request.expiry ? "expired" : "cancelled"},
             {"date", order[3].toString()},
             {"releasedCart",order[2].toInt()},
             {"revision", oldRevision + 1},
             {"promoted", promoted}};
  const auto event = writeEvent(
      request.expiry ? "order.expired" : "order.updated", request.orderId,
      {{"order", response}, {"userId", QString::number(request.userId)}});
  if (!event.ok)
    return databaseFailure(event);
  const auto audit = connection_.execute(
      "INSERT INTO "
      "audit_log(actor_user_id,action,resource_type,resource_id,request_id,"
      "detail) VALUES(?, 'order.cancel', 'order', ?, ?, ?)",
      {request.userId, QString::number(request.orderId), request.requestId,
       QString::fromUtf8(compact(response))});
  if (!audit.ok)
    return databaseFailure(audit);
  const auto idempotency = connection_.execute(
      "INSERT INTO "
      "idempotency(actor_user_id,idempotency_key,payload_hash,response,status_"
      "code) VALUES(?,?,?,?,200)",
      {request.userId, request.idempotencyKey, QString::fromLatin1(payloadHash),
       QString::fromUtf8(compact(response))});
  if (!idempotency.ok)
    return databaseFailure(idempotency);
  if (!transaction.commit())
    return failure(503, transaction.lastError());
  return {true, 200, {}, response};
}

BookingResult PgBookingRepository::mutate(const OrderMutation &request) {
  static const QSet<QString> supported{
      "pickup",  "return", "help",    "leave",   "confirm", "withdraw",
      "recruit", "rate",   "handoff", "message", "read",    "device",
      "report",  "appeal", "resolve", "pass",    "history"};
  if (!supported.contains(request.operation))
    return failure(400, "不支持的订单操作");
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (!request.userId || !request.orderId || request.idempotencyKey.isEmpty() ||
      request.idempotencyKey.size() > 80 || QUuid(request.requestId).isNull())
    return failure(400, "缺少有效的用户、订单、requestId 或 Idempotency-Key");
  const auto payloadHash = QCryptographicHash::hash(compact(request.json()),
                                                    QCryptographicHash::Sha256)
                               .toHex();
  PgTransaction transaction(connection_);
  if (!transaction.begin())
    return failure(503, transaction.lastError());
  const auto carts =
      connection_.execute("SELECT id FROM carts ORDER BY id FOR UPDATE");
  if (!carts.ok)
    return databaseFailure(carts);
  const auto user = connection_.execute(
      "SELECT id FROM users WHERE id=? FOR UPDATE", {request.userId});
  if (!user.ok)
    return databaseFailure(user);
  if (user.rows.isEmpty())
    return failure(404, "用户不存在");
  const auto previous = connection_.execute(
      "SELECT payload_hash,response,status_code FROM idempotency WHERE "
      "actor_user_id=? AND idempotency_key=? FOR UPDATE",
      {request.userId, request.idempotencyKey});
  if (!previous.ok)
    return databaseFailure(previous);
  if (!previous.rows.isEmpty()) {
    const auto &row = previous.rows.first();
    if (row[0].toString() != QString::fromLatin1(payloadHash))
      return failure(409, "同一 Idempotency-Key 已用于其他载荷");
    const auto response =
        QJsonDocument::fromJson(row[1].toString().toUtf8()).object();
    if (response.isEmpty())
      return failure(500, "已保存的幂等结果无法读取");
    return {true, row[2].toInt(), {}, response};
  }
  if (request.operation == "resolve" || request.operation == "appeal" ||
      request.operation == "report") {
    auto id = request.orderId;
    auto op = request.operation;
    auto text = request.extras["message"].toString().trimmed();
    if (op == "resolve") {
      auto ticket = connection_.execute(
          "SELECT t.actor,t.kind,t.ref_id FROM tickets t JOIN user_roles r ON "
          "r.user_id=? AND r.role_code='admin' WHERE t.id=? AND "
          "t.status='open' FOR UPDATE",
          {request.userId, id});
      if (!ticket.ok || ticket.rows.empty())
        return failure(403, "无权限或工单已关闭");
      auto t = ticket.rows.first();
      bool accept = request.extras["status"] == "accepted";
      if (accept && t[1] == "appeal") {
        auto z = connection_.execute(
            "INSERT INTO "
            "credit_ledger(user_id,order_id,biz_type,biz_key,delta,rule_code,"
            "reason,reference_ledger_id) SELECT "
            "user_id,order_id,'reverse',CAST(id AS "
            "text),-delta,'FIX','申诉冲正',id FROM credit_ledger WHERE "
            "user_id=? AND order_id=? AND biz_type='miss'",
            {t[0], t[2]});
        if (!z.ok || !z.affectedRows)
          return failure(409, "无可冲正记录");
      }
      auto z = connection_.execute("UPDATE tickets SET status=? WHERE id=?",
                                   {accept ? "accepted" : "rejected", id});
      if (!z.ok)
        return databaseFailure(z);
      z = connection_.execute(
          "INSERT INTO notifications(user_id,event_type,payload) "
          "VALUES(?,'ticket.closed',jsonb_build_object('id',?::bigint,'"
          "accepted',?::boolean))",
          {t[0], id, accept});
      if (!z.ok)
        return databaseFailure(z);
    } else {
      if (text.isEmpty() || text.size() > 240)
        return failure(400, "请说明原因（1–240 字）");
      auto permitted =
          op == "appeal"
              ? connection_.execute(
                    "SELECT id FROM credit_ledger WHERE user_id=? AND "
                    "order_id=? AND biz_type='miss' AND NOT EXISTS (SELECT 1 "
                    "FROM tickets WHERE actor=? AND ref_id=? AND kind='appeal' "
                    "AND status IN ('open','accepted'))",
                    {request.userId, id, request.userId, id})
              : connection_.execute("SELECT id FROM carts WHERE id=?", {id});
      if (!permitted.ok || permitted.rows.empty())
        return failure(404, op == "appeal"
                                ? "该预约没有可申诉的逾期扣分，或已有申诉"
                                : "找不到该车辆");
      auto z = connection_.execute(
          "INSERT INTO tickets(actor,kind,ref_id,description) VALUES(?,?,?,?) "
          "RETURNING id",
          {request.userId, op, id, text});
      if (!z.ok)
        return databaseFailure(z);
      id = z.insertId;
    }
    auto audit = connection_.execute(
        "INSERT INTO "
        "audit_log(actor_user_id,action,resource_type,resource_id,request_id) "
        "VALUES(?,?,'ticket',?,?)",
        {request.userId, op, QString::number(id), request.requestId});
    if (!audit.ok)
      return databaseFailure(audit);
    O done{{"ticket", QString::number(id)}};
    auto saved = connection_.execute(
        "INSERT INTO "
        "idempotency(actor_user_id,idempotency_key,payload_hash,response,"
        "status_code) VALUES(?,?,?,?,200)",
        {request.userId, request.idempotencyKey,
         QString::fromLatin1(payloadHash), QString::fromUtf8(compact(done))});
    if (!saved.ok || !transaction.commit())
      return failure(503, "工单保存失败");
    return {true, 200, {}, done};
  }
  if (request.operation == "device" || request.operation == "read") {
    if (request.operation == "read") {
      auto mark = connection_.execute(
          "UPDATE notifications SET read_at=LOCALTIMESTAMP "
          "WHERE user_id=? AND (id=? OR (?::boolean AND id<?))",
          {request.userId, request.orderId, !request.extras["single"].toBool(),
           request.orderId});
      if (!mark.ok)
        return databaseFailure(mark);
    } else {
      auto admin = connection_.execute(
          "SELECT 1 FROM user_roles WHERE user_id=? AND role_code='admin'",
          {request.userId});
      if (!admin.ok || admin.rows.empty())
        return failure(403, "需要管理员权限");
      auto status = request.extras["status"].toString();
      if (!QStringList{"available", "inspection", "repair", "disabled"}
               .contains(status))
        return failure(400, "车辆状态无效");
      auto impacted = connection_.execute(
          "SELECT id FROM orders WHERE cart_id=? AND state IN "
          "('booked','confirming','picked_up') FOR UPDATE",
          {request.orderId});
      if (!impacted.ok)
        return databaseFailure(impacted);
      if (!impacted.rows.empty() && status != "available") {
        QStringList ids;
        for (auto v : impacted.rows)
          ids << v[0].toString();
        return failure(409, "请先处理订单 " + ids.join(", "));
      }
      auto z = connection_.execute(
          "UPDATE carts SET status=?,revision=revision+1 WHERE id=?",
          {status, request.orderId});
      if (!z.ok || !z.affectedRows)
        return failure(404, "车辆不存在");
      z = connection_.execute("INSERT INTO "
                              "audit_log(actor_user_id,action,resource_type,"
                              "resource_id,request_id,detail) "
                              "VALUES(?,'cart.update','cart',?,?,jsonb_build_"
                              "object('status',?::text))",
                              {request.userId, QString::number(request.orderId),
                               request.requestId, status});
      if (!z.ok)
        return databaseFailure(z);
    }
    if (!transaction.commit())
      return failure(503, transaction.lastError());
    return {true, 200, {}, {{"ok", true}}};
  }
  const auto current = connection_.execute(
      "SELECT "
      "o.id,o.user_id,COALESCE(o.cart_id,0),o.service_day,o.slot,o.duration_"
      "slots,o.state,o.need_helper,o.revision,COALESCE(c.status,'') FROM "
      "orders o LEFT JOIN carts c ON c.id=o.cart_id WHERE o.id=? FOR UPDATE OF "
      "o",
      {QVariant(request.orderId)});
  if (!current.ok)
    return databaseFailure(current);
  if (current.rows.isEmpty())
    return failure(404, "订单不存在");
  const auto order = current.rows.first();
  const auto oldState = order[6].toString();
  const auto owner = order[1].toULongLong();
  const int revision = order[8].toInt();
  QString newState = oldState;
  if (request.extras["revision"].toInt(revision) != revision)
    return failure(409, "订单版本已变，请刷新");
  if (request.operation == "history") {
    auto messages = connection_.execute(
        "SELECT sequence,sender_user_id,body FROM messages WHERE order_id=? "
        "AND sequence<? AND (?=? OR EXISTS(SELECT 1 FROM helpers h WHERE "
        "h.user_id=? AND h.order_id=? AND h.state='joined')) ORDER BY sequence "
        "DESC LIMIT 40",
        {request.orderId, request.extras["before"].toInt(INT_MAX), owner,
         request.userId, request.userId, request.orderId});
    if (!messages.ok)
      return databaseFailure(messages);
    A rows;
    for (auto v : messages.rows)
      rows.append(A{v[0].toInt(), v[1].toString(), v[2].toString()});
    return {true, 200, {}, {{"messages", rows}}};
  }
  if (request.operation == "pass") {
    if (owner != request.userId ||
        (oldState != "booked" && oldState != "picked_up"))
      return failure(403, "请检查订单状态与归属");
    // The order row is locked. Recreate the active code without storing plaintext.
    static const QByteArray key = [] {
      auto k=qgetenv("MOVERELAY_PASS_KEY");
      return k.isEmpty()?QUuid::createUuid().toRfc4122()+QUuid::createUuid().toRfc4122():k;
    }();
    QString op=oldState=="booked"?"pickup":"return";
    auto times=connection_.execute(
        "SELECT to_char(expires,'YYYY-MM-DD HH24:MI:SS.US'),code_hash,"
        "ceil(extract(epoch from expires-LOCALTIMESTAMP))::int "
        "FROM passes WHERE order_id=? AND op=? AND expires>LOCALTIMESTAMP",
        {request.orderId,op});
    if(!times.ok) return databaseFailure(times);
    auto issue=[&](QString expires) {
      auto input=QString("MoveRelay/pass/%1/%2/%3/%4").arg(owner).arg(request.orderId).arg(op,expires);
      return QString::fromLatin1(QMessageAuthenticationCode::hash(input.toUtf8(),key,QCryptographicHash::Sha256).toHex().left(12));
    };
    if(!times.rows.isEmpty()) {
      auto row=times.rows.first();
      auto code=issue(row[0].toString());
      if(QCryptographicHash::hash(code.toUtf8(),QCryptographicHash::Sha256).toHex()==row[1].toByteArray()) {
        if(!transaction.commit()) return failure(503,"读取取还码失败");
        return {true,200,{},{{"code",code},{"remaining",row[2].toInt()},{"op",op}}};
      }
    }
    auto next=connection_.execute("SELECT to_char(LOCALTIMESTAMP+interval '2 minutes','YYYY-MM-DD HH24:MI:SS.US')");
    if(!next.ok || next.rows.isEmpty()) return failure(503,"读取时间失败");
    auto expires=next.rows.first()[0].toString();
    auto code=issue(expires);
    auto pass=connection_.execute(
        "INSERT INTO passes(order_id,op,code_hash,expires) VALUES(?,?,encode(sha256(convert_to(?,'UTF8')),'hex'),?::timestamp) "
        "ON CONFLICT(order_id) DO UPDATE SET op=excluded.op,code_hash=excluded.code_hash,expires=excluded.expires",
        {request.orderId,op,code,expires});
    if(!pass.ok || !transaction.commit()) return failure(503,"生成失败");
    return {true,200,{},{{"code",code},{"remaining",120},{"op",op}}};
  }
  if (request.operation == "confirm") {
    if (owner != request.userId || oldState != "confirming" ||
        request.extras["revision"].toInt() != revision)
      return failure(409, "无法确认，请刷新订单");
    auto accepted = connection_.execute(
        "UPDATE waitlist SET status='promoted',resolved_at=LOCALTIMESTAMP "
        "WHERE order_id=? AND status='confirming' AND "
        "confirm_deadline>LOCALTIMESTAMP",
        {request.orderId});
    if (!accepted.ok || !accepted.affectedRows)
      return failure(409, "确认已超时");
    newState = "booked";
  } else if (request.operation == "withdraw" ||
             request.operation == "recruit") {
    if (owner != request.userId)
      return failure(403, "只有订单发起人可更改招募");
    if (oldState != "booked")
      return failure(409, "仅未取车的已分配订单可修改招募");
    auto changed = connection_.execute(
        "UPDATE orders SET need_helper=? WHERE id=? AND NOT EXISTS(SELECT 1 "
        "FROM helpers WHERE order_id=? AND state='joined')",
        {request.operation == "recruit", request.orderId, request.orderId});
    if (!changed.ok)
      return databaseFailure(changed);
    if (!changed.affectedRows)
      return failure(409, "请检查招募状态，已有成员时需对方先退出");
  } else if (request.operation == "handoff") {
    if (owner != request.userId || oldState != "picked_up")
      return failure(403, "仅取车后可核实交接");
    auto result = connection_.execute(
        "INSERT INTO handoffs(order_id,previous_id) SELECT b.id,a.id FROM "
        "orders a JOIN orders b ON a.service_day=b.service_day AND "
        "a.cart_id=b.cart_id AND a.slot+a.duration_slots=b.slot AND "
        "a.to_station_id=b.from_station_id WHERE b.id=? AND "
        "a.state='completed'",
        {request.orderId});
    if (!result.ok || result.affectedRows != 1)
      return failure(409, "无匹配的已完成前序车次或已经核实");
  } else if (request.operation == "message" || request.operation == "rate") {
    auto members =
        connection_.execute("SELECT user_id FROM helpers WHERE order_id=? AND "
                            "state IN ('joined','completed')",
                            {request.orderId});
    if (!members.ok)
      return databaseFailure(members);
    QSet<quint64> ids{owner};
    for (auto r : members.rows)
      ids.insert(r[0].toULongLong());
    if (!ids.contains(request.userId))
      return failure(403, "仅订单成员可用");
    if (request.operation == "message") {
      auto msg = request.extras["message"].toString().trimmed();
      if (msg.isEmpty() || msg.size() > 500)
        return failure(400, "消息长度为1至500字");
      auto z = connection_.execute("INSERT INTO "
                                   "messages(order_id,sender_user_id,sequence,"
                                   "client_key,body) VALUES(?,?,?,?,?)",
                                   {request.orderId, request.userId, revision,
                                    request.idempotencyKey, msg});
      if (!z.ok)
        return databaseFailure(z);
    } else {
      auto target = request.extras["target"].toVariant().toULongLong();
      int stars = request.extras["stars"].toInt();
      if (oldState != "completed" || !ids.contains(target) ||
          target == request.userId ||
          (owner != target && owner != request.userId) || stars < 1 ||
          stars > 5)
        return failure(409, "仅完成后可双方互评");
      auto z =
          connection_.execute("INSERT INTO ratings VALUES(?,?,?,?)",
                              {request.orderId, request.userId, target, stars});
      if (!z.ok)
        return failure(409, "评价已提交或不可用");
    }
  } else if (request.operation == "pickup" || request.operation == "return") {
    if (owner != request.userId)
      return failure(403, "不能操作其他用户的订单");
    if (request.extras.contains("code") ||
        qEnvironmentVariableIntValue("MOVERELAY_REQUIRE_CODE") == 1) {
      auto burned = connection_.execute(
          "DELETE FROM passes WHERE order_id=? AND op=? AND "
          "expires>LOCALTIMESTAMP AND "
          "code_hash=encode(sha256(convert_to(?,'UTF8')),'hex')",
          {request.orderId, request.operation,
           request.extras["code"].toString()});
      if (!burned.ok || burned.affectedRows != 1)
        return failure(409, "取还码错误、已使用或已过期");
    }
    if (request.operation == "pickup") {
      if (oldState != "booked")
        return failure(409, "只有已分配且未取车的订单可以取车");
      {
        auto allowed = connection_.execute(
            "SELECT 1 FROM orders WHERE id=? AND LOCALTIMESTAMP BETWEEN "
            "pickup_deadline-interval '25 minutes' AND pickup_deadline",
            {request.orderId});
        if (!allowed.ok || allowed.rows.empty())
          return failure(409, "请在开始前10分钟至开始后15分钟内取车");
      }
      if (order[9].toString() != "available")
        return failure(409, "车辆当前不可取，请等待换车或通知");
      const auto active =
          connection_.execute("SELECT id FROM orders WHERE cart_id=? AND "
                              "state='picked_up' AND id<>? LIMIT 1 FOR UPDATE",
                              {order[2].toInt(), QVariant(request.orderId)});
      if (!active.ok)
        return databaseFailure(active);
      if (!active.rows.isEmpty()) {
        // Never silently switch a pickup to another vehicle.
        return failure(
            409, "上一位用户尚未还车，已保留原预约。请稍后再试或联系管理员。");
      }
      newState = "picked_up";
    } else {
      if (oldState != "picked_up")
        return failure(409, "只有搬运中的订单可以归还");
      newState = "completed";
    }
  } else if (request.operation == "help") {
    if (owner == request.userId)
      return failure(403, "不能给自己的订单接助搬");
    if (oldState != "booked" || order[7].toInt() == 0)
      return failure(409, "该订单当前不需要助搬");
    const auto allowed =
        connection_.execute("SELECT role_code FROM user_roles WHERE user_id=? "
                            "AND role_code IN ('student','volunteer','teacher','staff') LIMIT 1",
                            {request.userId});
    if (!allowed.ok)
      return databaseFailure(allowed);
    if (allowed.rows.isEmpty())
      return failure(403, "当前角色不能接助搬");
    const auto helper =
        connection_.execute("SELECT user_id FROM helpers WHERE order_id=? AND "
                            "state='joined' FOR UPDATE",
                            {QVariant(request.orderId)});
    if (!helper.ok)
      return databaseFailure(helper);
    auto capacity = connection_.execute(
        "SELECT helper_limit FROM orders WHERE id=?", {request.orderId});
    if (!capacity.ok || capacity.rows.empty() ||
        helper.rows.size() >= capacity.rows.first()[0].toInt())
      return failure(409, "助搬人数已满");
    const auto conflict = connection_.execute(
        "SELECT order_id FROM user_slots WHERE user_id=? AND service_day=? AND "
        "slot>=? AND slot<? LIMIT 1 FOR UPDATE",
        {request.userId, order[3].toString(), order[4].toInt(),
         order[4].toInt() + order[5].toInt()});
    if (!conflict.ok)
      return databaseFailure(conflict);
    if (!conflict.rows.isEmpty())
      return failure(409, "你在该订单时段已有安排");
    const auto phone = request.extras["phone"].toString();
    if (!validMobile(phone)) return failure(400,"手机号格式不正确，请填写 11 位中国大陆手机号");
    const auto joined = connection_.execute(
        "INSERT INTO helpers(order_id,user_id,state,phone) VALUES(?,?,'joined',?) ON "
        "CONFLICT(order_id,user_id) DO UPDATE SET "
        "state='joined',phone=EXCLUDED.phone,left_at=NULL,joined_at=LOCALTIMESTAMP",
        {QVariant(request.orderId), request.userId,phone});
    if (!joined.ok)
      return joined.errorCode == 23505 ? failure(409, "不能重复加入助搬")
                                       : databaseFailure(joined);
    for (int offset = 0; offset < order[5].toInt(); ++offset) {
      const auto personal = connection_.execute(
          "INSERT INTO "
          "user_slots(user_id,service_day,slot,order_id,participation) "
          "VALUES(?,?,?,?, 'helper')",
          {request.userId, order[3].toString(), order[4].toInt() + offset,
           QVariant(request.orderId)});
      if (!personal.ok)
        return personal.errorCode == 23505
                   ? failure(409, "个人时间冲突，助搬已整体回滚")
                   : databaseFailure(personal);
    }
  } else {
    if (oldState != "booked")
      return failure(409, "搬运开始后不能退出助搬");
    const auto helper =
        connection_.execute("SELECT id FROM helpers WHERE order_id=? AND "
                            "user_id=? AND state='joined' FOR UPDATE",
                            {QVariant(request.orderId), request.userId});
    if (!helper.ok)
      return databaseFailure(helper);
    if (helper.rows.isEmpty())
      return failure(409, "你尚未加入该订单的助搬");
    const auto left = connection_.execute(
        "UPDATE helpers SET state='left',phone=NULL,left_at=LOCALTIMESTAMP WHERE "
        "order_id=? AND user_id=? AND state='joined'",
        {QVariant(request.orderId), request.userId});
    if (!left.ok)
      return databaseFailure(left);
    const auto personal =
        connection_.execute("DELETE FROM user_slots WHERE order_id=? AND "
                            "user_id=? AND participation='helper'",
                            {QVariant(request.orderId), request.userId});
    if (!personal.ok)
      return databaseFailure(personal);
  }
  const auto updated = connection_.execute(
      "UPDATE orders SET state=?,revision=revision+1,completed_at=CASE WHEN "
      "?='completed' THEN LOCALTIMESTAMP ELSE completed_at END WHERE id=? AND "
      "revision=? AND state=?",
      {newState, newState, QVariant(request.orderId), revision, oldState});
  if (!updated.ok)
    return databaseFailure(updated);
  if (updated.affectedRows != 1)
    return failure(409, "订单已被其他请求修改");
  O response{{"orderId", QString::number(request.orderId)},
             {"operation", request.operation},
             {"state", newState},
             {"date", order[3].toString()},
             {"revision", revision + 1}};
  if (request.operation == "help" || request.operation == "leave")
    response["helperId"] = QString::number(request.userId);
  if (request.operation == "return") {
    auto freed = connection_.execute(
        "DELETE FROM cart_slots WHERE order_id=? AND (service_day+time "
        "'08:00'+slot*interval '30 minutes') > (CURRENT_TIMESTAMP AT TIME ZONE "
        "'Asia/Shanghai')",
        {request.orderId});
    if (!freed.ok)
      return databaseFailure(freed);
    auto released = connection_.execute(
        "DELETE FROM user_slots WHERE order_id=? AND (service_day+time "
        "'08:00'+slot*interval '30 minutes') > (CURRENT_TIMESTAMP AT TIME ZONE "
        "'Asia/Shanghai')",
        {request.orderId});
    if (!released.ok)
      return databaseFailure(released);
    auto moved =
        connection_.execute("UPDATE carts c SET station_id=o.to_station_id "
                            "FROM orders o WHERE c.id=o.cart_id AND o.id=?",
                            {request.orderId});
    if (!moved.ok)
      return databaseFailure(moved);
    auto z = connection_.execute(
        "INSERT INTO "
        "credit_ledger(user_id,order_id,biz_type,biz_key,delta,rule_code,"
        "reason) SELECT user_id,id,'return',CAST(id AS text),2,'R1','按单归还' "
        "FROM orders WHERE id=? UNION ALL SELECT "
        "user_id,order_id,'help',CAST(order_id AS text),5,'H1','完成助搬' FROM "
        "helpers WHERE order_id=? AND state='joined'",
        {request.orderId, request.orderId});
    if (!z.ok)
      return databaseFailure(z);
  }
  if (request.operation == "message")
    response["helperId"] = QString::number(request.userId);
  auto participants = connection_.execute(
      "SELECT user_id FROM helpers WHERE order_id=? AND state='joined'",
      {request.orderId});
  A audience;
  for (auto r : participants.rows)
    audience.append(r[0].toString());
  response["participants"] = audience;
  const QString eventType = request.operation == "message" ? "chat.message"
                            : request.operation == "help"  ? "helper.joined"
                                                           : "order.updated";
  const auto event = connection_.execute(
      "INSERT INTO "
      "outbox(event_id,event_type,aggregate_type,aggregate_id,payload) "
      "VALUES(?, ?, 'order', ?, ?)",
      {QUuid::createUuid().toString(QUuid::WithoutBraces), eventType,
       QString::number(request.orderId), QString::fromUtf8(compact(response))});
  if (!event.ok)
    return databaseFailure(event);
  const auto audit = connection_.execute(
      "INSERT INTO "
      "audit_log(actor_user_id,action,resource_type,resource_id,request_id,"
      "detail) VALUES(?, ?, 'order', ?, ?, ?)",
      {request.userId, "order." + request.operation,
       QString::number(request.orderId), request.requestId,
       QString::fromUtf8(compact(response))});
  if (!audit.ok)
    return databaseFailure(audit);
  const auto idempotency = connection_.execute(
      "INSERT INTO "
      "idempotency(actor_user_id,idempotency_key,payload_hash,response,status_"
      "code) VALUES(?,?,?,?,200)",
      {request.userId, request.idempotencyKey, QString::fromLatin1(payloadHash),
       QString::fromUtf8(compact(response))});
  if (!idempotency.ok)
    return databaseFailure(idempotency);
  if (!transaction.commit())
    return failure(503, transaction.lastError());
  return {true, 200, {}, response};
}

BookingResult PgBookingRepository::inventory(const QString &date) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  const auto parsed = QDate::fromString(date, Qt::ISODate);
  if (!parsed.isValid() || parsed.toString(Qt::ISODate) != date)
    return failure(400, "日期格式无效");
  const auto result = connection_.execute(
      "SELECT c.id,c.code,c.status,cs.slot FROM carts c LEFT JOIN cart_slots "
      "cs ON cs.cart_id=c.id AND cs.service_day=? ORDER BY c.id,cs.slot",
      {date});
  if (!result.ok)
    return databaseFailure(result);
  A carts;
  QHash<int, int> indexes;
  for (const auto &row : result.rows) {
    const int cartId = row[0].toInt();
    if (!indexes.contains(cartId)) {
      indexes[cartId] = carts.size();
      carts.append(O{{"cartId", cartId},
                     {"code", row[1].toString()},
                     {"status", row[2].toString()},
                     {"occupiedSlots", A{}}});
    }
    if (!row[3].isNull()) {
      auto cart = carts[indexes[cartId]].toObject();
      auto slotList = cart["occupiedSlots"].toArray();
      slotList.append(row[3].toInt());
      cart["occupiedSlots"] = slotList;
      carts[indexes[cartId]] = cart;
    }
  }
  const auto waiting = connection_.execute(
      "SELECT slot,COUNT(*) FROM waitlist WHERE service_day=? AND "
      "status='waiting' GROUP BY slot ORDER BY slot",
      {date});
  if (!waiting.ok)
    return databaseFailure(waiting);
  A waitlist;
  for (const auto &row : waiting.rows)
    waitlist.append(O{{"slot", row[0].toInt()}, {"count", row[1].toInt()}});
  const auto revision =
      connection_.execute("SELECT COALESCE(MAX(id),0) FROM outbox");
  if (!revision.ok || revision.rows.size() != 1)
    return databaseFailure(revision);
  O response{{"campus", "main"},
             {"date", date},
             {"revision", revision.rows.first().first().toString()},
             {"inventorySource","PostgreSQL"},
             {"carts", carts},
             {"waitlist", waitlist}};
  return {true, 200, {}, response};
}

BookingResult PgBookingRepository::order(quint64 userId, quint64 orderId) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (!userId || !orderId)
    return failure(400, "用户或订单编号无效");
  const auto result =
      connection_.execute("SELECT "
                          "id,user_id,COALESCE(cart_id,0),from_station_id,to_"
                          "station_id,service_day,slot,duration_slots,state,"
                          "need_helper,revision FROM orders WHERE id=?",
                          {QVariant(orderId)});
  if (!result.ok)
    return databaseFailure(result);
  if (result.rows.isEmpty())
    return failure(404, "订单不存在");
  const auto row = result.rows.first();
  const auto permission = connection_.execute(
      "SELECT 'owner' FROM orders WHERE id=? AND user_id=? UNION SELECT "
      "'helper' FROM helpers WHERE order_id=? AND user_id=? AND state='joined' "
      "UNION SELECT 'admin' FROM user_roles WHERE user_id=? AND "
      "role_code='admin' LIMIT 1",
      {QVariant(orderId), userId, QVariant(orderId), userId, userId});
  if (!permission.ok)
    return databaseFailure(permission);
  if (permission.rows.isEmpty())
    return failure(404, "订单不存在");
  O order{{"orderId", QString::number(orderId)},
          {"cartId", row[2].toInt()},
          {"date", row[5].toString()},
          {"from", row[3].toInt() - 1},
          {"to", row[4].toInt() - 1},
          {"slot", row[6].toInt()},
          {"durationSlots", row[7].toInt()},
          {"state", row[8].toString()},
          {"needHelper", row[9].toInt() != 0},
          {"revision", row[10].toInt()}};
  auto info = connection_.execute(
      "SELECT "
      "o.meeting_note,o.helper_limit,o.pickup_deadline,w.sequence,w.confirm_"
      "deadline,w.skip_reason,w.alternative_slots,(SELECT COUNT(*) FROM "
      "waitlist p WHERE p.service_day=w.service_day AND p.slot=w.slot AND "
      "p.status='waiting' AND p.sequence<=w.sequence),o.confirm_required FROM orders o LEFT JOIN "
      "waitlist w ON w.order_id=o.id WHERE o.id=?",
      {orderId});
  if (!info.ok)
    return databaseFailure(info);
  auto data = info.rows.first();
  order["note"] = data[0].toString();
  order["helperLimit"] = data[1].toInt();
  order["pickupUTC"] = data[2].toString();
  order["confirm"] = data[8].toInt()!=0;
  order["sequence"] = data[3].toString();
  order["confirmUTC"] = data[4].toString();
  order["skipReason"] = data[5].toString();
  order["alternatives"] =
      QJsonDocument::fromJson(data[6].toByteArray()).array();
  order["position"] = row[8].toString() == "waitlisted" ? data[7].toInt() : 0;
  auto people = connection_.execute(
      "SELECT u.id,u.login_name,h.phone,(SELECT string_agg(r.name,'、' ORDER BY r.code) FROM roles r JOIN user_roles ur ON ur.role_code=r.code WHERE ur.user_id=u.id AND r.code<>'admin') FROM users u LEFT JOIN helpers h ON h.user_id=u.id "
      "AND h.order_id=? AND h.state='joined' WHERE u.id=? OR h.id IS NOT NULL ORDER BY h.id NULLS FIRST",
      {orderId,row[1]});
  if (!people.ok) return databaseFailure(people);
  A ids, names, contacts, identities;
  for (auto r : people.rows) {
    ids.append(r[0].toString());
    names.append(r[1].toString());
    identities.append(r[3].toString());
    if (!r[2].toString().isEmpty() && (row[1].toULongLong()==userId || r[0].toULongLong()==userId)
        && (order["state"]=="booked" || order["state"]=="picked_up"))
      contacts.append(r[1].toString()+" · "+r[2].toString());
  }
  order["members"] = ids;
  order["memberNames"] = names;
  order["memberRoles"]=identities;
  order["contacts"] = contacts;
  auto history = connection_.execute(
      "SELECT action,created_at FROM audit_log WHERE resource_type='order' AND "
      "resource_id=? ORDER BY id DESC LIMIT 60",
      {QString::number(orderId)});
  A lines;
  for (auto r : history.rows)
    lines.append(r[1].toString() + "  " + r[0].toString());
  order["timeline"] = lines;
  if (ids.contains(QString::number(userId))) {
    auto chat =
        connection_.execute("SELECT sequence,(SELECT login_name FROM users WHERE id=sender_user_id),body,sender_user_id,created_at,(SELECT string_agg(r.name,'、' ORDER BY r.code) FROM roles r JOIN user_roles ur ON ur.role_code=r.code WHERE ur.user_id=messages.sender_user_id AND r.code<>'admin') FROM messages "
                            "WHERE order_id=? ORDER BY sequence DESC LIMIT 100",
                            {orderId});
    if(!chat.ok) return databaseFailure(chat);
    A conversation;
    for(auto r:chat.rows)
      conversation.prepend(O{{"name",r[1].toString()},{"role",r[5].toString()},{"body",r[2].toString()},
                             {"mine",r[3].toULongLong()==userId},{"time",r[4].toString()}});
    order["conversation"]=conversation;
    A msgs;
    for (auto r : chat.rows)
      msgs.prepend(r[0].toString() + " · " + r[1].toString() + "  " +
                   r[2].toString());
    order["messages"] = msgs;
  }
  return {true, 200, {}, order};
}

BookingResult PgBookingRepository::events(const EventRequest &request) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (request.limit < 1 || request.limit > 200)
    return failure(400, "事件分页大小必须为 1–200");
  QString sql = "SELECT "
                "x.id,x.event_id,x.event_type,x.aggregate_id,x.payload,"
                "COALESCE(o.user_id,0),x.created_at FROM outbox x LEFT JOIN "
                "orders o ON o.id=CAST(x.aggregate_id AS bigint) WHERE x.id>? ";
  QVariantList parameters{request.afterId};
  if (request.userId) {
    sql += "AND (o.user_id=? OR EXISTS(SELECT 1 FROM helpers h WHERE "
           "h.order_id=o.id AND h.user_id=? AND h.state='joined') OR "
           "(x.payload->>'userId')=? OR (x.payload->>'helperId')=?) ";
    parameters << request.userId << request.userId
               << QString::number(request.userId)
               << QString::number(request.userId);
  }
  sql += "ORDER BY x.id LIMIT ?";
  parameters << request.limit;
  const auto result = connection_.execute(sql, parameters);
  if (!result.ok)
    return databaseFailure(result);
  A events;
  quint64 latest = request.afterId;
  for (const auto &row : result.rows) {
    const auto payload =
        QJsonDocument::fromJson(row[4].toString().toUtf8()).object();
    if (payload.isEmpty())
      return failure(500, "outbox 事件载荷无法解析");
    const auto id = row[0].toString().toULongLong();
    latest = qMax(latest, id);
    events.append(O{{"id", QString::number(id)},
                    {"eventId", row[1].toString()},
                    {"type", row[2].toString()},
                    {"orderId", row[3].toString()},
                    {"payload", payload},
                    {"ownerId", row[5].toString()},
                    {"createdAt", row[6].toString()}});
  }
  return {true,
          200,
          {},
          {{"events", events},
           {"nextEventId", QString::number(latest)},
           {"hasMore", result.rows.size() == request.limit}}};
}

BookingResult PgBookingRepository::markPublished(quint64 eventId) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  const auto result = connection_.execute(
      "UPDATE outbox SET published_at=LOCALTIMESTAMP,attempts=attempts+1 WHERE "
      "id<=? AND published_at IS NULL",
      {QVariant(eventId)});
  if (!result.ok)
    return databaseFailure(result);
  return {true, 200, {}, {{"publishedThrough", QString::number(eventId)}}};
}

BookingResult PgBookingRepository::notifications(quint64 userId,
                                                 quint64 beforeId, int limit) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (!userId || limit < 1 || limit > 100)
    return failure(400, "用户或通知分页参数无效");
  const auto result = connection_.execute(
      "SELECT "
      "n.id,n.event_type,COALESCE(n.order_id,0),n.payload,COALESCE(n.read_at::text,''),"
      "n.created_at,u.login_name,o.service_day,o.slot,o.duration_slots,"
      "COALESCE(o.cart_id,(SELECT (a.detail->>'cartId')::int FROM audit_log a "
      "WHERE a.resource_type='order' AND a.resource_id=o.id::text AND a.detail->>'date'=o.service_day::text "
      "AND a.action IN ('order.create','order.reschedule') ORDER BY a.id DESC LIMIT 1)),"
      "(SELECT string_agg(r.name,'、' ORDER BY r.code) FROM roles r JOIN user_roles ur ON ur.role_code=r.code WHERE ur.user_id=u.id AND r.code<>'admin'),"
      "(SELECT count(*) FROM notifications WHERE user_id=n.user_id AND read_at IS NULL) "
      "FROM notifications n LEFT JOIN orders o ON o.id=n.order_id "
      "JOIN users u ON u.id=COALESCE(o.user_id,n.user_id) WHERE n.user_id=? AND (?::bigint=0 OR n.id<?) "
      "ORDER BY n.id DESC LIMIT ?",
      {userId, beforeId, beforeId, limit});
  if (!result.ok)
    return databaseFailure(result);
  A items;
  quint64 next = 0;
  for (const auto &row : result.rows) {
    next = row[0].toString().toULongLong();
    items.append(
        O{{"id", QString::number(next)},
          {"type", row[1].toString()},
          {"orderId", row[2].toString()},
          {"payload",
           QJsonDocument::fromJson(row[3].toString().toUtf8()).object()},
          {"read", !row[4].toString().isEmpty()},
          {"date",row[7].toString()},{"slot",row[8].toInt()},{"durationSlots",row[9].toInt()},
          {"cart",row[10].toInt()},{"role",row[11].toString()},
          {"ownerName",row[6].toString()}, {"createdAt", row[5].toString()}});
  }
  return {true,
          200,
          {},
          {{"unread",result.rows.isEmpty()?0:result.rows.first()[12].toInt()},{"notifications", items}, {"nextBeforeId", QString::number(next)}}};
}

BookingResult
PgBookingRepository::sessionSnapshot(const QString &sessionToken) {
  if (!connection_.isOpen() && !open())
    return failure(503, lastError());
  if (QUuid(sessionToken).isNull())
    return failure(401, "会话无效或已过期");
  const auto tokenHash = QCryptographicHash::hash(sessionToken.toUtf8(),
                                                  QCryptographicHash::Sha256)
                             .toHex();
  const auto session = connection_.execute(
      "SELECT s.user_id FROM sessions s JOIN users u ON u.id=s.user_id WHERE "
      "s.token_hash=? AND s.revoked_at IS NULL AND s.expires_at>LOCALTIMESTAMP "
      "AND u.status='active' LIMIT 1",
      {QString::fromLatin1(tokenHash)});
  if (!session.ok)
    return databaseFailure(session);
  if (session.rows.isEmpty())
    return failure(401, "会话无效或已过期");
  const auto userId = session.rows.first().first().toULongLong();
  const auto jobs = snapshot(userId);
  if (!error_.isEmpty())
    return failure(503, error_);
  const auto status = connection_.execute(
      "SELECT to_char(LOCALTIMESTAMP,'YYYY-MM-DD "
      "HH24:MI:SS.MS'),COALESCE((SELECT MAX(id) FROM outbox),0)");
  if (!status.ok)
    return databaseFailure(status);
  const auto roles = connection_.execute(
      "SELECT role_code FROM user_roles WHERE user_id=? ORDER BY role_code",
      {userId});
  if (!roles.ok)
    return databaseFailure(roles);
  A roleList;
  for (const auto &row : roles.rows)
    roleList.append(row[0].toString());
  O response{{"protocolVersion", 1},
             {"userId", QString::number(userId)},
             {"roles", roleList},
             {"jobs", jobs},
             {"log", A{}},
             {"revision", status.rows.first()[1].toString()},
             {"eventId", status.rows.first()[1].toString()},
             {"serverTime", status.rows.first()[0].toString()}};
  auto tickets = connection_.execute(
      "SELECT id,kind,ref_id,description,status,(SELECT login_name FROM users WHERE id=actor),created_at,"
      "(SELECT r.name FROM user_roles ur JOIN roles r ON ur.role_code=r.code WHERE ur.user_id=tickets.actor AND r.code<>'admin' ORDER BY r.code LIMIT 1) FROM tickets WHERE actor=? OR "
      "EXISTS(SELECT 1 FROM user_roles WHERE user_id=? AND role_code='admin') "
      "ORDER BY id DESC LIMIT 80",
      {userId, userId});
  A work;
  for (auto t : tickets.rows)
    work.append(QString("#%1   %2   对象 %3   %4   %5")
                    .arg(t[0].toString(), t[1].toString(), t[2].toString(),
                         t[3].toString(), t[4].toString()));
  response["tickets"] = work;
  A records, appeals;
  for (auto t : tickets.rows)
    records.append(O{{"id", t[0].toString()},
                     {"author",t[5].toString()},{"role",t[7].toString()},{"createdAt",t[6].toString()},{"kind", t[1].toString()},
                     {"ref", t[2].toInt()},
                     {"text", t[3].toString()},
                     {"state", t[4].toString()}});
  response["ticketRows"] = records;
  auto eligible = connection_.execute(
      "SELECT order_id FROM credit_ledger l WHERE user_id=? AND "
      "biz_type='miss' AND NOT EXISTS(SELECT 1 FROM tickets WHERE "
      "actor=l.user_id AND kind='appeal' AND ref_id=l.order_id AND status IN "
      "('open','accepted')) ORDER BY order_id DESC",
      {userId});
  if (!eligible.ok)
    return databaseFailure(eligible);
  for (auto row : eligible.rows)
    appeals.append(row[0].toString());
  response["appealable"] = appeals;
  auto ledger =
      connection_.execute("SELECT order_id,delta,reason FROM credit_ledger "
                          "WHERE user_id=? ORDER BY id DESC LIMIT 20",
                          {userId});
  A entries;
  for (auto item : ledger.rows)
    entries.append("#" + item[0].toString() + "   " + item[2].toString() +
                   "   " + item[1].toString());
  response["ledger"] = entries;
  auto credits = connection_.execute(
      "SELECT COALESCE(SUM(delta),0) FROM credit_ledger WHERE user_id=?",
      {userId});
  if (credits.ok)
    response["credits"] = credits.rows.first()[0].toInt();
  auto cars =
      connection_.execute("SELECT id,status,station_id FROM carts ORDER BY id");
  A fleet;
  for (auto r : cars.rows)
    fleet.append(A{r[0].toInt(), r[1].toString(), r[2].toInt()});
  const auto unread=connection_.execute("SELECT count(*) FROM notifications WHERE user_id=? AND read_at IS NULL",{userId});
  if (!unread.ok) return databaseFailure(unread);
  response["unread"]=unread.rows.first()[0].toInt();
  response["fleet"] = fleet;
  return {true, 200, {}, response};
}

A PgBookingRepository::snapshot(quint64 userId) {
  error_.clear();
  if (!connection_.isOpen() && !open()) {
    error_ = lastError();
    return {};
  }
  const auto result = connection_.execute(
      "SELECT "
      "id,user_id,COALESCE(cart_id,0),from_station_id,to_station_id,service_"
      "day,slot,duration_slots,state,need_helper,revision,helper_limit,CASE WHEN need_helper=1 AND state='booked' THEN (SELECT login_name FROM users WHERE id=orders.user_id) END,"
      "CASE WHEN need_helper=1 AND state='booked' THEN (SELECT r.name FROM user_roles ur JOIN roles r ON ur.role_code=r.code "
      "WHERE ur.user_id=orders.user_id AND r.code<>'admin' ORDER BY r.code LIMIT 1) END FROM "
      "orders WHERE service_day>=CURRENT_DATE - 7 OR state='picked_up' OR user_id=? "
      "OR EXISTS(SELECT 1 FROM helpers h WHERE h.order_id=orders.id AND h.user_id=? AND h.state='joined') "
      "ORDER BY id DESC", {userId,userId});
  if (!result.ok) {
    error_ = result.error;
    return {};
  }
  A jobs;
  QHash<int, int> indexes;
  for (const auto &row : result.rows) {
    const int id = row[0].toInt();
    indexes[id] = jobs.size();
    jobs.append(O{{"id", id},
                  {"cart", row[2].toInt()},
                  {"date", row[5].toString()},
                  {"slot", row[6].toInt()},
                  {"durationSlots", row[7].toInt()},
                  {"from", row[3].toInt() - 1},
                  {"to", row[4].toInt() - 1},
                  {"owner", row[1].toString()},
                  {"ownerName",row[12].toString()},{"ownerRole",row[13].toString()},{"limit", row[11].toInt()},
                  {"need", row[9].toInt() != 0},
                  {"state", stateName(row[8].toString())},
                  {"revision", row[10].toInt()}});
  }
  const auto helpers = connection_.execute(
      "SELECT h.order_id,h.user_id,CASE WHEN h.user_id=? THEN u.login_name END "
      "FROM helpers h JOIN orders o ON o.id=h.order_id JOIN users u ON u.id=o.user_id "
      "WHERE h.state='joined'", {userId});
  if (!helpers.ok) {
    error_ = helpers.error;
    return {};
  }
  for (const auto &row : helpers.rows)
    if (indexes.contains(row[0].toInt())) {
      auto job = jobs[indexes[row[0].toInt()]].toObject();
      job["count"] = job["count"].toInt() + 1;
      if (row[1].toULongLong() == userId) {
        job["helper"] = row[1].toString();
        // Keep the owner's name available to joined helpers after pickup.
        job["ownerName"] = row[2].toString();
      }
      jobs[indexes[row[0].toInt()]] = job;
    }
  A sorted;
  for (auto row : jobs)
    sorted.prepend(row);
  return visibleJobs(sorted, QString::number(userId));
}
} // namespace repository
