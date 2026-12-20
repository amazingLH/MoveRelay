#pragma once
#include <QtCore>

namespace infrastructure {
class PasswordHasher {
public:
  static QString hash(const QString &password);
  static bool verify(const QString &password, const QString &encoded);
  static bool acceptable(const QString &password);
};
} // namespace infrastructure
