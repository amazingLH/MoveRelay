#pragma once
#include <QRegularExpression>
#include <QString>

namespace registration {
inline QString accountError(const QString &account) {
  static const QRegularExpression pattern("^[A-Za-z0-9_.-]{3,64}$");
  if (account.size() < 3 || account.size() > 64)
    return "账号长度应为 3–64 个字符";
  if (!pattern.match(account).hasMatch())
    return "账号只能包含英文字母、数字、点、下划线和短横线";
  return {};
}

inline QString passwordError(const QString &password) {
  const int bytes = password.toUtf8().size();
  if (bytes < 8)
    return "密码太短，至少需要 8 字节（英文或数字至少 8 位）";
  if (bytes > 128)
    return "密码过长，最多可输入 128 个 UTF-8 字节";
  return {};
}
} // namespace registration
