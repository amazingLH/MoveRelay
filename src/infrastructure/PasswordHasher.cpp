#include "infrastructure/PasswordHasher.h"
#include "domain/registration.h"
#include <argon2.h>
#include <QRandomGenerator>

namespace infrastructure {
bool PasswordHasher::acceptable(const QString &password) {
  // Legacy accounts could contain fewer than six multibyte characters.
  const auto bytes=password.toUtf8().size();
  return bytes >= 6 && bytes <= 128;
}

QString PasswordHasher::hash(const QString &password) {
  if (!registration::passwordError(password).isEmpty())
    return {};
  QByteArray salt(16, '\0');
  auto *generator = QRandomGenerator::system();
  for (int i = 0; i < salt.size(); i += 4) {
    const auto value = generator->generate();
    for (int offset = 0; offset < 4 && i + offset < salt.size(); ++offset)
      salt[i + offset] = static_cast<char>((value >> (offset * 8)) & 0xff);
  }
  auto secret = password.toUtf8();
  QByteArray encoded(256, '\0');
  const auto status = argon2id_hash_encoded(1, 65536, 1, secret.constData(),
                                            static_cast<size_t>(secret.size()), salt.data(),
                                            static_cast<size_t>(salt.size()), 32, encoded.data(),
                                            static_cast<size_t>(encoded.size()));
  secret.fill('\0');
  if (status != ARGON2_OK)
    return {};
  return QString::fromLatin1(encoded.constData());
}

bool PasswordHasher::verify(const QString &password, const QString &encoded) {
  if (!acceptable(password) || !encoded.startsWith("$argon2id$"))
    return false;
  auto secret = password.toUtf8();
  const auto expected = encoded.toLatin1();
  const auto status = argon2id_verify(expected.constData(), secret.constData(),
                                      static_cast<size_t>(secret.size()));
  secret.fill('\0');
  return status == ARGON2_OK;
}
} // namespace infrastructure
