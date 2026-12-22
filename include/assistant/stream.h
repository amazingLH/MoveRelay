#pragma once
#include "domain/dispatch.h"

namespace peach {
// Frame on bytes: a UTF-8 character or tool arguments may span multiple reads.
struct Stream {
  QByteArray pending;
  QString text, name, args;
  O usage, error;
  int bytes = 0;
  bool done = false, invalid = false, tool = false;
  void feed(const QByteArray &part) {
    bytes += part.size();
    if (bytes > 1024 * 1024) {
      invalid = true;
      return;
    }
    pending += part;
    int end;
    while (!invalid && (end = pending.indexOf('\n')) >= 0) {
      auto line = pending.left(end).trimmed();
      pending.remove(0, end + 1);
      if (!line.startsWith("data:"))
        continue;
      if (done) {
        invalid = true;
        return;
      }
      const auto payload = line.mid(5).trimmed();
      if (payload == "[DONE]") {
        done = true;
        continue;
      }
      auto event = QJsonDocument::fromJson(payload).object();
      if (event.isEmpty()) {
        invalid = true;
        return;
      }
      if (event.contains("error") || event.contains("code")) {
        error = event;
        invalid = true;
        return;
      }
      if (event["usage"].isObject())
        usage = event["usage"].toObject();
      auto choices = event["choices"].toArray();
      if (choices.isEmpty())
        continue;
      auto choice = choices.first().toObject();
      auto reason = choice["finish_reason"].toString();
      if (choices.size() != 1 || (!reason.isEmpty() && reason != "stop" &&
                                  reason != "tool_calls" && reason != "null")) {
        invalid = true;
        return;
      }
      auto delta = choice["delta"].toObject();
      text += delta["content"].toString();
      for (auto call : delta["tool_calls"].toArray()) {
        auto obj = call.toObject();
        if (obj["index"].toInt(-1) != 0) {
          invalid = true;
          return;
        }
        tool = true;
        auto fn = obj["function"].toObject();
        name += fn["name"].toString();
        args += fn["arguments"].toString();
        if (args.size() > 2048 || name.size() > 64) {
          invalid = true;
          return;
        }
      }
    }
  }
  O result() {
    feed("\n");
    if (!error.isEmpty())
      return error;
    if (invalid || !done)
      return {};
    O msg{{"content", text}};
    if (tool)
      msg["tool_calls"] =
          A{O{{"function", O{{"name", name}, {"arguments", args}}}}};
    return O{{"choices", A{O{{"message", msg}}}}, {"usage", usage}};
  }
};
// Generated commands cannot initiate writes. Confirmation stays on the direct
// user path.
inline bool readCommand(const QString &cmd) {
  static const QRegularExpression read(
      "^(我的预约|查候补|查接力|谁需要帮忙|详情\\s*#?[1-9][0-9]{0,8})$");
  return read.match(cmd).hasMatch();
}
} // namespace peach
