#include "infrastructure/PasswordHasher.h"
#include <QtCore>

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  using infrastructure::PasswordHasher;
  const auto first = PasswordHasher::hash(QStringLiteral("local-test-password"));
  const auto second = PasswordHasher::hash(QStringLiteral("local-test-password"));
  const auto six = PasswordHasher::hash(QStringLiteral("test12"));
  const bool valid = PasswordHasher::verify(QStringLiteral("test12"), six) &&
                     PasswordHasher::hash(QStringLiteral("12345")).isEmpty() &&
                     PasswordHasher::hash(QStringLiteral("一二三四五")).isEmpty() &&
                     !PasswordHasher::hash(QStringLiteral("一二三四五六")).isEmpty() &&
                     PasswordHasher::acceptable(QStringLiteral("一二三")) && first.startsWith("$argon2id$") && first != second &&
                     PasswordHasher::verify(QStringLiteral("local-test-password"), first) &&
                     !PasswordHasher::verify(QStringLiteral("wrong-password"), first) &&
                     !PasswordHasher::verify(QStringLiteral("short"), first);
  QTextStream(stdout) << "Argon2id hash, random salt and password verification: "
                      << (valid ? "OK" : "FAILED") << "\n";
  return valid ? 0 : 1;
}
