#pragma once
#include "infrastructure/MySqlConnection.h"
#include "domain/dispatch.h"

namespace repository {
struct BookingRequest {
  quint64 userId = 0;
  QString date;
  int from = -1;
  int to = -1;
  int slot = -1;
  int durationSlots = 1;
  bool needHelper = false;
  O extras;
  QString requestId;
  QString idempotencyKey;

  O json() const;
};

struct EventRequest {
  quint64 userId = 0;
  quint64 afterId = 0;
  int limit = 100;
};

struct AuthRequest {
  QString operation;
  QString loginName;
  QString displayName;
  QString password;
  QString role = "student";
  QString token;
};

struct OrderMutation {
  quint64 userId = 0;
  quint64 orderId = 0;
  QString operation = "cancel";
  O extras;
  bool expiry = false;
  QString requestId;
  QString idempotencyKey;

  O json() const;
};

struct BookingResult {
  bool ok = false;
  int status = 500;
  QString error;
  O response;
};

class BookingRepository {
public:
  virtual ~BookingRepository() = default;
  virtual bool open() = 0;
  virtual QString lastError() const = 0;
  virtual BookingResult authenticate(const AuthRequest &request) = 0;
  virtual BookingResult book(const BookingRequest &request) = 0;
  virtual BookingResult reschedule(quint64 orderId,
                                   const BookingRequest &request) = 0;
  virtual BookingResult cancel(const OrderMutation &request) = 0;
  virtual BookingResult mutate(const OrderMutation &request) = 0;
  virtual BookingResult sessionSnapshot(const QString &sessionToken) = 0;
  virtual BookingResult inventory(const QString &date) = 0;
  virtual BookingResult order(quint64 userId, quint64 orderId) = 0;
  virtual BookingResult events(const EventRequest &request) = 0;
  virtual BookingResult markPublished(quint64 eventId) = 0;
  virtual BookingResult notifications(quint64 userId, quint64 beforeId,
                                      int limit) = 0;
  virtual A snapshot(quint64 userId) = 0;
};

class MySqlBookingRepository final : public BookingRepository {
public:
  explicit MySqlBookingRepository(infrastructure::MySqlConfig config);
  bool open() override;
  QString lastError() const override;
  BookingResult authenticate(const AuthRequest &request) override;
  BookingResult book(const BookingRequest &request) override;
  BookingResult reschedule(quint64 orderId,
                           const BookingRequest &request) override;
  BookingResult cancel(const OrderMutation &request) override;
  BookingResult mutate(const OrderMutation &request) override;
  BookingResult sessionSnapshot(const QString &sessionToken) override;
  BookingResult inventory(const QString &date) override;
  BookingResult order(quint64 userId, quint64 orderId) override;
  BookingResult events(const EventRequest &request) override;
  BookingResult markPublished(quint64 eventId) override;
  BookingResult notifications(quint64 userId, quint64 beforeId,
                              int limit) override;
  A snapshot(quint64 userId) override;

private:
  infrastructure::MySqlConnection connection_;
  QString error_;
};
} // namespace repository
