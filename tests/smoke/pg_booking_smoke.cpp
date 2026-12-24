#include "repository/BookingRepository.h"
#include "domain/dispatch.h"
#include "application/BookingExecutor.h"
#include <QtCore>
#include <limits>
#include <thread>
#include <vector>

namespace {
using infrastructure::PgConfig;
using infrastructure::PgConnection;
using repository::BookingRequest;
using repository::PgBookingRepository;
constexpr quint64 firstUser = 900001;
constexpr quint64 lastUser = 900016;

bool run(PgConnection &connection, const QString &sql,
         const QVariantList &parameters = {}) {
  const auto result = connection.execute(sql, parameters);
  if (!result.ok)
    QTextStream(stderr) << "Fixture SQL failed: " << result.error << "\n";
  return result.ok;
}

bool cleanup(PgConnection &connection) {
  const QVariantList users{firstUser, lastUser};
  const QStringList statements{
      "DELETE FROM outbox x USING orders o WHERE x.aggregate_type='order' "
      "AND x.aggregate_id=CAST(o.id AS text) AND o.user_id BETWEEN ? AND ?",
      "DELETE FROM audit_log WHERE actor_user_id BETWEEN ? AND ?",
      "DELETE FROM idempotency WHERE actor_user_id BETWEEN ? AND ?",
      "DELETE FROM notifications x USING orders o WHERE x.order_id=o.id "
      "AND o.user_id BETWEEN ? AND ?",
      "DELETE FROM messages x USING orders o WHERE x.order_id=o.id "
      "AND o.user_id BETWEEN ? AND ?",
      "DELETE FROM credit_ledger x USING orders o WHERE x.order_id=o.id "
      "AND o.user_id BETWEEN ? AND ?",
      "DELETE FROM helpers x USING orders o WHERE x.order_id=o.id "
      "AND o.user_id BETWEEN ? AND ?",
      "DELETE FROM waitlist WHERE user_id BETWEEN ? AND ?",
      "DELETE FROM cart_slots x USING orders o WHERE x.order_id=o.id "
      "AND o.user_id BETWEEN ? AND ?",
      "DELETE FROM user_slots x USING orders o WHERE x.order_id=o.id "
      "AND o.user_id BETWEEN ? AND ?",
      "DELETE FROM orders WHERE user_id BETWEEN ? AND ?",
      "DELETE FROM sessions WHERE user_id BETWEEN ? AND ?",
      "DELETE FROM user_roles WHERE user_id BETWEEN ? AND ?",
      "DELETE FROM users WHERE id BETWEEN ? AND ?"};
  for (const auto &statement : statements)
    if (!run(connection, statement, users))
      return false;
  return run(connection,
             "DELETE FROM audit_log WHERE actor_user_id IN(SELECT id FROM users WHERE login_name='fixture-auth')") &&
         run(connection,
             "DELETE FROM sessions WHERE user_id IN(SELECT id FROM users WHERE login_name='fixture-auth')") &&
         run(connection,
             "DELETE FROM user_roles WHERE user_id IN(SELECT id FROM users WHERE login_name='fixture-auth')") &&
         run(connection, "DELETE FROM users WHERE login_name='fixture-auth'");
}

int scalar(PgConnection &connection, const QString &sql, bool *ok) {
  const auto result = connection.execute(sql, {firstUser, lastUser});
  *ok = result.ok && result.rows.size() == 1;
  return *ok ? result.rows.first().first().toInt() : -1;
}
} // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  const auto config = PgConfig::fromEnvironment();
  if (config.database != "moverelay_dev" || !qEnvironmentVariableIsSet("MR_TEMP_DB")) {
    QTextStream(stderr) << "Refusing fixture test outside moverelay_dev\n";
    return 2;
  }
  PgConnection fixture(config);
  if (!fixture.open()) {
    QTextStream(stderr) << "Fixture connection failed: " << fixture.lastError() << "\n";
    return 3;
  }
  if (!cleanup(fixture))
    return 4;
  for (auto id = firstUser; id <= lastUser; ++id) {
    if (!run(fixture,
             "INSERT INTO users(id,login_name,display_name,password_hash) "
             "VALUES(?,?,?,'fixture-not-a-password')",
             {id, QString("fixture-%1").arg(id), QString("Fixture %1").arg(id)}) ||
        !run(fixture, "INSERT INTO user_roles(user_id,role_code) VALUES(?,'student')",
             {id}))
      return 5;
  }

  std::vector<BookingRequest> requests(16);
  for (int i = 0; i < 16; ++i) {
    auto &request = requests[static_cast<size_t>(i)];
    request.userId = firstUser + i;
    request.date = QDate::currentDate().addDays(2).toString(Qt::ISODate);
    request.from = 0;
    request.to = 2;
    request.slot = 5;
    request.durationSlots = 1;
    request.needHelper = i % 2 == 0;
    request.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    request.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
  }
  std::vector<repository::BookingResult> results(requests.size());
  std::vector<std::thread> threads;
  for (size_t i = 0; i < requests.size(); ++i)
    threads.emplace_back([&, i] {
      PgBookingRepository repository(config);
      results[i] = repository.open() ? repository.book(requests[i])
                                     : repository::BookingResult{false, 503,
                                                                 repository.lastError(), {}};
    });
  for (auto &thread : threads)
    thread.join();

  int booked = 0, waiting = 0, errors = 0;
  for (const auto &result : results) {
    if (!result.ok) {
      ++errors;
      QTextStream(stderr) << "Booking failed: " << result.status << " "
                          << result.error << "\n";
    } else if (result.response["state"] == "booked")
      ++booked;
    else if (result.response["state"] == "waitlisted")
      ++waiting;
  }
  bool valid = errors == 0 && booked == 3 && waiting == 13;

  PgBookingRepository repository(config);
  valid = repository.open() && valid;
  const auto replay = repository.book(requests.front());
  valid = replay.ok && replay.response["orderId"] == results.front().response["orderId"] &&
          replay.status == 201 && valid;
  auto changed = requests.front();
  changed.to = 3;
  const auto conflict = repository.book(changed);
  valid = !conflict.ok && conflict.status == 409 && valid;
  const auto jobs = repository.snapshot(firstUser);
  int mine = 0;
  for (const auto &value : jobs)
    if (value.toObject()["mine"].toBool())
      ++mine;
  valid = jobs.size() == 16 && mine == 1 && valid;

  bool countOk = false;
  const auto cartCount = scalar(
      fixture,
      "SELECT COUNT(*) FROM cart_slots x JOIN orders o ON x.order_id=o.id "
      "WHERE o.user_id BETWEEN ? AND ?",
      &countOk);
  valid = countOk && cartCount == 3 && valid;
  const auto personalCount = scalar(
      fixture,
      "SELECT COUNT(*) FROM user_slots x JOIN orders o ON x.order_id=o.id "
      "WHERE o.user_id BETWEEN ? AND ?",
      &countOk);
  valid = countOk && personalCount == 16 && valid;
  const auto outboxCount = scalar(
      fixture,
      "SELECT COUNT(*) FROM outbox x JOIN orders o ON x.aggregate_type='order' "
      "AND x.aggregate_id=CAST(o.id AS text) WHERE o.user_id BETWEEN ? AND ?",
      &countOk);
  valid = countOk && outboxCount == 16 && valid;
  const auto idempotencyCount = scalar(
      fixture,
      "SELECT COUNT(*) FROM idempotency WHERE actor_user_id BETWEEN ? AND ?",
      &countOk);
  valid = countOk && idempotencyCount == 16 && valid;

  int cancelIndex = -1;
  quint64 earliestWaiting = std::numeric_limits<quint64>::max();
  for (size_t i = 0; i < results.size(); ++i) {
    if (results[i].response["state"] == "booked" && cancelIndex < 0)
      cancelIndex = static_cast<int>(i);
    if (results[i].response["state"] == "waitlisted")
      earliestWaiting = qMin(earliestWaiting,
                             results[i].response["orderId"].toString().toULongLong());
  }
  if (cancelIndex < 0) {
    cleanup(fixture);
    return 6;
  }
  repository::OrderMutation cancellation;
  cancellation.userId = requests[cancelIndex].userId;
  cancellation.orderId = results[cancelIndex].response["orderId"].toString().toULongLong();
  cancellation.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
  cancellation.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
  const auto cancelled = repository.cancel(cancellation);
  const auto promoted = cancelled.response["promoted"].toArray();
  bool cancelOk = cancelled.ok && cancelled.status == 200 && promoted.size() == 1 &&
                  promoted[0].toObject()["orderId"].toString().toULongLong() ==
                      earliestWaiting;
  const auto cancelReplay = repository.cancel(cancellation);
  cancelOk = cancelReplay.ok && cancelReplay.response == cancelled.response && cancelOk;
  auto cancelConflict = cancellation;
  ++cancelConflict.orderId;
  cancelOk = repository.cancel(cancelConflict).status == 409 && cancelOk;
  auto repeatedCancel = cancellation;
  repeatedCancel.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
  repeatedCancel.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
  cancelOk = repository.cancel(repeatedCancel).status == 409 && cancelOk;
  const auto bookedAfterCancel = scalar(
      fixture, "SELECT COUNT(*) FROM orders WHERE user_id BETWEEN ? AND ? AND state='booked'",
      &countOk);
  cancelOk = countOk && bookedAfterCancel == 3 && cancelOk;
  const auto waitingAfterCancel = scalar(
      fixture,
      "SELECT COUNT(*) FROM orders WHERE user_id BETWEEN ? AND ? AND state='waitlisted'",
      &countOk);
  cancelOk = countOk && waitingAfterCancel == 12 && cancelOk;
  const auto outboxAfterCancel = scalar(
      fixture,
      "SELECT COUNT(*) FROM outbox x JOIN orders o ON x.aggregate_type='order' "
      "AND x.aggregate_id=CAST(o.id AS text) WHERE o.user_id BETWEEN ? AND ?",
      &countOk);
  cancelOk = countOk && outboxAfterCancel == 18 && cancelOk;
  valid = cancelOk && valid;

  int rescheduleIndex = -1;
  quint64 nextWaiting = std::numeric_limits<quint64>::max();
  for (size_t i = 0; i < results.size(); ++i) {
    if (results[i].response["state"] == "booked" &&
        results[i].response["orderId"].toString().toULongLong() != cancellation.orderId &&
        rescheduleIndex < 0)
      rescheduleIndex = static_cast<int>(i);
    if (results[i].response["state"] == "waitlisted" &&
        results[i].response["orderId"].toString().toULongLong() != earliestWaiting)
      nextWaiting = qMin(nextWaiting,
                         results[i].response["orderId"].toString().toULongLong());
  }
  bool rescheduleOk = rescheduleIndex >= 0;
  quint64 rescheduledId = 0;
  if (rescheduleIndex >= 0) {
    rescheduledId = results[rescheduleIndex].response["orderId"].toString().toULongLong();
    auto target = requests[rescheduleIndex];
    target.slot = 10;
    target.durationSlots = 2;
    target.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    target.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto rescheduled = repository.reschedule(rescheduledId, target);
    const auto rescheduledPromotions = rescheduled.response["promoted"].toArray();
    rescheduleOk = rescheduled.ok && rescheduledPromotions.size() == 1 &&
                   rescheduledPromotions[0].toObject()["orderId"].toString().toULongLong() ==
                       nextWaiting;
    rescheduleOk = repository.reschedule(rescheduledId, target).response == rescheduled.response &&
                   rescheduleOk;
    auto changedTarget = target;
    changedTarget.slot = 11;
    rescheduleOk = repository.reschedule(rescheduledId, changedTarget).status == 409 &&
                   rescheduleOk;
    auto other = requests[rescheduleIndex];
    other.slot = 12;
    other.durationSlots = 1;
    other.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    other.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
    rescheduleOk = repository.book(other).ok && rescheduleOk;
    auto conflicting = target;
    conflicting.slot = 12;
    conflicting.durationSlots = 1;
    conflicting.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    conflicting.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
    rescheduleOk = repository.reschedule(rescheduledId, conflicting).status == 409 &&
                   rescheduleOk;
    auto invalid = conflicting;
    invalid.slot = daySlots - 1;
    invalid.durationSlots = 2;
    rescheduleOk = repository.reschedule(rescheduledId, invalid).status == 400 &&
                   rescheduleOk;
    const auto preserved = fixture.execute("SELECT slot,state,revision FROM orders WHERE id=?",
                                           {QVariant(rescheduledId)});
    rescheduleOk = preserved.ok && preserved.rows.size() == 1 &&
                   preserved.rows.first()[0].toInt() == 10 &&
                   preserved.rows.first()[1].toString() == "booked" &&
                   preserved.rows.first()[2].toInt() == 2 && rescheduleOk;
  }
  valid = rescheduleOk && valid;

  bool executorOk = false;
  O asynchronousResponse;
  {
    application::BookingExecutorPool pool(config, 2, 4);
    QObject receiver;
    QEventLoop loop;
    auto asynchronous = requests.front();
    asynchronous.slot = 7;
    asynchronous.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    asynchronous.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool submitted = pool.submit(
        asynchronous, &receiver, [&](const repository::BookingResult &result) {
          asynchronousResponse = result.response;
          executorOk = result.ok && result.response["state"] == "booked";
          loop.quit();
        });
    QTimer::singleShot(10000, &loop, [&] { loop.quit(); });
    if (submitted)
      loop.exec();
    else
      executorOk = false;
  }
  valid = executorOk && valid;

  const auto asynchronousOrder = asynchronousResponse["orderId"].toString().toULongLong();
  auto mutation = [&](quint64 userId, quint64 orderId, const QString &operation) {
    repository::OrderMutation value;
    value.userId = userId;
    value.orderId = orderId;
    value.operation = operation;
    value.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    value.idempotencyKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return value;
  };
  bool mutationOk = repository.mutate(mutation(firstUser, asynchronousOrder, "help")).status == 403;
  auto join = mutation(firstUser + 1, asynchronousOrder, "help");
  join.extras["phone"]="13800000001";
  const auto joined = repository.mutate(join);
  mutationOk = joined.ok && joined.response["state"] == "booked" && mutationOk;
  mutationOk = repository.mutate(join).response == joined.response && mutationOk;
  auto joinConflict = join;
  joinConflict.operation = "leave";
  mutationOk = repository.mutate(joinConflict).status == 409 && mutationOk;
  mutationOk = repository.mutate(mutation(firstUser + 2, asynchronousOrder, "help")).status == 409 &&
               mutationOk;
  quint64 busyOrder = 0;
  for (size_t i = 0; i < results.size(); ++i)
    if (results[i].response["state"] == "booked" && requests[i].needHelper &&
        results[i].response["orderId"].toString().toULongLong() != cancellation.orderId &&
        results[i].response["orderId"].toString().toULongLong() != rescheduledId &&
        requests[i].userId != firstUser + 1) {
      busyOrder = results[i].response["orderId"].toString().toULongLong();
      break;
    }
  if (busyOrder)
    mutationOk = repository.mutate(mutation(firstUser + 1, busyOrder, "help")).status == 409 &&
                 mutationOk;
  auto helpingJobs = repository.snapshot(firstUser + 1);
  bool helpingVisible = false;
  for (const auto &value : helpingJobs) {
    const auto job = value.toObject();
    if (job["id"].toVariant().toULongLong() == asynchronousOrder)
      helpingVisible = job["helping"].toBool() && job["matched"].toBool();
  }
  mutationOk = helpingVisible && mutationOk;
  const auto left = repository.mutate(mutation(firstUser + 1, asynchronousOrder, "leave"));
  mutationOk = left.ok && mutationOk;
  mutationOk = run(fixture, "UPDATE orders SET pickup_deadline=LOCALTIMESTAMP+interval '5 minutes' WHERE id=?", {asynchronousOrder}) && mutationOk;
  const auto pickedUp = repository.mutate(mutation(firstUser, asynchronousOrder, "pickup"));
  mutationOk = pickedUp.ok && pickedUp.response["state"] == "picked_up" && mutationOk;
  const auto returned = repository.mutate(mutation(firstUser, asynchronousOrder, "return"));
  mutationOk = returned.ok && returned.response["state"] == "completed" && mutationOk;
  mutationOk = repository.mutate(mutation(firstUser + 1, asynchronousOrder, "leave")).status == 409 &&
               mutationOk;
  const QList<QPair<QString, repository::BookingResult>> mutationResults{
      {"join", joined}, {"leave", left}, {"pickup", pickedUp}, {"return", returned}};
  for (const auto &check : mutationResults)
    if (!check.second.ok)
      QTextStream(stderr) << "Mutation " << check.first << " failed: " << check.second.status
                          << " " << check.second.error << "\n";
  valid = mutationOk && valid;

  repository::AuthRequest registration;
  registration.operation = "register";
  registration.loginName = "fixture-auth";
  registration.displayName = "Auth Fixture";
  registration.password = "fixture-secure-password";
  registration.role = "student";
  const auto registered = repository.authenticate(registration);
  bool authOk = registered.ok && registered.status == 201;
  authOk = repository.authenticate(registration).status == 409 && authOk;
  auto admin = registration;
  admin.role = "admin";
  authOk = repository.authenticate(admin).status == 400 && authOk;
  auto login = registration;
  login.operation = "login";
  login.password = "incorrect-password";
  authOk = repository.authenticate(login).status == 401 && authOk;
  login.password = registration.password;
  const auto loggedIn = repository.authenticate(login);
  authOk = loggedIn.ok && !loggedIn.response["token"].toString().isEmpty() && authOk;
  const auto token = loggedIn.response["token"].toString();
  authOk = repository.sessionSnapshot(token).ok && authOk;
  const auto passwordRow = fixture.execute("SELECT password_hash FROM users WHERE login_name='fixture-auth'");
  authOk = passwordRow.ok && passwordRow.rows.size() == 1 &&
           passwordRow.rows.first().first().toString().startsWith("$argon2id$") && authOk;
  repository::AuthRequest logout;
  logout.operation = "logout";
  logout.token = token;
  authOk = repository.authenticate(logout).ok && authOk;
  authOk = repository.sessionSnapshot(token).status == 401 && authOk;
  valid = authOk && valid;

  const auto cleaned = cleanup(fixture);
  QTextStream(stdout) << "PostgreSQL booking: booked=" << booked << ", waitlisted=" << waiting
                      << ", errors=" << errors << ", cart_slots=" << cartCount
                      << ", user_slots=" << personalCount << ", outbox=" << outboxCount
                      << ", idempotency=" << idempotencyCount
                      << ", replay/conflict/snapshot checked, cancel=" << cancelOk
                      << ", reschedule=" << rescheduleOk << ", executor=" << executorOk
                      << ", mutations=" << mutationOk << ", auth=" << authOk
                      << ", cleanup=" << cleaned << "\n";
  return valid && cleaned ? 0 : 6;
}
