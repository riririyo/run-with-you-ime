// Copyright 2026 Run with you contributors (BSD-3-Clause, same terms as Mozc).
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


#include "gui/config_dialog/typing_history_dialog.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QString>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <cstdint>
#include <string>
#include <utility>

#include "absl/status/statusor.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/file_util.h"
#include "client/client.h"
#include "client/client_interface.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/typing_history.h"

namespace mozc {
namespace gui {
namespace {

using ::mozc::session::TypingHistory;
using ::mozc::session::TypingHistoryEntry;
using ::mozc::session::TypingHistoryLog;

// A new heading starts when the application changes or nothing happened for
// this long.
constexpr int64_t kGroupGapMs = 60 * 1000;

QString Escape(const std::string& text) {
  QString escaped = QString::fromStdString(text).toHtmlEscaped();
  escaped.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
  escaped.replace(QStringLiteral("\r"), QStringLiteral("\n"));
  escaped.replace(QStringLiteral("\n"), QStringLiteral("↵<br>"));
  escaped.replace(QStringLiteral("\t"), QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;"));
  return escaped;
}

QString TimeText(int64_t ms) {
  // Qt is built without its time zone support. Mozc's clock gives the local
  // zone (absl::LocalTimeZone() is not used on Windows).
  return QString::fromStdString(absl::FormatTime(
      "%H:%M:%S", absl::FromUnixMillis(ms), Clock::GetTimeZone()));
}

QString RetentionText(uint32_t minutes) {
  if (minutes >= 1440 && minutes % 1440 == 0) {
    return QStringLiteral("%1日").arg(minutes / 1440);
  }
  if (minutes >= 60 && minutes % 60 == 0) {
    return QStringLiteral("%1時間").arg(minutes / 60);
  }
  return QStringLiteral("%1分").arg(minutes);
}

}  // namespace

TypingHistoryDialog::TypingHistoryDialog(QWidget* parent)
    : QDialog(parent), client_(client::ClientFactory::NewClient()) {
  setWindowTitle(QStringLiteral("打った文字の履歴"));
  auto* layout = new QVBoxLayout(this);
  status_ = new QLabel(this);
  status_->setWordWrap(true);
  layout->addWidget(status_);
  auto* legend = new QLabel(
      QStringLiteral("黒い文字は打って確定した文字、"
                     "<span style=\"color:#c62828;text-decoration:"
                     "line-through;\">赤い線つきの文字</span>は消した文字です。"
                     "パスワード欄の文字は＊で表示します。"),
      this);
  legend->setWordWrap(true);
  layout->addWidget(legend);
  // QTextBrowser is not built into this Qt (build_qt.py); a read-only
  // QTextEdit shows the same rich text.
  view_ = new QTextEdit(this);
  view_->setReadOnly(true);
  view_->setMinimumSize(560, 380);
  layout->addWidget(view_, 1);
  auto* buttons = new QHBoxLayout();
  clear_button_ = new QPushButton(QStringLiteral("履歴を消す"), this);
  close_button_ = new QPushButton(QStringLiteral("閉じる"), this);
  clear_button_->setAutoDefault(false);
  close_button_->setAutoDefault(false);
  buttons->addWidget(clear_button_);
  buttons->addStretch(1);
  buttons->addWidget(close_button_);
  layout->addLayout(buttons);

  QObject::connect(clear_button_, &QPushButton::clicked, this,
                   [this]() { ClearHistory(); });
  QObject::connect(close_button_, &QPushButton::clicked, this,
                   [this]() { reject(); });

  client_->CheckVersionOrRestartServer();
  config::Config config;
  if (client_->GetConfig(&config)) {
    enabled_ = config.run_with_you_typing_history();
    minutes_ = config.run_with_you_typing_history_minutes();
  }

  // The server writes the file shortly after typing stops; look again every
  // two seconds while the window is open.
  timer_ = new QTimer(this);
  timer_->setInterval(2000);
  QObject::connect(timer_, &QTimer::timeout, this,
                   [this]() { Refresh(false); });
  timer_->start();
  Refresh(true);
}

TypingHistoryDialog::~TypingHistoryDialog() = default;

// static
void TypingHistoryDialog::Run(QWidget* parent) {
  TypingHistoryDialog dialog(parent);
  dialog.exec();
}

void TypingHistoryDialog::Refresh(bool force) {
  std::string data;
  absl::StatusOr<std::string> contents =
      FileUtil::GetContents(TypingHistory::FilePath());
  if (contents.ok()) data = *std::move(contents);
  if (!force && has_data_ && data == last_data_) return;
  has_data_ = true;
  last_data_ = data;

  TypingHistoryLog log;
  log.SetRetentionMinutes(minutes_);
  const int64_t now_ms = absl::ToUnixMillis(absl::Now());
  log.Load(data, now_ms);

  QString status;
  if (enabled_) {
    status = QStringLiteral("直近%1の打った文字と消した文字です。"
                            "古いものから順に自動で消えます。")
                 .arg(RetentionText(log.retention_minutes()));
  } else {
    status = QStringLiteral(
        "履歴を残す設定がオフです。sakiyomi のタブで"
        "「打った文字と消した文字の履歴を残す」をオンにすると記録を始めます。");
  }
  status_->setText(status);
  clear_button_->setEnabled(!log.empty());

  if (log.empty()) {
    view_->setHtml(QStringLiteral(
        "<p style=\"color:#777;\">まだ履歴はありません。</p>"));
    return;
  }

  QScrollBar* bar = view_->verticalScrollBar();
  const bool at_bottom = force || bar->value() >= bar->maximum() - 4;
  const int old_value = bar->value();

  QString html;
  html += QStringLiteral(
      "<div style=\"font-size:11pt; line-height:150%;\">");
  std::string group_app;
  int64_t group_last = 0;
  bool in_group = false;
  for (const TypingHistoryEntry& entry : log.entries()) {
    const bool new_group = !in_group || entry.app != group_app ||
                           entry.start_ms - group_last > kGroupGapMs;
    if (new_group) {
      if (in_group) html += QStringLiteral("</p>");
      html += QStringLiteral(
                  "<p style=\"margin-top:10px; margin-bottom:2px; "
                  "color:#666; font-size:9pt;\">%1　%2</p><p "
                  "style=\"margin-top:0;\">")
                  .arg(TimeText(entry.start_ms),
                       entry.app.empty()
                           ? QStringLiteral("（アプリ名なし）")
                           : Escape(entry.app));
      in_group = true;
      group_app = entry.app;
    }
    group_last = entry.last_ms;
    if (entry.deleted) {
      html += QStringLiteral(
                  "<span style=\"color:#c62828; text-decoration:"
                  "line-through; background-color:#fdecea;\">%1</span>")
                  .arg(Escape(entry.text));
    } else {
      html += Escape(entry.text);
    }
  }
  if (in_group) html += QStringLiteral("</p>");
  html += QStringLiteral("</div>");
  view_->setHtml(html);
  if (at_bottom) {
    bar->setValue(bar->maximum());
  } else {
    bar->setValue(old_value);
  }
}

void TypingHistoryDialog::ClearHistory() {
  const QMessageBox::StandardButton answer = QMessageBox::question(
      this, windowTitle(),
      QStringLiteral("打った文字の履歴をすべて消します。元に戻せません。"
                     "よろしいですか？"),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
  if (answer != QMessageBox::Yes) return;
  commands::SessionCommand command;
  command.set_type(commands::SessionCommand::RECORD_TYPING_HISTORY);
  command.set_typing_history_clear(true);
  commands::Output output;
  if (!client_->SendCommand(command, &output)) {
    // The server is not running: the file is the only copy.
    FileUtil::UnlinkIfExists(TypingHistory::FilePath()).IgnoreError();
  }
  Refresh(true);
}

}  // namespace gui
}  // namespace mozc
